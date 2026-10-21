#pragma once

#include "chatclient.h"
#include "chatlogic.h"
#include "requestlistmodel.h"
#include "sessionlistmodel.h"
#include "threadmodel.h"

#include <QHash>
#include <QObject>
#include <QQmlEngine>
#include <QSet>
#include <QTimer>
#include <QVariantList>

#include <functional>
#include <memory>
#include <optional>

class Bob;
class Prefs;

// What the window shows of the chat with OpenCode: the open chat, its thread and requests, the chat
// list, models and notices. ChatClient talks to OpenCode and keeps the sessions current; Bob holds
// the lease that keeps bob running.
class Chat : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // setup (the connect screen), starting (joining bob), connecting (to OpenCode) or ready
    Q_PROPERTY(QString phase READ phase NOTIFY phaseChanged)
    // Why the last connection attempt failed, shown on the connect screen
    Q_PROPERTY(QString connectError READ connectError NOTIFY phaseChanged)
    Q_PROPERTY(QVariantMap connection READ connection NOTIFY phaseChanged)
    Q_PROPERTY(QString serverVersion READ serverVersion NOTIFY phaseChanged)
    // connecting, open, retrying or closed
    Q_PROPERTY(QString stream READ stream NOTIFY streamChanged)
    Q_PROPERTY(QString streamDetail READ streamDetail NOTIFY streamChanged)

    Q_PROPERTY(SessionListModel *sessions READ sessions CONSTANT)
    Q_PROPERTY(ThreadModel *thread READ thread CONSTANT)
    // The open chat; empty for a new one
    Q_PROPERTY(QString currentId READ currentId NOTIFY currentChanged)
    Q_PROPERTY(QString title READ title NOTIFY currentChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY currentChanged)
    Q_PROPERTY(bool hasMessages READ hasMessages NOTIFY currentChanged)
    Q_PROPERTY(bool compacting READ compacting NOTIFY currentChanged)
    // The first message an undo removed, until the next prompt
    Q_PROPERTY(QString revertID READ revertID NOTIFY currentChanged)
    // Something in the open chat runs (it, or a sub-agent): timers tick
    Q_PROPERTY(bool running READ running NOTIFY currentChanged)
    // Totals for the open chat; empty without messages
    Q_PROPERTY(QVariantMap usage READ usage NOTIFY usageChanged)
    // What the composer holds: one draft for all chats, which outlives a reconnect
    Q_PROPERTY(QString draft READ draft WRITE setDraft NOTIFY draftChanged)

    // [{key, label}] of every model OpenCode offers
    Q_PROPERTY(QVariantList modelOptions READ modelOptions NOTIFY modelsChanged)
    // The model the next prompt uses: the user's pick while the server offers it
    Q_PROPERTY(QString activeModel READ activeModel NOTIFY modelsChanged)
    Q_PROPERTY(QString activeModelLabel READ activeModelLabel NOTIFY modelsChanged)
    // The active model's variant that switches thinking off, or empty
    Q_PROPERTY(QString thinkingVariant READ thinkingVariant NOTIFY modelsChanged)
    Q_PROPERTY(QStringList agentOptions READ agentOptions NOTIFY modelsChanged)
    Q_PROPERTY(QString activeAgent READ activeAgent NOTIFY modelsChanged)
    // [{name, status, error, tone, text, retry}] for every MCP server OpenCode uses
    Q_PROPERTY(QVariantList mcpServers READ mcpServers NOTIFY mcpChanged)

    // The open chat's permission requests and questions, oldest first
    Q_PROPERTY(RequestListModel *permissions READ permissions CONSTANT)
    Q_PROPERTY(RequestListModel *questions READ questions CONSTANT)
    // The agent's todo list for the open chat
    Q_PROPERTY(QVariantList todos READ todos NOTIFY todosChanged)
    // What each prompt of the open chat changed, newest first
    Q_PROPERTY(QVariantList changes READ changes NOTIFY changesChanged)
    Q_PROPERTY(int changedFiles READ changedFiles NOTIFY changesChanged)
    // A message for the user ({text, tone: error|info}), until the next action
    Q_PROPERTY(QVariantMap notice READ notice NOTIFY noticeChanged)
    // Why the broker ended the lease on the bob this window uses; empty while it holds
    Q_PROPERTY(QString lostReason READ lostReason NOTIFY lostChanged)
    // Set when the app joined a bob that runs with another bob.toml than the one it asked for
    Q_PROPERTY(bool restartOffer READ restartOffer NOTIFY restartOfferChanged)

