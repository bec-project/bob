#pragma once

#include "opencodeapi.h"
#include "sessiondata.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

class EventStream;

// One connection to bob's OpenCode server: the sessions the event stream keeps current, OpenCode's
// models, agents and MCP servers, and the requests that change them. It knows nothing of how they
// are shown; `changed` says which session and which part of it to show again.
class ChatClient : public QObject
{
    Q_OBJECT

public:
    using Done = std::function<void(const std::optional<ApiError> &error)>;
    // A request that makes a session: its id, or the error
    using Created = std::function<void(const QString &sessionID, const std::optional<ApiError> &error)>;

    explicit ChatClient(QObject *parent = nullptr);
    ~ChatClient() override;

    // Connects to the OpenCode server of this connection (url, password, ...), follows its events
    // and loads what it knows; `opened` or `openFailed` says how that ended.
    void open(const QJsonObject &connection);
    // Stops talking to the server and forgets everything it said.
    void close();

    // A connection is open or being opened.
    bool isOpen() const { return m_api; }
    QJsonObject connection() const { return m_connection; }
    QString serverVersion() const { return m_serverVersion; }
    // connecting, open, retrying or closed
    QString stream() const { return m_stream; }
    QString streamDetail() const { return m_streamDetail; }
    const SessionData &data() const { return m_data; }
    bool isLoading(const QString &sessionID) const { return m_loading.contains(sessionID); }
    // Its messages did not arrive. They are asked for again with its next prompt, at the end of its
    // answer and when the event stream reconnects.
    bool isMissing(const QString &sessionID) const;
    const QJsonArray &providers() const { return m_providers; }
    ModelRef defaultModel() const { return m_defaultModel; }
    const QJsonArray &agents() const { return m_agents; }
    QString defaultAgent() const { return m_defaultAgent; }
    // OpenCode's status of each MCP server, by name; empty until OpenCode has tried them all
    const QJsonObject &mcpStatus() const { return m_mcpStatus; }
    // What OpenCode knows of a model (limits, variants), or {}
    QJsonObject model(const ModelRef &ref) const;

    // The session whose todos and workspace changes are kept loaded: the one on screen.
    void setFocus(const QString &sessionID) { m_focus = sessionID; }
    void loadMessages(const QString &sessionID);
    // Loads its messages, unless they are there or on their way.
    void needMessages(const QString &sessionID);
    // Its todos and changes.
    void loadExtras(const QString &sessionID);

    // The requests return false, and never call `done`, while there is no connection.
    bool createSession(Created done);
    bool prompt(const QString &sessionID, const QString &text, const ModelRef &model, const QString &agent,
                const QString &variant, Done done);
    bool abort(const QString &sessionID, Done done);
    bool renameSession(const QString &sessionID, const QString &title, Done done);
    bool deleteSession(const QString &sessionID, Done done);
    // reply is once, always or reject
    bool replyPermission(const QString &id, const QString &reply, Done done);
    // One list of chosen labels per question
    bool replyQuestion(const QString &id, const QJsonArray &answers, Done done);
    bool rejectQuestion(const QString &id, Done done);
    bool compact(const QString &sessionID, const ModelRef &model, Done done);
    bool revert(const QString &sessionID, const QString &messageID, Done done);
    bool unrevert(const QString &sessionID, Done done);
    // Copies a session up to (not including) messageID into a new one.
    bool fork(const QString &sessionID, const QString &messageID, Created done);
    // Asks OpenCode to connect to an MCP server again, then reloads every server's status.
    bool reconnectMcp(const QString &name, Done done);

signals:
    // Connected: models, agents and the session list are loaded, and events keep them current.
    void opened();
    void openFailed(const QString &error);
    // The server no longer accepts the password; the connection is closed.
    void unauthorized();
    // Parts of a session changed (EventEffect::Area bits); an empty id stands for every session.
    void changed(const QString &sessionID, int areas);
    void sessionDeleted(const QString &sessionID);
    void mcpChanged();
    void streamChanged();
    // A load the client started by itself failed.
    void failed(const ApiError &error);

private:
    // The events since the stream last opened, kept while something loads: the server may have put
    // the answer together before them, so they are applied to it again.
    struct EventLog
    {
        QList<QJsonObject> events;
        int loads = 0;
    };
    struct Load
    {
        std::shared_ptr<EventLog> log;
        qsizetype from = 0;
    };

    void stop();
    void giveUp(const QString &error);
    // Loads what no event changes, then follows the events.
    void loadSetup();
    void followEvents();
    void onEvent(const QJsonObject &event);
    Load beginLoad();
    // The events since the load began, or nothing when the stream dropped and opened again
    // meanwhile: the answer may lack what happened in between, and everything is loaded anew.
    std::optional<QList<QJsonObject>> endLoad(const Load &load);
    // What the event of a deleted session does, for one the server no longer has.
    void forget(const QString &sessionID);
    void loadChanges(const QString &sessionID);
    void resync(const QString &sessionID);
    // Asks one status at a time: OpenCode may take long to answer, and a client has few connections
    // to one server.
    void refreshMcp();
    // Loads the lists events keep current; one that fails stays as it was. `ok` says whether the
    // sessions were loaded, `error` what failed first.
    void refreshLists(std::function<void(bool ok, const QString &error)> done);
    // Runs `done` for a request of this connection only, never for one a reconnect replaced.
    ApiCallback guarded(std::function<void(const QJsonValue &, const std::optional<ApiError> &)> done);
    bool current(const OpencodeApi *api) const { return api && api == m_api; }

    QPointer<OpencodeApi> m_api;
    QPointer<EventStream> m_events;
    QJsonObject m_connection;
    QString m_serverVersion;
    QString m_stream = QStringLiteral("closed");
    QString m_streamDetail;

    // opened() was emitted
    bool m_ready = false;
    std::shared_ptr<EventLog> m_log = std::make_shared<EventLog>();

    SessionData m_data;
    // The sessions whose messages were asked for, and those whose answer is on its way
    QSet<QString> m_followed;
    QSet<QString> m_loading;
    QString m_focus;
    QJsonArray m_providers;
    ModelRef m_defaultModel;
    QJsonArray m_agents;
    QString m_defaultAgent = QStringLiteral("build");
    QJsonObject m_mcpStatus;

    QTimer m_mcpTimer;
    bool m_mcpAsked = false;
    bool m_mcpAskAgain = false;
    QHash<QString, QTimer *> m_resync;
};
