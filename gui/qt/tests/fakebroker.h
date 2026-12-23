#pragma once

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTest>

#include <functional>
#include <utility>

// Writes an executable that prints `socket`, as bob-manager does for the broker that listens on it.
inline QString printingSocket(const QString &socket)
{
    QFile script(socket + QStringLiteral(".sh"));
    if (!script.open(QIODevice::WriteOnly))
        return {};
    script.write("#!/bin/sh\necho '{\"socket\":\"" + socket.toUtf8() + "\"}'\n");
    script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return script.fileName();
}

// A broker that answers every client with `reply` (CONFIG replaced by `config`), or never answers
// when `reply` is empty, and records the hellos and ended leases it saw. A stop request makes it
// tell every lease why, close them and go away, as the real one does.
class FakeBroker : public QObject
{
public:
    FakeBroker(const QString &path, const QByteArray &reply, const QString &config)
        : m_reply(QByteArray(reply).replace("CONFIG", config.toUtf8()))
    {
        QLocalServer::removeServer(path);
        QVERIFY(m_server.listen(path));
        connect(&m_server, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket *client = m_server.nextPendingConnection()) {
                m_clients << client;
                connect(client, &QLocalSocket::readyRead, this, [this, client] {
                    while (client->canReadLine()) {
                        const QByteArray line = client->readLine();
                        const QJsonObject hello = QJsonDocument::fromJson(line).object();
                        if (hello.value("stop").toBool()) {
                            if (ignoreStop)
                                continue;
                            const QString reason = hello.value("reason").toString();
                            stops << reason;
                            m_clients.removeAll(client);
                            client->write(QJsonDocument(QJsonObject{{"stopped", reason}}).toJson(QJsonDocument::Compact) + '\n');
                            client->disconnectFromServer();
                            closeAll(reason);
                            m_server.close();
                            if (afterStop)
                                afterStop();
                            return;
                        }
                        hellos << line;
                        if (closeFirst && hellos.size() == 1) {
                            client->write(refusal);
                            client->disconnectFromServer();
                            return;
                        }
                        if (!m_reply.isEmpty())
                            client->write(m_reply + '\n');
                    }
                });
                connect(client, &QLocalSocket::disconnected, this, [this] { ++ended; });
            }
        });
    }

    // Closes every lease, as a broker does when bob stops, telling each why first when there is
    // a reason.
    void closeAll(const QString &reason = {})
    {
        for (QLocalSocket *client : std::as_const(m_clients)) {
            if (!reason.isEmpty())
                client->write(QJsonDocument(QJsonObject{{"stopped", reason}}).toJson(QJsonDocument::Compact) + '\n');
            client->disconnectFromServer();
        }
    }

    QList<QByteArray> hellos;
    QStringList stops;
    int ended = 0;
    bool ignoreStop = false;
    // Closes the first client's connection, telling it `refusal` when there is one
    bool closeFirst = false;
    QByteArray refusal;
    std::function<void()> afterStop;

private:
    QLocalServer m_server;
    QByteArray m_reply;
    QList<QLocalSocket *> m_clients;
};
