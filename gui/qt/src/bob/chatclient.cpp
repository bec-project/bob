#include "chatclient.h"

#include "eventstream.h"
#include "turns.h"

#include <algorithm>
#include <utility>

namespace {

// How often the MCP servers' status is asked again while connected: it changes without an event
// when one drops or comes back.
const int mcpPollMs = 20000;

QString str(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toString();
}

QJsonObject obj(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toObject();
}

QList<MessageEntry> parseEntries(const QJsonValue &value)
{
    QList<MessageEntry> entries;
    for (const QJsonValue &item : value.toArray()) {
        const QJsonObject object = item.toObject();
        MessageEntry entry;
        entry.info = object.value(QStringLiteral("info")).toObject();
        for (const QJsonValue &part : object.value(QStringLiteral("parts")).toArray())
            entry.parts << part.toObject();
        entries << entry;
    }
    return entries;
}

// Waits for several requests, then calls `done` once.
struct Gather
{
    int left = 0;
    std::function<void()> done;
    void finish()
    {
        if (--left == 0 && done)
            done();
    }
};

}  // namespace

ChatClient::ChatClient(QObject *parent)
    : QObject(parent)
{
    m_mcpTimer.setInterval(mcpPollMs);
    connect(&m_mcpTimer, &QTimer::timeout, this, &ChatClient::refreshMcp);
}

ChatClient::~ChatClient()
{
    stop();
}

QJsonObject ChatClient::model(const ModelRef &ref) const
{
    if (!ref.isValid())
        return {};
    for (const QJsonValue &provider : m_providers) {
        if (str(provider.toObject(), "id") == ref.providerID)
            return obj(obj(provider.toObject(), "models"), ref.modelID.toUtf8().constData());
    }
    return {};
}

ApiCallback ChatClient::guarded(std::function<void(const QJsonValue &, const std::optional<ApiError> &)> done)
{
    OpencodeApi *api = m_api;
    return [this, api, done](const QJsonValue &value, const std::optional<ApiError> &error) {
        if (current(api))
            done(value, error);
    };
}

// ---------- the connection ----------

void ChatClient::stop()
{
    if (m_events) {
        m_events->stop();
        m_events->deleteLater();
    }
    m_events = nullptr;
    if (m_api)
        m_api->deleteLater();
    m_api = nullptr;
    m_ready = false;
    m_log = std::make_shared<EventLog>();
    m_followed.clear();
    m_loading.clear();
    m_mcpTimer.stop();
    m_mcpAsked = false;
    m_mcpAskAgain = false;
    qDeleteAll(m_resync);
    m_resync.clear();
}

void ChatClient::close()
{
    stop();
    m_data = SessionData();
    m_connection = {};
    m_focus.clear();
    m_stream = QStringLiteral("closed");
    m_streamDetail.clear();
    emit streamChanged();
}

void ChatClient::giveUp(const QString &error)
{
    stop();
    m_connection = {};
    emit openFailed(error);
}

void ChatClient::open(const QJsonObject &connection)
{
    stop();
    m_api = new OpencodeApi(connection, this);
    m_connection = connection;
    m_serverVersion.clear();
    m_data = SessionData();
    m_focus.clear();
    m_mcpStatus = {};
    m_api->health(guarded([this](const QJsonValue &health, const std::optional<ApiError> &error) {
        // Older servers have no /global/health; the session list proves the password.
        if (error && error->status != 404) {
            giveUp(error->message);
            return;
        }
        m_serverVersion = str(health.toObject(), "version");
        loadSetup();
    }));
}

void ChatClient::loadSetup()
{
    struct Results
    {
        QJsonValue providers, config, agents;
        QString error;
    };
    OpencodeApi *api = m_api;
    auto results = std::make_shared<Results>();
    auto gather = std::make_shared<Gather>();
    gather->left = 3;
    gather->done = [this, api, results] {
        if (!current(api))
            return;
        if (!results->error.isEmpty()) {
            giveUp(results->error);
            return;
        }
        const QJsonObject providers = results->providers.toObject();
        const QJsonObject config = results->config.toObject();
        m_providers = providers.value(QStringLiteral("providers")).toArray();
        m_defaultModel = ModelRef::fromKey(str(config, "model"));
        const QJsonObject defaults = obj(providers, "default");
        if (!m_defaultModel.isValid() && !defaults.isEmpty())
            m_defaultModel = {defaults.begin().key(), defaults.begin().value().toString()};
        m_agents = results->agents.toArray();
        m_defaultAgent = str(config, "default_agent").isEmpty() ? QStringLiteral("build") : str(config, "default_agent");
        followEvents();
    };
    auto keep = [results, gather](QJsonValue Results::*part) {
        return [results, gather, part](const QJsonValue &value, const std::optional<ApiError> &error) {
            // an older server has models, but may lack the rest
            if (error && results->error.isEmpty() && (error->status != 404 || part == &Results::providers))
                results->error = error->message;
            (*results).*part = value;
            gather->finish();
        };
    };
    api->providers(keep(&Results::providers));
    api->config(keep(&Results::config));
    api->agents(keep(&Results::agents));
    // OpenCode answers once it has tried every MCP server, which takes long when one hangs
    refreshMcp();
}

