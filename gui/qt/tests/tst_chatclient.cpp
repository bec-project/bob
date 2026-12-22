// The chat's side of OpenCode, without QML, against a fake OpenCode server on the loopback interface.

#include "chatclient.h"
#include "fakeopencode.h"

#include <QElapsedTimer>
#include <QSignalSpy>

namespace {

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

    void listsEveryChat()
    {
        FakeOpencode server;
        QJsonArray sessions;
        for (int i = 0; i < 150; ++i)
            sessions << QJsonObject{{"id", QStringLiteral("ses_%1").arg(i)}};
        server.answers["GET /session"] = sessions;
        ChatClient client;
        QVERIFY(openOn(client, server));
        QCOMPARE(client.data().sessions.size(), 150);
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

    // OpenCode goes on listing what a stopped answer asked.
    void ignoresRequestsNothingWaitsFor()
    {
        auto asked = [](const QString &id, const QString &sessionID, const QString &messageID) {
            return QJsonObject{{"id", id}, {"sessionID", sessionID}, {"tool", QJsonObject{{"messageID", messageID}}}};
        };
        auto step = [](const QString &id, const QJsonObject &time) {
            return QJsonObject{{"info", QJsonObject{{"id", id}, {"sessionID", "ses_1"}, {"role", "assistant"}, {"time", time}}}};
        };
        FakeOpencode server;
        server.answers["GET /session/status"] = QJsonObject{{"ses_1", QJsonObject{{"type", "busy"}}}};
        server.answers["GET /permission"] = QJsonArray{asked("per_1", "ses_1", "msg_1"), asked("per_2", "ses_2", "msg_9")};
        server.answers["GET /question"] = QJsonArray{asked("que_1", "ses_2", "msg_9"), asked("que_2", "ses_1", "msg_2")};
        server.answers[messagesRequest] = QJsonArray{step("msg_2", {{"created", 1}})};
        ChatClient client;
        QVERIFY(openOn(client, server));
        QCOMPARE(client.data().permissions.keys(), QStringList{"per_1"});
        QCOMPARE(client.data().questions.keys(), QStringList{"que_2"});

        // the chat's messages say that another answer runs now
        QTRY_VERIFY_WITH_TIMEOUT(client.data().messages.contains("ses_1"), 5000);
        server.answers[messagesRequest] = QJsonArray{step("msg_1", {{"created", 1}, {"completed", 2}}), step("msg_2", {{"created", 3}})};
        client.loadMessages("ses_1");
        QTRY_VERIFY_WITH_TIMEOUT(client.data().permissions.isEmpty(), 5000);
        QCOMPARE(client.data().questions.keys(), QStringList{"que_2"});
        // and the lists bring what it asked back
        server.dropStreams();
        QTRY_COMPARE_WITH_TIMEOUT(server.requests.count("GET /permission"), 2, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(client.stream(), QStringLiteral("open"), 5000);
        QTest::qWait(100);
        QVERIFY(client.data().permissions.isEmpty());
        QCOMPARE(client.data().questions.keys(), QStringList{"que_2"});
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
        server.answers["GET /session/status"] = QJsonObject{{"ses_1", QJsonObject{{"type", "busy"}}}};
        server.answers["GET /session"] = QJsonArray{QJsonObject{{"id", "ses_9"}, {"title", "Made elsewhere"}}};
        server.failures["GET /permission"] = 500;
        server.failures["GET /question"] = 404;
        server.dropStreams();
        QTRY_VERIFY_WITH_TIMEOUT(client.data().sessions.contains("ses_9"), 5000);
        QVERIFY(client.data().permissions.contains("per_1"));
        QCOMPARE(failed.count(), 1);
        QVERIFY(failed.first().at(0).value<ApiError>().message.contains("/permission"));
    }

    void keepsAnErrorUntilItsChatGoesOn()
    {
        auto chats = [](int updated) { return QJsonArray{QJsonObject{{"id", "ses_1"}, {"time", QJsonObject{{"updated", updated}}}}}; };
        auto fails = [](const QString &message) {
            return QJsonObject{{"sessionID", "ses_1"}, {"error", QJsonObject{{"data", QJsonObject{{"message", message}}}}}};
        };
        FakeOpencode server;
        server.answers["GET /session"] = chats(1);
        ChatClient client;
        QVERIFY(openOn(client, server));
        auto error = [&client] { return client.data().errors.value("ses_1"); };
        server.push("session.error", fails("rate limited"));
        QTRY_COMPARE_WITH_TIMEOUT(error(), QStringLiteral("rate limited"), 5000);

        // an answer that fails while the lists load
        server.delays["GET /question"] = 200;
        server.asked = [&](const QString &request) {
            if (request != "GET /question")
                return;
            server.push("session.status", {{"sessionID", "ses_1"}, {"status", QJsonObject{{"type", "busy"}}}});
            server.push("session.error", fails("no such model"));
            server.push("session.idle", {{"sessionID", "ses_1"}});
        };
        QSignalSpy changed(&client, &ChatClient::changed);
        auto reload = [&] {
            changed.clear();
            server.dropStreams();
            // every session: the lists are there
            QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty() && changed.last().at(0).toString().isEmpty(), 5000);
        };
        reload();
        QCOMPARE(error(), QStringLiteral("no such model"));
        server.asked = nullptr;
        reload();
        QCOMPARE(error(), QStringLiteral("no such model"));

        // another window sent a prompt while the stream was down
        server.answers["GET /session"] = chats(2);
        reload();
        QCOMPARE(error(), QString());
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

    void loadsAChatAgainThatDidNotArrive()
    {
        FakeOpencode server;
        server.failures[messagesRequest] = 500;
        ChatClient client;
        QVERIFY(openOn(client, server));
        auto fails = [&] {
            const qsizetype asked = server.requests.count(messagesRequest);
            QTRY_VERIFY_WITH_TIMEOUT(client.isMissing("ses_1") && server.requests.count(messagesRequest) > asked, 5000);
        };
        client.loadMessages("ses_1");
        QVERIFY(!client.isMissing("ses_1"));
        fails();
        client.prompt("ses_1", "hello", {}, {}, {}, [](const std::optional<ApiError> &) {});
        fails();
        server.push("session.idle", {{"sessionID", "ses_1"}});
        fails();
        server.dropStreams();
        fails();

        server.failures.clear();
        client.needMessages("ses_1");
        QTRY_COMPARE_WITH_TIMEOUT(client.data().messages.value("ses_1").size(), 1, 5000);
        QVERIFY(!client.isMissing("ses_1"));
        const qsizetype asked = server.requests.count(messagesRequest);
        client.needMessages("ses_1");
        QTest::qWait(100);
        QCOMPARE(server.requests.count(messagesRequest), asked);
    }

    void forgetsAChatDeletedWhileItLoads()
    {
        FakeOpencode server;
        server.delays[messagesRequest] = 300;
        server.answers["DELETE /session/ses_1"] = QJsonObject();
        ChatClient client;
        QVERIFY(openOn(client, server));
        QSignalSpy deleted(&client, &ChatClient::sessionDeleted);
        QSignalSpy failed(&client, &ChatClient::failed);
        client.loadMessages("ses_1");
        client.deleteSession("ses_1", [](const std::optional<ApiError> &) {});
        QTRY_COMPARE_WITH_TIMEOUT(deleted.count(), 1, 5000);
        QVERIFY(!client.isLoading("ses_1"));
        QTest::qWait(500);
        QVERIFY(client.data().messages.isEmpty());
        QCOMPARE(failed.count(), 0);
    }

    void forgetsAChatDeletedWhileTheStreamWasDown()
    {
        FakeOpencode server;
        ChatClient client;
        QVERIFY(openOn(client, server));
        client.loadMessages("ses_1");
        QTRY_VERIFY_WITH_TIMEOUT(!client.isLoading("ses_1"), 5000);
        QSignalSpy deleted(&client, &ChatClient::sessionDeleted);
        QSignalSpy failed(&client, &ChatClient::failed);
        server.answers["GET /session"] = QJsonArray();
        server.failures[messagesRequest] = 404;
        server.dropStreams();
        QTRY_COMPARE_WITH_TIMEOUT(deleted.count(), 1, 5000);
        QCOMPARE(deleted.first().at(0).toString(), QStringLiteral("ses_1"));
        QVERIFY(client.data().messages.isEmpty());
        QCOMPARE(failed.count(), 0);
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

        // what is known stays when it cannot be asked again
        server.failures[diffRequest] = 500;
        QSignalSpy failed(&client, &ChatClient::failed);
        client.loadExtras("ses_1");
        QVERIFY(failed.wait(5000));
        QCOMPARE(client.data().changes.value("ses_1").size(), 1);
        QCOMPARE(client.data().changes.value("ses_1").first().files.size(), 1);
    }

    void opensWithoutWaitingForTheMcpServers()
    {
        FakeOpencode server;
        // OpenCode answers when it has tried every MCP server, and one that hangs takes its time
        server.held << "GET /mcp";
        ChatClient client;
        QSignalSpy mcp(&client, &ChatClient::mcpChanged);
        QVERIFY(openOn(client, server));
        QCOMPARE(mcp.count(), 0);
        QVERIFY(client.mcpStatus().isEmpty());

        // it is asked again only when it has answered
        bool reconnected = false;
        client.reconnectMcp("bec", [&reconnected](const std::optional<ApiError> &error) { reconnected = !error; });
        QTRY_VERIFY_WITH_TIMEOUT(reconnected, 5000);
        QCOMPARE(server.requests.count("GET /mcp"), 1);
        server.release("GET /mcp");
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
        const QString summarize = "POST /session/ses_1/summarize";
        server.held << "GET /config" << summarize;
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
        server.release(summarize);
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
