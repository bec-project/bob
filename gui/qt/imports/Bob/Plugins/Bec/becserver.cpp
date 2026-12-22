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

void BecServer::call(const QString &tool, const QVariantMap &arguments, const QJSValue &done)
{
    if (!m_server) {
        answer(done, {QVariant(), tr("no BEC server")});
        return;
    }
    QPointer<BecServer> self(this);
    m_server->callTool(tool, QJsonObject::fromVariantMap(arguments), 0, [self, done](const QJsonValue &value, const QString &error) {
        if (self)
            self->answer(done, {value.toVariant(), error});
    });
}

void BecServer::callResult(const QString &tool, const QVariantMap &arguments, const QJSValue &done)
{
    if (!m_server) {
        answer(done, {QVariant(), tr("no BEC server")});
        return;
    }
    QPointer<BecServer> self(this);
    m_server->callTool(tool, QJsonObject::fromVariantMap(arguments), 0, [self, tool, done](const QJsonValue &value, const QString &error) {
        if (!self)
            return;
        if (!error.isEmpty()) {
            self->answer(done, {QVariant(), error});
            return;
        }
        const QJsonObject result = BecCards::parseToolResult(value);
        const QString failed = result.isEmpty() ? tr("%1 returned an unexpected result").arg(tool) : BecCards::unreachable(result);
        self->answer(done, {failed.isEmpty() ? result.toVariantMap() : QVariant(), failed});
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
