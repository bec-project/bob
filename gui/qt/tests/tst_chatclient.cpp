// The chat's side of OpenCode, without QML, against a fake OpenCode server on the loopback interface.

#include "chatclient.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

#include <functional>

namespace {

// Speaks just enough of OpenCode's HTTP API: what ChatClient loads when it opens, the event stream
// (kept open, events pushed by the test), sessions, messages and prompts. Requests are recorded.
class FakeOpencode : public QObject
{
public:
    FakeOpencode()
    {
        QVERIFY(m_server.listen(QHostAddress::LocalHost));
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *client = m_server.nextPendingConnection())
                connect(client, &QTcpSocket::readyRead, this, [this, client] { read(client); });
        });
    }

    QJsonObject connection(const QString &password = QStringLiteral("pw")) const
    {
        return {{"url", QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort())}, {"password", password}};
    }

    // Sends an event to every open event stream.
    void push(const QString &type, const QJsonObject &properties)
    {
        const QJsonObject event{{"type", type}, {"properties", properties}};
        for (QTcpSocket *stream : std::as_const(m_streams))
            stream->write("data: " + QJsonDocument(event).toJson(QJsonDocument::Compact) + "\n\n");
    }

    // Ends every event stream, as a dropped connection does.
    void dropStreams()
    {
        for (QTcpSocket *stream : std::as_const(m_streams))
            stream->disconnectFromHost();
        m_streams.clear();
    }

    // "METHOD /path" of every request, and the body of the last one
    QStringList requests;
    QJsonObject lastBody;
    // By "METHOD /path": the answer in place of the usual one, the status to fail with, and the
    // milliseconds to answer after (with what the server knew when it was asked)
    QHash<QString, QJsonValue> answers;
    QHash<QString, int> failures;
    QHash<QString, int> delays;
    // Requests whose answer breaks off after its first bytes, and those sent on to another address
    QSet<QString> broken;
    QHash<QString, QString> redirects;
    // Called when a request has come in, before its answer goes out.
    std::function<void(const QString &request)> asked;

