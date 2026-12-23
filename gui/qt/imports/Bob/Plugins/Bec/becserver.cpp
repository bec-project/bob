#include "becserver.h"

#include "beccards.h"

#include <QJsonArray>

void BecServer::setServer(McpServer *server)
{
    if (server == m_server)
        return;
    if (m_server)
        m_server->disconnect(this);
    m_server = server;
    if (server)
        connect(server, &McpServer::tokenChanged, this, &BecServer::serverChanged);
    emit serverChanged();
}

void BecServer::answer(const QJSValue &done, const QVariantList &arguments)
{
    QJSEngine *engine = qjsEngine(this);
    if (!done.isCallable() || !engine)
        return;
    QJSValueList values;
    for (const QVariant &argument : arguments)
        values << engine->toScriptValue(argument);
    callPlugin(done, values);
}

void BecServer::readResult(McpServer *server, const QString &tool, const QJsonObject &arguments, Result done)
{
    server->callTool(tool, arguments, 0, [tool, done](const QJsonValue &value, const QString &error) {
        if (!error.isEmpty()) {
            done({}, error);
            return;
        }
        const QJsonObject result = BecCards::parseToolResult(value);
        done(result, result.isEmpty() ? tr("%1 returned an unexpected result").arg(tool) : BecCards::unreachable(result));
    });
}

void BecServer::callResult(const QString &tool, const QVariantMap &arguments, const QJSValue &done)
{
    if (!m_server) {
        answer(done, {QVariant(), tr("no BEC server")});
        return;
    }
    QPointer<BecServer> self(this);
    readResult(m_server, tool, QJsonObject::fromVariantMap(arguments), [self, done](const QJsonObject &result, const QString &error) {
        if (self)
            self->answer(done, {error.isEmpty() ? result.toVariantMap() : QVariant(), error});
    });
}

void BecServer::controlQueue(const QString &action, const QVariantMap &scan, const QJSValue &done)
{
    if (!m_server) {
        answer(done, {tr("no BEC server")});
        return;
    }
    QPointer<BecServer> self(this);
    const auto say = [self, done](const QString &notice) {
        if (self)
            self->answer(done, {notice});
    };
    const auto send = [server = m_server.data(), action, say] {
        server->callTool(QStringLiteral("bec_queue_control"), {{QStringLiteral("action"), action}}, 0,
                         [action, say](const QJsonValue &result, const QString &error) {
                             say(error.isEmpty() ? BecCards::queueControlNotice(action, result.toObject())
                                                 : tr("“%1” may not have reached the queue: %2").arg(action, error));
                         });
    };
    if (scan.isEmpty()) {
        send();
        return;
    }
    readResult(m_server, QStringLiteral("bec_queue"), {{QStringLiteral("history"), 0}},
               [action, scan, say, send](const QJsonObject &queue, const QString &error) {
                   if (!error.isEmpty())
                       say(tr("“%1” was not sent: %2").arg(action, error));
                   else if (BecCards::stoppable(queue).value(QLatin1String("id")).toString() != scan.value(QStringLiteral("id")).toString())
                       say(tr("“%1” was not sent: %2 no longer runs.").arg(action, scan.value(QStringLiteral("name")).toString()));
                   else
                       send();
               });
}

void BecServer::tools(const QJSValue &done)
{
    if (!m_server) {
        answer(done, {QVariantMap(), tr("no BEC server")});
        return;
    }
    QPointer<BecServer> self(this);
    m_server->listTools([self, done](const QJsonValue &list, const QString &error) {
        if (!self)
            return;
        if (!error.isEmpty()) {
            self->answer(done, {QVariantMap(), error});
            return;
        }
        QVariantMap names;
        for (const QJsonValue &tool : list.toArray())
            names.insert(tool.toObject().value(QLatin1String("name")).toString(), true);
        self->answer(done, {names, QString()});
    });
}