// The lists are loaded each time the stream opens: from then on events tell what changes, and what
// happened before is in the lists.
void ChatClient::followEvents()
{
    auto *events = new EventStream(m_api, this);
    m_events = events;
    connect(events, &EventStream::event, this, &ChatClient::onEvent);
    connect(events, &EventStream::opened, this, [this](bool reconnected) {
        m_log = std::make_shared<EventLog>();
        refreshLists([this](bool ok, const QString &error) {
            if (!m_ready && !ok) {
                giveUp(error);
                return;
            }
            if (!m_ready) {
                m_ready = true;
                m_mcpTimer.start();
                emit opened();
            }
            if (!error.isEmpty())
                emit failed({0, error});
        });
        if (!reconnected)
            return;
        const QSet<QString> followed = m_followed;
        for (const QString &id : followed)
            loadMessages(id);
        loadExtras(m_focus);
        refreshMcp();
    });
    connect(events, &EventStream::stateChanged, this, [this](const QString &state, const QString &detail) {
        m_stream = state;
        m_streamDetail = detail;
        emit streamChanged();
        if (!m_ready && state == QStringLiteral("retrying"))
            giveUp(QStringLiteral("Cannot follow %1: %2").arg(m_api->base(), detail));
    });
    connect(events, &EventStream::unauthorized, this, [this] {
        close();
        emit unauthorized();
    });
    events->start();
}

ChatClient::Load ChatClient::beginLoad()
{
    ++m_log->loads;
    return {m_log, m_log->events.size()};
}

std::optional<QList<QJsonObject>> ChatClient::endLoad(const Load &load)
{
    if (load.log != m_log)
        return std::nullopt;
    const QList<QJsonObject> since = m_log->events.mid(load.from);
    if (--m_log->loads == 0)
        m_log->events.clear();
    return since;
}

void ChatClient::refreshLists(std::function<void(bool, const QString &)> done)
{
    struct Results
    {
        std::optional<QJsonValue> sessions, status, permissions, questions;
        QString error;
    };
    OpencodeApi *api = m_api;
    const Load load = beginLoad();
    auto results = std::make_shared<Results>();
    auto gather = std::make_shared<Gather>();
    gather->left = 4;
    gather->done = [this, api, load, results, done] {
        if (!current(api))
            return;
        const auto since = endLoad(load);
        if (!since)
            return;
        auto byId = [](const QJsonValue &list) {
            QHash<QString, QJsonObject> objects;
            for (const QJsonValue &item : list.toArray())
                objects.insert(str(item.toObject(), "id"), item.toObject());
            return objects;
        };
        if (results->sessions) {
            const QHash<QString, QJsonObject> before = std::exchange(m_data.sessions, {});
            m_data.parents.clear();
            for (const QJsonValue &session : results->sessions->toArray())
                addSession(m_data, session.toObject());
            // a chat that went on while the stream was down is past its last error
            m_data.errors.removeIf([&](const auto &error) {
                return updatedAt(before.value(error.key())) != updatedAt(m_data.sessions.value(error.key()));
            });
        }
        if (results->status) {
            m_data.status.clear();
            const QJsonObject status = results->status->toObject();
            for (auto it = status.begin(); it != status.end(); ++it)
                m_data.status.insert(it.key(), it.value().toObject());
        }
        if (results->permissions)
            m_data.permissions = byId(*results->permissions);
        if (results->questions)
            m_data.questions = byId(*results->questions);
        dropRequests(m_data, [this, known = results->status.has_value()](const QJsonObject &request) {
            return (known && isIdle(m_data.status.value(str(request, "sessionID")))) || isAskerOver(m_data, request);
        });
        for (const QJsonObject &event : *since) {
            if (changesLists(event))
                applyEvent(m_data, event);
        }
        // the messages of a session that asks hold the call it asks for, and say whether that goes on
        for (const auto &requests : {m_data.permissions, m_data.questions}) {
            for (const QJsonObject &request : requests)
                needMessages(str(request, "sessionID"));
        }
        emit changed(QString(), EventEffect::Sessions | EventEffect::Status | EventEffect::Requests);
        done(results->sessions.has_value(), results->error);
    };
    auto keep = [results, gather](std::optional<QJsonValue> Results::*list) {
        return [results, gather, list](const QJsonValue &value, const std::optional<ApiError> &error) {
            if (!error)
                (*results).*list = value;
            // an older server has sessions, but may lack the other lists
            else if (results->error.isEmpty() && (error->status != 404 || list == &Results::sessions))
                results->error = error->message;
            gather->finish();
        };
    };
    api->sessions(keep(&Results::sessions));
    api->sessionStatus(keep(&Results::status));
    api->permissions(keep(&Results::permissions));
    api->questions(keep(&Results::questions));
}