private:
    void read(QTcpSocket *client)
    {
        QByteArray &buffer = m_buffers[client];
        buffer += client->readAll();
        const qsizetype end = buffer.indexOf("\r\n\r\n");
        if (end == -1)
            return;
        const QList<QByteArray> lines = buffer.left(end).split('\n');
        QHash<QByteArray, QByteArray> headers;
        for (const QByteArray &line : lines.mid(1)) {
            const qsizetype colon = line.indexOf(':');
            if (colon > 0)
                headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
        }
        const qsizetype length = headers.value("content-length").toLongLong();
        if (buffer.size() < end + 4 + length)
            return;
        const QList<QByteArray> start = lines.first().trimmed().split(' ');
        const QString method = QString::fromUtf8(start.value(0));
        const QString path = QString::fromUtf8(start.value(1)).section(QLatin1Char('?'), 0, 0);
        lastBody = QJsonDocument::fromJson(buffer.mid(end + 4, length)).object();
        buffer.clear();
        const QString request = method + QLatin1Char(' ') + path;
        requests << request;

        auto reply = [this, client, request](int status, const QJsonValue &body) {
            const QByteArray json = body.isArray() ? QJsonDocument(body.toArray()).toJson(QJsonDocument::Compact)
                                                   : QJsonDocument(body.toObject()).toJson(QJsonDocument::Compact);
            const QByteArray head = redirects.contains(request) ? "Location: " + redirects.value(request).toUtf8() + "\r\n" : QByteArray();
            const QByteArray body_ = broken.contains(request) ? json.left(5) : json;
            QTimer::singleShot(delays.value(request), client, [client, status, json, head, body_] {
                client->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: application/json\r\nContent-Length: "
                              + QByteArray::number(json.size()) + "\r\n" + head + "Connection: close\r\n\r\n" + body_);
                client->disconnectFromHost();
            });
        };
        if (headers.value("authorization") != "Basic " + QByteArrayLiteral("opencode:pw").toBase64()) {
            reply(401, QJsonObject{{"message", "unauthorized"}});
            return;
        }
        const QString get = method == QStringLiteral("GET") ? path : QString();
        if (redirects.contains(request)) {
            reply(302, QJsonObject());
        } else if (failures.contains(request)) {
            reply(failures.value(request), QJsonObject{{"message", "made to fail"}});
        } else if (answers.contains(request)) {
            reply(200, answers.value(request));
        } else if (get == "/event") {
            client->write("HTTP/1.1 200 X\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
            m_streams << client;
            connect(client, &QObject::destroyed, this, [this, client] { m_streams.removeAll(client); });
        } else if (get == "/global/health") {
            reply(200, QJsonObject{{"healthy", true}, {"version", "1.18.35"}});
        } else if (get == "/config/providers") {
            reply(200, QJsonObject{{"providers", QJsonArray{QJsonObject{
                                                     {"id", "psi"},
                                                     {"name", "PSI"},
                                                     {"models", QJsonObject{{"qwen", QJsonObject{{"name", "Qwen"}, {"limit", QJsonObject{{"context", 262144}}}}}}}}}},
                                   {"default", QJsonObject{{"psi", "qwen"}}}});
        } else if (get == "/config") {
            reply(200, QJsonObject{{"default_agent", "plan"}});
        } else if (get == "/agent") {
            reply(200, QJsonArray{QJsonObject{{"name", "plan"}, {"mode", "primary"}}});
        } else if (get == "/mcp") {
            reply(200, QJsonObject{{"bec", QJsonObject{{"status", "connected"}}}});
        } else if (get == "/session") {
            reply(200, QJsonArray{QJsonObject{{"id", "ses_1"}, {"title", "First"}, {"time", QJsonObject{{"updated", 1}}}}});
        } else if (get == "/session/status" || get == "/permission" || get == "/question") {
            reply(200, get == "/session/status" ? QJsonValue(QJsonObject()) : QJsonValue(QJsonArray()));
        } else if (get.endsWith("/message")) {
            reply(200, QJsonArray{QJsonObject{{"info", QJsonObject{{"id", "msg_1"}, {"role", "user"}}},
                                              {"parts", QJsonArray{QJsonObject{{"type", "text"}, {"text", "hello"}}}}}});
        } else if (get.endsWith("/todo")) {
            reply(200, QJsonArray());
        } else if (method == "POST" && path == "/session") {
            reply(200, QJsonObject{{"id", "ses_new"}, {"title", "New"}});
        } else if (method == "POST" && path.endsWith("/prompt_async")) {
            reply(204, QJsonObject());
        } else if (method == "POST" && path.endsWith("/summarize")) {
            reply(200, QJsonObject());
        } else if (method == "PATCH" && path.startsWith("/session/")) {
            reply(200, QJsonObject{{"id", path.section(QLatin1Char('/'), 2)}, {"title", lastBody.value("title")}});
        } else {
            reply(404, QJsonObject{{"message", "no such route"}});
        }
        if (asked)
            asked(request);
    }

    QHash<QTcpSocket *, QByteArray> m_buffers;
    QList<QTcpSocket *> m_streams;
    // Last, so it goes first: its sockets die with it, and a stream's destroyed() still finds
    // m_streams.
    QTcpServer m_server;
};

// Opens the client on the fake and waits until it is open and its event stream listens.
bool openOn(ChatClient &client, FakeOpencode &server)
{
    QSignalSpy opened(&client, &ChatClient::opened);
    client.open(server.connection());
    if (!opened.wait(5000))
        return false;
    QElapsedTimer waited;
    waited.start();
    while (client.stream() != QStringLiteral("open") && waited.elapsed() < 5000)
        QTest::qWait(20);
    return client.stream() == QStringLiteral("open");
}

// A running answer, as OpenCode stores it: its text comes in deltas and is stored when it ends.
QJsonObject answer(const QString &text, bool ended)
{
    QJsonObject time{{"start", 1}};
    if (ended)
        time.insert("end", 2);
    return {{"id", "prt_1"}, {"messageID", "msg_2"}, {"sessionID", "ses_1"}, {"type", "text"}, {"text", text}, {"time", time}};
}

