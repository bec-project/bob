#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <functional>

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

    void release(const QString &request)
    {
        held.remove(request);
        for (const auto &answer : m_held.take(request))
            answer();
    }

    // "METHOD /path" of every request, and the body of the last one
    QStringList requests;
    QJsonObject lastBody;
    // "session text" of every prompt, in the order they arrived
    QStringList prompts;
    // By "METHOD /path": the answer in place of the usual one, the status to fail with, and the
    // milliseconds to answer after (with what the server knew when it was asked)
    QHash<QString, QJsonValue> answers;
    QHash<QString, int> failures;
    QHash<QString, int> delays;
    // Requests whose answer breaks off after its first bytes, and those sent on to another address
    QSet<QString> broken;
    QHash<QString, QString> redirects;
    // Requests answered only when the test releases them
    QSet<QString> held;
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
        const QUrl target(QString::fromUtf8(start.value(1)));
        const QString path = target.path();
        lastBody = QJsonDocument::fromJson(buffer.mid(end + 4, length)).object();
        buffer.clear();
        const QString request = method + QLatin1Char(' ') + path;
        requests << request;
        if (path.endsWith("/prompt_async"))
            prompts << path.section(QLatin1Char('/'), 2, 2) + QLatin1Char(' ') + lastBody["parts"][0]["text"].toString();

        auto reply = [this, client, request](int status, const QJsonValue &body) {
            const QByteArray json = body.isArray() ? QJsonDocument(body.toArray()).toJson(QJsonDocument::Compact)
                                                   : QJsonDocument(body.toObject()).toJson(QJsonDocument::Compact);
            const QByteArray head = redirects.contains(request) ? "Location: " + redirects.value(request).toUtf8() + "\r\n" : QByteArray();
            const QByteArray sent = broken.contains(request) ? json.left(5) : json;
            const auto answer = [open = QPointer<QTcpSocket>(client), status, json, head, sent] {
                if (!open)
                    return;
                open->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(json.size()) + "\r\n" + head + "Connection: close\r\n\r\n" + sent);
                open->disconnectFromHost();
            };
            if (held.contains(request))
                m_held[request] << answer;
            else
                QTimer::singleShot(delays.value(request), client, answer);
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
        } else if (get == "/session" && answers.contains(request)) {
            // the latest first, and only as many as asked for
            const QString limit = QUrlQuery(target).queryItemValue("limit");
            QJsonArray sessions = answers.value(request).toArray();
            while (sessions.size() > (limit.isEmpty() ? 100 : limit.toInt()))
                sessions.removeLast();
            reply(200, sessions);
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
        } else if (method == "POST" && (path.endsWith("/summarize") || path.endsWith("/connect"))) {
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
    QHash<QString, QList<std::function<void()>>> m_held;
    QList<QTcpSocket *> m_streams;
    // Last, so it goes first: its sockets die with it, and a stream's destroyed() still finds
    // m_streams.
    QTcpServer m_server;
};