void ChatClient::refreshMcp()
{
    if (!m_api)
        return;
    if (m_mcpAsked) {
        m_mcpAskAgain = true;
        return;
    }
    m_mcpAsked = true;
    m_api->mcpStatus(guarded([this](const QJsonValue &value, const std::optional<ApiError> &error) {
        m_mcpAsked = false;
        if (m_mcpAskAgain) {
            m_mcpAskAgain = false;
            refreshMcp();
        }
        if (error || value.toObject() == m_mcpStatus)
            return;
        m_mcpStatus = value.toObject();
        emit mcpChanged();
    }));
}

void ChatClient::onEvent(const QJsonObject &event)
{
    if (m_log->loads > 0)
        m_log->events << event;
    const QString type = str(event, "type");
    if (type == QStringLiteral("mcp.tools.changed"))
        refreshMcp();
    const EventEffect effect = applyEvent(m_data, event);
    if (effect.changed())
        emit changed(effect.sessionID, effect.areas);
    const QJsonObject properties = event.value(QStringLiteral("properties")).toObject();
    if (type == QStringLiteral("permission.asked"))
        needMessages(str(properties, "sessionID"));
    if (type == QStringLiteral("session.idle"))
        resync(str(properties, "sessionID"));
    const QString deleted = deletedSession(event);
    if (!deleted.isEmpty()) {
        delete m_resync.take(deleted);
        m_followed.remove(deleted);
        m_loading.remove(deleted);
        emit sessionDeleted(deleted);
    }
}

void ChatClient::forget(const QString &sessionID)
{
    onEvent({{QStringLiteral("type"), QStringLiteral("session.deleted")},
             {QStringLiteral("properties"), QJsonObject{{QStringLiteral("info"), QJsonObject{{QStringLiteral("id"), sessionID}}}}}});
}

// ---------- loading a session ----------

bool ChatClient::isMissing(const QString &sessionID) const
{
    return m_followed.contains(sessionID) && !isLoading(sessionID) && !m_data.messages.contains(sessionID);
}

void ChatClient::needMessages(const QString &sessionID)
{
    if (!m_data.messages.contains(sessionID) && !isLoading(sessionID))
        loadMessages(sessionID);
}

void ChatClient::loadMessages(const QString &sessionID)
{
    if (!m_api || sessionID.isEmpty())
        return;
    m_followed.insert(sessionID);
    m_loading.insert(sessionID);
    emit changed(sessionID, EventEffect::Messages);
    m_api->messages(sessionID, guarded([this, sessionID, load = beginLoad()](const QJsonValue &value, const std::optional<ApiError> &error) {
        const auto since = endLoad(load);
        if (!since)
            return;
        if (std::any_of(since->cbegin(), since->cend(), [&](const QJsonObject &event) { return deletedSession(event) == sessionID; }))
            return;
        m_loading.remove(sessionID);
        // deleted while the event stream was down
        if (error && error->status == 404) {
            forget(sessionID);
            return;
        }
        if (error) {
            emit failed(*error);
        } else {
            const QList<MessageEntry> before = m_data.messages.value(sessionID);
            m_data.messages.insert(sessionID, parseEntries(value));
            for (const QJsonObject &event : *since) {
                if (messageSession(event) == sessionID)
                    applyEvent(m_data, event);
            }
            keepStreamedText(m_data.messages[sessionID], before);
            dropRequests(m_data, [&](const QJsonObject &request) {
                return str(request, "sessionID") == sessionID && isAskerOver(m_data, request);
            });
            if (sessionID == m_focus)
                loadChanges(sessionID);
        }
        // a pending request shows its tool call, which these messages may hold
        emit changed(sessionID, EventEffect::Messages | EventEffect::Requests);
    }));
}