QJsonArray messagesWith(const QJsonObject &part)
{
    return {QJsonObject{{"info", QJsonObject{{"id", "msg_2"}, {"sessionID", "ses_1"}, {"role", "assistant"}}}, {"parts", QJsonArray{part}}}};
}

QJsonObject delta(const QString &text)
{
    return {{"sessionID", "ses_1"}, {"messageID", "msg_2"}, {"partID", "prt_1"}, {"field", "text"}, {"delta", text}};
}

// The text of the answer the client shows.
QString shown(const ChatClient &client)
{
    const QList<MessageEntry> entries = client.data().messages.value("ses_1");
    return entries.isEmpty() || entries.last().parts.isEmpty() ? QString() : entries.last().parts.last().value("text").toString();
}

QString statusOf(const ChatClient &client, const QString &id)
{
    return client.data().status.value(id).value("type").toString();
}

const QString messagesRequest = QStringLiteral("GET /session/ses_1/message");

}  // namespace

class TestChatClient : public QObject
{
    Q_OBJECT

private slots:
    void opensAndLoadsWhatTheServerKnows()
    {
        FakeOpencode server;
        ChatClient client;
        QVERIFY(openOn(client, server));
        QCOMPARE(client.serverVersion(), QStringLiteral("1.18.35"));
        QCOMPARE(client.defaultModel().key(), QStringLiteral("psi/qwen"));
        QCOMPARE(client.model({"psi", "qwen"}).value("limit").toObject().value("context").toInt(), 262144);
        QCOMPARE(client.defaultAgent(), QStringLiteral("plan"));
        QCOMPARE(client.agents().size(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(client.mcpStatus().value("bec").toObject().value("status").toString(), QStringLiteral("connected"), 5000);
        QCOMPARE(client.data().sessions.keys(), QStringList{QStringLiteral("ses_1")});
        QVERIFY(client.isOpen());
    }

    void refusesAWrongPassword()
    {
        FakeOpencode server;
        ChatClient client;
        QSignalSpy failed(&client, &ChatClient::openFailed);
        client.open(server.connection(QStringLiteral("wrong")));
        QVERIFY(failed.wait(5000));
        QVERIFY(!client.isOpen());
        QVERIFY(client.connection().isEmpty());
    }

    void foldsEventsIntoTheSessions()
    {
        FakeOpencode server;
        ChatClient client;
        QVERIFY(openOn(client, server));
        QSignalSpy changed(&client, &ChatClient::changed);
        QSignalSpy deleted(&client, &ChatClient::sessionDeleted);

        server.push("session.updated", {{"info", QJsonObject{{"id", "ses_2"}, {"title", "Second"}}}});
        QVERIFY(changed.wait(5000));
        QCOMPARE(changed.last().at(0).toString(), QStringLiteral("ses_2"));
        QVERIFY(changed.last().at(1).toInt() & EventEffect::Sessions);
        QVERIFY(client.data().sessions.contains("ses_2"));

        server.push("session.deleted", {{"info", QJsonObject{{"id", "ses_2"}}}});
        QVERIFY(deleted.wait(5000));
        QCOMPARE(deleted.last().at(0).toString(), QStringLiteral("ses_2"));
        QVERIFY(!client.data().sessions.contains("ses_2"));
    }

    void loadsTheMessagesOfASession()
    {
        FakeOpencode server;
        ChatClient client;
        QVERIFY(openOn(client, server));
        client.setFocus("ses_1");
        client.loadMessages("ses_1");
        QVERIFY(client.isLoading("ses_1"));
        QTRY_VERIFY_WITH_TIMEOUT(!client.isLoading("ses_1"), 5000);
        QCOMPARE(client.data().messages.value("ses_1").size(), 1);
        QCOMPARE(client.data().messages.value("ses_1").first().id(), QStringLiteral("msg_1"));
    }

    // The lists say what was true when the server was asked; an event may overtake their answer.
    void seesATurnEndWhileItOpens()
    {
        FakeOpencode server;
        server.answers["GET /session/status"] = QJsonObject{{"ses_1", QJsonObject{{"type", "busy"}}}};
        server.asked = [&server](const QString &request) {
            if (request == "GET /session/status")
                server.push("session.idle", {{"sessionID", "ses_1"}});
        };
        ChatClient client;
        QVERIFY(openOn(client, server));
        QTRY_COMPARE_WITH_TIMEOUT(statusOf(client, "ses_1"), QStringLiteral("idle"), 2000);
    }

    void takesTheListsAgainAfterTheStreamDropped()
    {
        FakeOpencode server;
        ChatClient client;
        QVERIFY(openOn(client, server));
        QSignalSpy failed(&client, &ChatClient::failed);
        server.push("permission.asked", {{"id", "per_1"}, {"sessionID", "ses_1"}});
        QTRY_VERIFY_WITH_TIMEOUT(client.data().permissions.contains("per_1"), 5000);

        // a list that cannot be loaded keeps what the app has; the others are taken
        server.answers["GET /session"] = QJsonArray{QJsonObject{{"id", "ses_9"}, {"title", "Made elsewhere"}}};
        server.failures["GET /permission"] = 500;
        server.failures["GET /question"] = 404;
        server.dropStreams();
        QTRY_VERIFY_WITH_TIMEOUT(client.data().sessions.contains("ses_9"), 5000);
        QVERIFY(client.data().permissions.contains("per_1"));
        QCOMPARE(failed.count(), 1);
        QVERIFY(failed.first().at(0).value<ApiError>().message.contains("/permission"));
    }

    void keepsAnAnswerThatArrivesWhileItsChatLoads()
    {
        FakeOpencode server;
        server.answers[messagesRequest] = QJsonArray();
        server.delays[messagesRequest] = 200;
        server.asked = [&server](const QString &request) {
            if (request != messagesRequest)
                return;
            server.push("message.updated", {{"info", QJsonObject{{"id", "msg_2"}, {"sessionID", "ses_1"}, {"role", "assistant"}}}});
            server.push("message.part.updated", {{"part", answer({}, false)}});
            server.push("message.part.delta", delta("Hi"));
        };
        ChatClient client;
        QVERIFY(openOn(client, server));
        client.loadMessages("ses_1");
        QTRY_VERIFY_WITH_TIMEOUT(!client.isLoading("ses_1"), 5000);
        QCOMPARE(shown(client), QStringLiteral("Hi"));
    }

    void keepsTheStreamedTextWhenTheStreamDrops()
    {
        FakeOpencode server;
        server.answers[messagesRequest] = messagesWith(answer({}, false));
        ChatClient client;
        QVERIFY(openOn(client, server));
        client.loadMessages("ses_1");
        QTRY_VERIFY_WITH_TIMEOUT(!client.isLoading("ses_1"), 5000);
        server.push("message.part.delta", delta("Hello "));
        QTRY_COMPARE_WITH_TIMEOUT(shown(client), QStringLiteral("Hello "), 5000);

        // the server still has no text for the running answer, and more comes while it is asked
        server.asked = [&server](const QString &request) {
            if (request == messagesRequest)
                server.push("message.part.delta", delta("wor"));
        };
        server.delays[messagesRequest] = 200;
        server.dropStreams();
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.count(messagesRequest), 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!client.isLoading("ses_1"), 5000);
        QCOMPARE(shown(client), QStringLiteral("Hello wor"));

        server.push("message.part.updated", {{"part", answer("Hello world", true)}});
        QTRY_COMPARE_WITH_TIMEOUT(shown(client), QStringLiteral("Hello world"), 5000);
    }

    void doesNotRepeatTheEndOfAnAnswer()
    {
        FakeOpencode server;
        // the answer ended before the server was asked, but its last events come after
        server.answers[messagesRequest] = messagesWith(answer("Hello world", true));
        server.delays[messagesRequest] = 200;
        server.asked = [&server](const QString &request) {
            if (request == messagesRequest)
                server.push("message.part.delta", delta("world"));
        };
        ChatClient client;
        QVERIFY(openOn(client, server));
        client.loadMessages("ses_1");
        QTRY_VERIFY_WITH_TIMEOUT(!client.isLoading("ses_1"), 5000);
        QCOMPARE(shown(client), QStringLiteral("Hello world"));
    }

    void asksForTheChangesOfAPromptOnce()
    {
        FakeOpencode server;
        server.answers[messagesRequest] = QJsonArray{
            QJsonObject{{"info", QJsonObject{{"id", "msg_1"}, {"sessionID", "ses_1"}, {"role", "user"}}},
                        {"parts", QJsonArray{QJsonObject{{"id", "prt_0"}, {"type", "text"}, {"text", "write it"}}}}},
            QJsonObject{{"info", QJsonObject{{"id", "msg_2"}, {"sessionID", "ses_1"}, {"role", "assistant"}, {"parentID", "msg_1"}}},
                        {"parts", QJsonArray{QJsonObject{{"id", "prt_1"}, {"type", "patch"}}}}}};
        const QString diffRequest = "GET /session/ses_1/diff";
        server.answers[diffRequest] = QJsonArray{QJsonObject{{"file", "scan.py"}}};
        ChatClient client;
        QVERIFY(openOn(client, server));
        client.setFocus("ses_1");
        client.loadMessages("ses_1");
        client.loadExtras("ses_1");
        QTRY_COMPARE_WITH_TIMEOUT(client.data().changes.value("ses_1").size(), 1, 5000);
        QCOMPARE(server.requests.count(diffRequest), 1);

        // the end of a turn loads the chat again
        QSignalSpy changed(&client, &ChatClient::changed);
        server.push("session.idle", {{"sessionID", "ses_1"}});
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty() && changed.last().at(1).toInt() == EventEffect::Changes, 5000);
        QTest::qWait(100);
        QCOMPARE(server.requests.count(messagesRequest), 2);
        QCOMPARE(server.requests.count(diffRequest), 2);
    }

