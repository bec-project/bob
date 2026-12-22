#pragma once

#include "plugins.h"

#include <QJSValue>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariantMap>

#include <functional>

// A view's calls to the BEC MCP server its plugin instance serves (context.server), with this
// window's token. Every view has its own: answers that come once the view is gone are dropped.
class BecServer : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(McpServer *server READ server WRITE setServer NOTIFY serverChanged)

public:
    using QObject::QObject;

    McpServer *server() const { return m_server; }
    void setServer(McpServer *server);

    // Calls a tool that returns a tool_result() object; `done(result, error)` gets it or the error.
    // Anything else is an error, and so is that the server cannot reach BEC.
    Q_INVOKABLE void callResult(const QString &tool, const QVariantMap &arguments, const QJSValue &done);
    // Sends a control to the scan queue; `done(notice)` says what became of it. BEC's abort and halt
    // name no scan and stop what runs when they arrive, so with `scan` (BecCards.stoppable) they are
    // sent only while that one still runs.
    Q_INVOKABLE void controlQueue(const QString &action, const QVariantMap &scan, const QJSValue &done);
    // `done(names, error)` gets the server's tool names as an object used as a set ({name: true});
    // {} and why when the server cannot say. It is asked each time: a restarted server may have
    // others.
    Q_INVOKABLE void tools(const QJSValue &done);

signals:
    // The server, or the token for it, is another one: what it said before may not hold any more.
    void serverChanged();

private:
    using Result = std::function<void(const QJsonObject &result, const QString &error)>;
    static void readResult(McpServer *server, const QString &tool, const QJsonObject &arguments, Result done);
    void answer(const QJSValue &done, const QVariantList &arguments);

    QPointer<McpServer> m_server;
};