// The session-wide diff stays empty in OpenCode 1.18, so changes are asked per prompt, and only for
// the prompts whose answers report changed files (a patch part).
void ChatClient::loadChanges(const QString &sessionID)
{
    OpencodeApi *api = m_api;
    if (!api || !m_data.messages.contains(sessionID))
        return;
    const QList<MessageEntry> entries = m_data.messages.value(sessionID);
    // what a prompt changed stays known when it cannot be asked again
    QHash<QString, QJsonArray> known;
    for (const PromptChanges &change : m_data.changes.value(sessionID))
        known.insert(change.messageID, change.files);
    QList<PromptChanges> prompts;
    for (const Turn &turn : groupTurns(entries)) {
        if (turn.user < 0)
            continue;
        bool patched = false;
        for (int index : turn.steps) {
            for (const QJsonObject &part : entries[index].parts)
                patched = patched || str(part, "type") == QStringLiteral("patch");
        }
        if (patched)
            prompts << PromptChanges{turn.id, promptText(entries[turn.user]), known.value(turn.id)};
    }
    auto collected = std::make_shared<QList<PromptChanges>>(prompts);
    auto failure = std::make_shared<std::optional<ApiError>>();
    auto gather = std::make_shared<Gather>();
    gather->left = int(prompts.size()) + 1;
    gather->done = [this, api, sessionID, collected, failure] {
        // the chat may be deleted by now
        if (!current(api) || !m_data.messages.contains(sessionID))
            return;
        QList<PromptChanges> changes;
        for (const PromptChanges &change : *collected) {
            if (!change.files.isEmpty())
                changes << change;
        }
        m_data.changes.insert(sessionID, changes);
        emit changed(sessionID, EventEffect::Changes);
        if (*failure)
            emit failed(**failure);
    };
    for (int i = 0; i < prompts.size(); ++i) {
        api->diff(sessionID, prompts[i].messageID, [collected, failure, gather, i](const QJsonValue &value, const std::optional<ApiError> &error) {
            if (!error)
                (*collected)[i].files = value.toArray();
            else if (error->status != 404)
                *failure = error;
            gather->finish();
        });
    }
    gather->finish();
}

void ChatClient::loadExtras(const QString &sessionID)
{
    if (!m_api || sessionID.isEmpty())
        return;
    m_api->todos(sessionID, guarded([this, sessionID, load = beginLoad()](const QJsonValue &value, const std::optional<ApiError> &error) {
        const auto since = endLoad(load);
        if (!since || error)
            return;
        m_data.todos.insert(sessionID, value.toArray());
        for (const QJsonObject &event : *since) {
            if (str(event, "type") == QStringLiteral("todo.updated"))
                applyEvent(m_data, event);
        }
        emit changed(sessionID, EventEffect::Todos);
    }));
    // messages that are on their way load their changes when they arrive
    if (!isLoading(sessionID))
        loadChanges(sessionID);
}

// After a turn ends, fetch the session once more so a missed event cannot leave it stale.
void ChatClient::resync(const QString &sessionID)
{
    QTimer *timer = m_resync.value(sessionID);
    if (!timer) {
        timer = new QTimer(this);
        timer->setSingleShot(true);
        timer->setInterval(300);
        connect(timer, &QTimer::timeout, this, [this, sessionID] {
            if (m_followed.contains(sessionID))
                loadMessages(sessionID);
            if (sessionID == m_focus)
                loadExtras(sessionID);
        });
        m_resync.insert(sessionID, timer);
    }
    timer->start();
}

// ---------- requests ----------

bool ChatClient::createSession(Created done)
{
    if (!m_api)
        return false;
    m_api->createSession(guarded([this, done](const QJsonValue &value, const std::optional<ApiError> &error) {
        if (error) {
            done({}, error);
            return;
        }
        const QJsonObject session = value.toObject();
        const QString id = str(session, "id");
        m_data.sessions.insert(id, session);
        m_data.messages.insert(id, {});
        m_followed.insert(id);
        emit changed(id, EventEffect::Sessions | EventEffect::Messages);
        done(id, std::nullopt);
    }));
    return true;
}

bool ChatClient::prompt(const QString &sessionID, const QString &text, const ModelRef &model, const QString &agent,
                        const QString &variant, Done done)
{
    if (!m_api)
        return false;
    m_data.errors.remove(sessionID);
    emit changed(sessionID, EventEffect::Errors);
    needMessages(sessionID);
    m_api->prompt(sessionID, text, model, agent, variant,
                  guarded([done](const QJsonValue &, const std::optional<ApiError> &error) { done(error); }));
    return true;
}

