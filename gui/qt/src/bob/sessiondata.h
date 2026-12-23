#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>

#include <functional>

// One message with its parts, as GET /session/{id}/message returns it.
struct MessageEntry
{
    QJsonObject info;
    QList<QJsonObject> parts;

    QString id() const { return info.value(QStringLiteral("id")).toString(); }
    QString role() const { return info.value(QStringLiteral("role")).toString(); }

    bool operator==(const MessageEntry &other) const { return info == other.info && parts == other.parts; }
};

// The workspace changes one prompt led to (OpenCode diffs the snapshots around it).
struct PromptChanges
{
    QString messageID;
    QString prompt;
    QJsonArray files;
};

// Everything the event stream keeps current, keyed by id.
struct SessionData
{
    // The chats
    QHash<QString, QJsonObject> sessions;
    // The session each sub-agent's session works for
    QHash<QString, QString> parents;
    QHash<QString, QJsonObject> status;
    // Messages of the sessions that were opened, oldest first
    QHash<QString, QList<MessageEntry>> messages;
    QHash<QString, QJsonObject> permissions;
    QHash<QString, QJsonObject> questions;
    // The last error a session reported, until its next prompt
    QHash<QString, QString> errors;
    // What each prompt of a chat changed in the workspace, oldest first
    QHash<QString, QList<PromptChanges>> changes;
    // The agent's todo list per chat
    QHash<QString, QJsonArray> todos;
};

// What one event changed, so only those views are refreshed.
struct EventEffect
{
    enum Area {
        None = 0,
        Sessions = 1,
        Status = 2,
        Messages = 4,
        Requests = 8,
        Errors = 16,
        Todos = 32,
        Changes = 64,
    };
    int areas = None;
    // The session whose messages, status, error or todos changed
    QString sessionID;

    bool changed() const { return areas != None; }
};

// Applies one server event.
EventEffect applyEvent(SessionData &data, const QJsonObject &event);

// Drops the requests of answers that stopped: OpenCode goes on listing what a stopped answer asked,
// and sends no event for it, but nothing waits for the reply any more. Says whether there were any.
bool dropRequests(SessionData &data, const std::function<bool(const QJsonObject &request)> &stopped);
// Whether the step that sent a request is over, as far as its session's messages are loaded.
bool isAskerOver(const SessionData &data, const QJsonObject &request);

// Adds a session as the server describes it. Says whether it is a chat, not a sub-agent's session.
bool addSession(SessionData &data, const QJsonObject &info);

// The chat a session belongs to: itself, or the one its sub-agent works for.
QString chatOf(const SessionData &data, QString sessionID);

// Whether a session's status says that it does not run.
bool isIdle(const QJsonObject &status);

// Whether a step of an answer failed or was stopped.
bool hasError(const QJsonObject &info);
// Whether a step of an answer is over, however it ended.
bool isOver(const QJsonObject &info);

// Whether an event changes the sessions, their status or error, the permission requests or the questions.
bool changesLists(const QJsonObject &event);
// The session whose messages an event changes; empty when it changes none.
QString messageSession(const QJsonObject &event);
// The session an event deletes; empty when it deletes none.
QString deletedSession(const QJsonObject &event);

// Gives messages just loaded the text their running parts had before: OpenCode sends that text in
// deltas and stores it only when the part ends.
void keepStreamedText(QList<MessageEntry> &loaded, const QList<MessageEntry> &before);

// What an error object says, for the user.
QString errorText(const QJsonValue &error);

// When a session last changed, in milliseconds.
double updatedAt(const QJsonObject &session);

// Sessions newest first.
QList<QJsonObject> sortedSessions(const QHash<QString, QJsonObject> &sessions);

// The text the user typed in a message, without parts OpenCode added.
QString promptText(const MessageEntry &entry, const QString &separator = QStringLiteral("\n"));