    void opensWithoutWaitingForTheMcpServers()
    {
        FakeOpencode server;
        // OpenCode answers when it has tried every MCP server, and one that hangs takes its time
        server.delays["GET /mcp"] = 1500;
        ChatClient client;
        QSignalSpy mcp(&client, &ChatClient::mcpChanged);
        QVERIFY(openOn(client, server));
        QCOMPARE(mcp.count(), 0);
        QVERIFY(client.mcpStatus().isEmpty());

        // it is asked again only when it has answered
        bool reconnected = false;
        client.reconnectMcp("bec", [&reconnected](const std::optional<ApiError> &) { reconnected = true; });
        QTRY_VERIFY_WITH_TIMEOUT(reconnected, 5000);
        QCOMPARE(server.requests.count("GET /mcp"), 1);
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.count("GET /mcp"), 2, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(client.mcpStatus().value("bec").toObject().value("status").toString(), QStringLiteral("connected"), 5000);
    }

    void doesNotOpenWithoutTheEventStream()
    {
        FakeOpencode server;
        server.failures["GET /event"] = 500;
        ChatClient client;
        QSignalSpy opened(&client, &ChatClient::opened);
        QSignalSpy failed(&client, &ChatClient::openFailed);
        client.open(server.connection());
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().at(0).toString().contains("500"));
        QCOMPARE(opened.count(), 0);
        QVERIFY(!client.isOpen());
    }

    void sendsAPromptToANewSession()
    {
        FakeOpencode server;
        ChatClient client;
        QVERIFY(openOn(client, server));
        QString created;
        QVERIFY(client.createSession([&created](const QString &id, const std::optional<ApiError> &error) {
            QVERIFY(!error);
            created = id;
        }));
        QTRY_COMPARE_WITH_TIMEOUT(created, QStringLiteral("ses_new"), 5000);
        QVERIFY(client.data().sessions.contains("ses_new"));

        bool sent = false;
        QVERIFY(client.prompt("ses_new", "hello", {"psi", "qwen"}, "plan", QString(), [&sent](const std::optional<ApiError> &error) {
            QVERIFY(!error);
            sent = true;
        }));
        QTRY_VERIFY_WITH_TIMEOUT(sent, 5000);
        QCOMPARE(server.requests.last(), QStringLiteral("POST /session/ses_new/prompt_async"));
        QCOMPARE(server.lastBody.value("agent").toString(), QStringLiteral("plan"));
        QCOMPARE(server.lastBody.value("model").toObject().value("modelID").toString(), QStringLiteral("qwen"));
    }

    void reportsAFailedRequestAndStaysOpen()
    {
        FakeOpencode server;
        server.failures["PATCH /session/ses_1"] = 500;
        ChatClient client;
        QVERIFY(openOn(client, server));
        std::optional<ApiError> failure;
        bool done = false;
        client.renameSession("ses_1", "Renamed", [&](const std::optional<ApiError> &error) {
            failure = error;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
        QVERIFY(failure);
        QCOMPARE(failure->status, 500);
        QVERIFY(client.isOpen());
        QCOMPARE(client.data().sessions.value("ses_1").value("title").toString(), QStringLiteral("First"));
    }

    void keepsAChatWhoseAnswerBreaksOff()
    {
        FakeOpencode server;
        ChatClient client;
        QVERIFY(openOn(client, server));
        client.loadMessages("ses_1");
        QTRY_VERIFY_WITH_TIMEOUT(!client.isLoading("ses_1"), 5000);
        QCOMPARE(client.data().messages.value("ses_1").size(), 1);

        server.broken << messagesRequest;
        QSignalSpy failed(&client, &ChatClient::failed);
        client.loadMessages("ses_1");
        QVERIFY(failed.wait(5000));
        QCOMPARE(client.data().messages.value("ses_1").size(), 1);
    }

    void givesUpOnARequestTheServerNeverAnswers()
    {
        FakeOpencode server;
        for (const char *request : {"GET /config", "POST /session/ses_1/summarize"})
            server.delays[QString::fromLatin1(request)] = 1000;
        OpencodeApi api(server.connection());
        api.setTimeout(200);
        std::optional<ApiError> failure;
        bool configDone = false;
        api.config([&](const QJsonValue &, const std::optional<ApiError> &error) {
            failure = error;
            configDone = true;
        });
        // a summary takes as long as the model needs
        std::optional<ApiError> summaryFailure;
        bool summaryDone = false;
        api.compact("ses_1", {"psi", "qwen"}, [&](const QJsonValue &, const std::optional<ApiError> &error) {
            summaryFailure = error;
            summaryDone = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(configDone, 5000);
        QVERIFY(!summaryDone);
        QVERIFY(failure);
        QCOMPARE(failure->status, 0);
        QVERIFY2(failure->message.contains("did not answer"), qPrintable(failure->message));
        QTRY_VERIFY_WITH_TIMEOUT(summaryDone, 5000);
        QVERIFY(!summaryFailure);
    }

    // The password goes to the server of the connection and nowhere else.
    void doesNotFollowARedirectToAnotherServer()
    {
        FakeOpencode server;
        FakeOpencode other;
        server.redirects["GET /config"] = other.connection().value("url").toString() + "/config";
        OpencodeApi api(server.connection());
        std::optional<ApiError> failure;
        bool done = false;
        api.config([&](const QJsonValue &, const std::optional<ApiError> &error) {
            failure = error;
            done = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
        QVERIFY(failure);
        QVERIFY(other.requests.isEmpty());
    }

    void dropsAnswersOfAClosedConnection()
    {
        FakeOpencode server;
        server.delays["GET /session/ses_1/message"] = 200;
        ChatClient client;
        QVERIFY(openOn(client, server));
        client.loadMessages("ses_1");
        client.close();
        QSignalSpy changed(&client, &ChatClient::changed);
        QTest::qWait(500);
        QCOMPARE(changed.count(), 0);
        QVERIFY(client.data().messages.isEmpty());
        QVERIFY(!client.renameSession("ses_1", "x", [](const std::optional<ApiError> &) { QFAIL("closed"); }));
    }
};

QTEST_GUILESS_MAIN(TestChatClient)
#include "tst_chatclient.moc"