bool ChatClient::abort(const QString &sessionID, Done done)
{
    if (!m_api)
        return false;
    m_api->abort(sessionID, guarded([done](const QJsonValue &, const std::optional<ApiError> &error) { done(error); }));
    return true;
}

bool ChatClient::renameSession(const QString &sessionID, const QString &title, Done done)
{
    if (!m_api)
        return false;
    m_api->renameSession(sessionID, title, guarded([this, sessionID, done](const QJsonValue &value, const std::optional<ApiError> &error) {
        if (!error) {
            m_data.sessions.insert(sessionID, value.toObject());
            emit changed(sessionID, EventEffect::Sessions);
        }
        done(error);
    }));
    return true;
}

bool ChatClient::deleteSession(const QString &sessionID, Done done)
{
    if (!m_api)
        return false;
    m_api->deleteSession(sessionID, guarded([this, sessionID, done](const QJsonValue &, const std::optional<ApiError> &error) {
        if (!error)
            forget(sessionID);
        done(error);
    }));
    return true;
}

bool ChatClient::replyPermission(const QString &id, const QString &reply, Done done)
{
    if (!m_api)
        return false;
    m_api->replyPermission(id, reply, guarded([this, id, done](const QJsonValue &, const std::optional<ApiError> &error) {
        if (!error) {
            m_data.permissions.remove(id);
            emit changed(QString(), EventEffect::Requests);
        }
        done(error);
    }));
    return true;
}

bool ChatClient::replyQuestion(const QString &id, const QJsonArray &answers, Done done)
{
    if (!m_api)
        return false;
    m_api->replyQuestion(id, answers, guarded([this, id, done](const QJsonValue &, const std::optional<ApiError> &error) {
        if (!error) {
            m_data.questions.remove(id);
            emit changed(QString(), EventEffect::Requests);
        }
        done(error);
    }));
    return true;
}

bool ChatClient::rejectQuestion(const QString &id, Done done)
{
    if (!m_api)
        return false;
    m_api->rejectQuestion(id, guarded([this, id, done](const QJsonValue &, const std::optional<ApiError> &error) {
        if (!error) {
            m_data.questions.remove(id);
            emit changed(QString(), EventEffect::Requests);
        }
        done(error);
    }));
    return true;
}

bool ChatClient::compact(const QString &sessionID, const ModelRef &model, Done done)
{
    if (!m_api)
        return false;
    m_api->compact(sessionID, model, guarded([done](const QJsonValue &, const std::optional<ApiError> &error) { done(error); }));
    return true;
}

bool ChatClient::revert(const QString &sessionID, const QString &messageID, Done done)
{
    if (!m_api)
        return false;
    m_api->revert(sessionID, messageID, guarded([this, sessionID, done](const QJsonValue &value, const std::optional<ApiError> &error) {
        if (!error) {
            m_data.sessions.insert(sessionID, value.toObject());
            loadExtras(sessionID);
            emit changed(sessionID, EventEffect::Sessions | EventEffect::Changes);
        }
        done(error);
    }));
    return true;
}

bool ChatClient::unrevert(const QString &sessionID, Done done)
{
    if (!m_api)
        return false;
    m_api->unrevert(sessionID, guarded([this, sessionID, done](const QJsonValue &value, const std::optional<ApiError> &error) {
        if (!error) {
            m_data.sessions.insert(sessionID, value.toObject());
            loadExtras(sessionID);
            emit changed(sessionID, EventEffect::Sessions | EventEffect::Changes);
        }
        done(error);
    }));
    return true;
}

bool ChatClient::fork(const QString &sessionID, const QString &messageID, Created done)
{
    if (!m_api)
        return false;
    m_api->fork(sessionID, messageID, guarded([this, done](const QJsonValue &value, const std::optional<ApiError> &error) {
        if (error) {
            done({}, error);
            return;
        }
        const QJsonObject session = value.toObject();
        const QString id = str(session, "id");
        m_data.sessions.insert(id, session);
        emit changed(id, EventEffect::Sessions);
        done(id, std::nullopt);
    }));
    return true;
}

bool ChatClient::reconnectMcp(const QString &name, Done done)
{
    if (!m_api)
        return false;
    QJsonObject entry = m_mcpStatus.value(name).toObject();
    entry.insert(QStringLiteral("status"), QStringLiteral("connecting"));
    entry.remove(QStringLiteral("error"));
    m_mcpStatus.insert(name, entry);
    emit mcpChanged();
    m_api->mcpConnect(name, guarded([this, done](const QJsonValue &, const std::optional<ApiError> &error) {
        done(error);
        refreshMcp();
    }));
    return true;
}