public:
    Chat(Bob *bob, Prefs *prefs, QObject *parent = nullptr);
    ~Chat() override;

    static Chat *create(QQmlEngine *, QJSEngine *);
    static void setInstance(Chat *chat);

    QString phase() const { return m_phase; }
    QString connectError() const { return m_connectError; }
    QVariantMap connection() const { return m_client->connection().toVariantMap(); }
    QString serverVersion() const { return m_client->serverVersion(); }
    QString stream() const { return m_client->stream(); }
    QString streamDetail() const { return m_client->streamDetail(); }
    SessionListModel *sessions() const { return m_sessionList; }
    ThreadModel *thread() const { return m_thread; }
    QString currentId() const { return m_currentId; }
    QString title() const;
    bool busy() const { return isBusy(m_currentId); }
    bool hasMessages() const;
    bool compacting() const;
    QString revertID() const;
    bool running() const;
    QVariantMap usage() const { return m_usage; }
    QString draft() const { return m_draft; }
    void setDraft(const QString &text);
    QVariantList modelOptions() const;
    QString activeModel() const { return activeModelRef().key(); }
    QString activeModelLabel() const;
    QString thinkingVariant() const;
    QStringList agentOptions() const;
    QString activeAgent() const;
    QVariantList mcpServers() const;
    RequestListModel *permissions() const { return m_permissions; }
    RequestListModel *questions() const { return m_questions; }
    QVariantList todos() const;
    QVariantList changes() const;
    int changedFiles() const;
    QVariantMap notice() const { return m_notice; }
    QString lostReason() const;
    bool restartOffer() const { return m_restartOffer; }
    const SessionData &data() const { return m_client->data(); }

    // Connects to the OpenCode server of this connection (url, password, ...).
    Q_INVOKABLE void connectTo(const QVariantMap &connection);
    // Joins the user's bob, starting it with the chosen bob.toml when none runs, then connects.
    Q_INVOKABLE void joinBob();
    // Ends the app's lease on bob, if it holds one, and goes back to the connect screen.
    Q_INVOKABLE void leaveBob();
    // Stops the user's bob, for every app that holds it, and starts it with this app's bob.toml.
    Q_INVOKABLE void restartBob();
    // Keeps using the bob that runs with the other bob.toml.
    Q_INVOKABLE void dismissRestart();
    Q_INVOKABLE void disconnect();
    // Opens a chat; an empty id starts a new one.
    Q_INVOKABLE void selectSession(const QString &id);
    // Sends the draft to the open chat, or to a new one. It comes back when that fails.
    Q_INVOKABLE void sendDraft();
    // Sends a prompt the user did not write: a suggestion or a plugin's.
    Q_INVOKABLE void send(const QString &text);
    Q_INVOKABLE void abort();
    Q_INVOKABLE void renameSession(const QString &id, const QString &title);
    Q_INVOKABLE void deleteSession(const QString &id);
    // A request takes one answer; when that does not reach OpenCode, it can be answered again.
    // reply is once, always or reject
    Q_INVOKABLE void replyPermission(const QString &id, const QString &reply);
    // One list of chosen labels per question
    Q_INVOKABLE void replyQuestion(const QString &id, const QVariantList &answers);
    Q_INVOKABLE void rejectQuestion(const QString &id);
    // Summarises the open chat so the next prompts start from a short context.
    Q_INVOKABLE void compact();
    // Undoes a user message and everything after it; file changes too, in a workspace with git.
    Q_INVOKABLE void revert(const QString &messageID);
    Q_INVOKABLE void unrevert();
    // Adds text to the draft and focuses the composer, without sending.
    Q_INVOKABLE void insertPrompt(const QString &text);
    // Copies the open chat up to (not including) messageID into a new chat and opens it.
    Q_INVOKABLE void fork(const QString &messageID);
    // Asks OpenCode to connect to an MCP server again, then reloads every server's status.
    Q_INVOKABLE void reconnectMcp(const QString &name);
    Q_INVOKABLE void setNotice(const QString &text);
    Q_INVOKABLE void dismissNotice();
    Q_INVOKABLE void setModel(const QString &key);
    Q_INVOKABLE void setAgent(const QString &name);
    // Opens or closes a row of a thread (a tool call, the thinking, a summary).
    Q_INVOKABLE void setExpanded(const QString &key, bool expanded);
    // Asks again for the messages of a chat or a sub-agent that did not arrive.
    Q_INVOKABLE void loadAgain(const QString &sessionID);
    // A sub-agent's steps, loaded on demand and kept live by the event stream.
    Q_INVOKABLE ThreadModel *stepsModel(const QString &sessionID);
    Q_INVOKABLE void copyChat();
    Q_INVOKABLE void exportChat();
    // Up (`up`) or Down on the composer's edge: makes an earlier or later prompt the draft. Returns
    // false when there is none and the key moves the caret as usual.
    Q_INVOKABLE bool recall(bool up);

