#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

// Speaks MCP's streamable HTTP just enough: sessions (which it can forget, and which take no request
// before notifications/initialized), tools/list as an event stream, and tools/call with text,
// structured or failed results, a stream that never ends, or what a test gives it.
class FakeMcpServer : public QObject
{
public:
    FakeMcpServer()
    {
        QVERIFY(m_server.listen(QHostAddress::LocalHost));
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *client = m_server.nextPendingConnection())
                connect(client, &QTcpSocket::readyRead, this, [this, client] { read(client); });
        });
    }

    QString url() const { return QStringLiteral("http://127.0.0.1:%1/mcp").arg(m_server.serverPort()); }

    int initializations = 0;
    QStringList methods;
    // The tools called, and what they return, by name
    QStringList called;
    QHash<QString, QJsonObject> outputs;
    QString lastToken;
    bool forget = false;
    // What it says about itself in initialize
    QString version = QStringLiteral("1.4.0");
    QString protocolVersion = QStringLiteral("2025-06-18");
    // The protocol version the last request named
    QString lastProtocolVersion;
    // How long it takes to answer notifications/initialized
    int initializedDelayMs = 0;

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
        const QJsonObject message = QJsonDocument::fromJson(buffer.mid(end + 4, length)).object();
        buffer.clear();
        lastToken = QString::fromUtf8(headers.value("authorization"));
        lastProtocolVersion = QString::fromUtf8(headers.value("mcp-protocol-version"));
        const QString method = message.value("method").toString();
        methods << method;
        const QJsonValue id = message.value("id");
        auto reply = [client](int status, const QByteArray &type, const QByteArray &body, const QByteArray &extra = {}) {
            client->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: " + type + "\r\nContent-Length: "
                          + QByteArray::number(body.size()) + "\r\n" + extra + "Connection: close\r\n\r\n" + body);
            client->disconnectFromHost();
        };
        auto result = [&id](const QJsonObject &value) {
            return QJsonDocument(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", value}}).toJson(QJsonDocument::Compact);
        };
        if (method == "initialize") {
            m_session = QStringLiteral("session-%1").arg(++initializations);
            m_ready = false;
            reply(200, "application/json",
                  result({{"protocolVersion", protocolVersion}, {"serverInfo", QJsonObject{{"name", "fake"}, {"version", version}}}}),
                  "Mcp-Session-Id: " + m_session.toUtf8() + "\r\n");
            return;
        }
        if (headers.value("mcp-session-id") != m_session.toUtf8() || forget) {
            forget = false;
            m_session.clear();
            reply(404, "text/plain", "unknown session");
            return;
        }
        if (method == "notifications/initialized") {
            QTimer::singleShot(initializedDelayMs, client, [this, reply] {
                m_ready = true;
                reply(202, "text/plain", {});
            });
        } else if (!m_ready) {
            reply(400, "text/plain", "the session is not initialized");
        } else if (method == "tools/list") {
            reply(200, "text/event-stream",
                  "event: message\r\ndata: " + result({{"tools", QJsonArray{QJsonObject{{"name", "bec_ping"}}}}}) + "\r\n\r\n");
        } else if (method == "tools/call") {
            const QString tool = message.value("params").toObject().value("name").toString();
            called << tool;
            if (tool == "trickle") {
                // an event stream that keeps sending comments and never answers
                client->write("HTTP/1.1 200 X\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
                auto *ping = new QTimer(client);
                connect(ping, &QTimer::timeout, client, [client] { client->write(": ping\n\n"); });
                ping->start(50);
                return;
            }
            QJsonObject value;
            if (outputs.contains(tool))
                value = {{"content", QJsonArray()}, {"structuredContent", outputs.value(tool)}};
            else if (tool == "text")
                value = {{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "{\"summary\": \"ok\"}"}}}}};
            else if (tool == "structured")
                value = {{"content", QJsonArray()}, {"structuredContent", QJsonObject{{"summary", "s"}}}};
            else
                value = {{"isError", true}, {"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "no such device"}}}}};
            reply(200, "application/json", result(value));
        } else {
            reply(400, "text/plain", "what?");
        }
    }

    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QString m_session;
    bool m_ready = false;
};