signals:
    void phaseChanged();
    void streamChanged();
    void currentChanged();
    void usageChanged();
    void modelsChanged();
    void mcpChanged();
    void todosChanged();
    void changesChanged();
    void noticeChanged();
    void lostChanged();
    void restartOfferChanged();
    void draftChanged();
    // The draft holds something for the user to go on with: focus the composer.
    void composeRequested();
    // The user opened or closed a row: the chat stays where it is.
    void rowToggled();

private:
    enum Dirty {
        SessionList = 1,
        Thread = 2,
        Current = 4,
        Usage = 8,
        Requests = 16,
        Todos = 32,
        Changes = 64,
        Children = 128,
    };

    void setPhase(const QString &phase, const QString &error = {});
    void fail(const ApiError &error);
    // A notice for a failed request, or nothing
    ChatClient::Done failNotice();
    // Sends the user's answer to the request `id`, unless one is on its way.
    void answer(const QString &id, const std::function<bool(ChatClient::Done)> &send);
    void touch(int dirty);
    void flush();
    void evaluateJoin();
    void onBobStatus();
    void onOpened();
    void onChanged(const QString &sessionID, int areas);
    void onSessionDeleted(const QString &sessionID);
    void setCurrent(const QString &id);
    // Forgets the open chat and an offered restart, as a new connection does.
    void resetViews();
    // Empties the thread and the steps of its sub-agents, for another chat.
    void resetThread();
    // A prompt as it was when it was sent
    struct Prompt
    {
        QString text;
        ModelRef model;
        QString agent;
        QString variant;
        // It was the draft, and is again when it does not arrive
        bool draft = false;
    };
    // The prompts to one chat that did not arrive yet. Each goes out once the one before it has
    // arrived, so that they get there in their order.
    struct Outbox
    {
        // Empty until OpenCode has made the chat
        QString sessionID;
        QList<Prompt> prompts;
    };
    // Sends a prompt to the open chat, or to a new one. Returns false when nothing can be sent now.
    bool submit(const QString &text, bool fromDraft);
    void makeChat(const std::shared_ptr<Outbox> &outbox);
    void sendNext(const std::shared_ptr<Outbox> &outbox);
    // Says why these prompts did not arrive, and makes them the draft again.
    void giveBack(const QList<Prompt> &prompts, const ApiError &error);
    // Puts a prompt that did not arrive in front of what was typed since.
    void returnToDraft(const QString &prompt);
    // Takes the prompt of the last undo out of the draft, and leaves what the user wrote.
    void takeOutUndone();
    bool isBusy(const QString &sessionID) const;
    ModelRef activeModelRef() const;
    // The agent the user picked while the server offers it, or empty
    QString pickedAgent() const;
    ThreadModel::Input threadInput(const QString &sessionID) const;
    void updateRequests();
    void updateUsage();

    Bob *m_bob;
    Prefs *m_prefs;
    ChatClient *m_client;
    QString m_phase = QStringLiteral("setup");
    QString m_connectError;
    bool m_awaitingJoin = false;
    // Offered once connected: bob already ran with another bob.toml
    bool m_offerRestart = false;
    bool m_restartOffer = false;

    QString m_currentId;
    // The chat to open after a reconnect, empty for a new one; not set before the first connection
    std::optional<QString> m_reopen;
    // The open chat's, while OpenCode makes the chat
    std::shared_ptr<Outbox> m_newChat;
    // By session, as long as a prompt to it is on its way
    QHash<QString, std::shared_ptr<Outbox>> m_outboxes;
    QString m_draft;
    // Drafts that are on their way to OpenCode
    QStringList m_sending;
    // What the last undo put at the end of the draft, until the user changes it, and its chat
    QString m_undone;
    QString m_undoneIn;
    QVariantMap m_notice;
    QVariantMap m_usage;
    QHash<QString, bool> m_expanded;
    QStringList m_sent;
    ChatLogic::Recall m_recall;

    // Requests whose answer is on its way
    QSet<QString> m_answering;

    SessionListModel *m_sessionList;
    ThreadModel *m_thread;
    RequestListModel *m_permissions;
    RequestListModel *m_questions;
    // The steps of the open chat's sub-agents, by their session
    QHash<QString, ThreadModel *> m_children;
    int m_dirty = 0;
    QTimer m_flush;
    QTimer m_usageTimer;
    QTimer m_clock;
};
