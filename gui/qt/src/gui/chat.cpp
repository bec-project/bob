#include "chat.h"

#include "bob.h"
#include "connection.h"
#include "desktop.h"
#include "prefs.h"
#include "sessionlistmodel.h"
#include "turns.h"

#include <QDateTime>
#include <QGuiApplication>
#include <QClipboard>

#include <memory>

namespace {

Chat *instance = nullptr;

QString str(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toString();
}

QJsonObject obj(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toObject();
}

struct McpState
{
    const char *tone;
    const char *text;
};

McpState mcpState(const QString &status)
{
    if (status == QStringLiteral("connected"))
        return {"ok", "connected"};
    if (status == QStringLiteral("connecting"))
        return {"warn pulse", "connecting…"};
    if (status == QStringLiteral("disabled"))
        return {"", "switched off in OpenCode's configuration"};
    if (status == QStringLiteral("failed"))
        return {"error", "cannot connect"};
    if (status == QStringLiteral("needs_auth"))
        return {"warn", "needs authorization"};
    if (status == QStringLiteral("needs_client_registration"))
        return {"warn", "needs client registration"};
    return {"warn", nullptr};
}

}  // namespace

Chat::Chat(Bob *bob, Prefs *prefs, QObject *parent)
    : QObject(parent)
    , m_bob(bob)
    , m_prefs(prefs)
    , m_client(new ChatClient(this))
    , m_sessionList(new SessionListModel(this))
    , m_thread(new ThreadModel(false, this))
    , m_permissions(new RequestListModel(this))
    , m_questions(new RequestListModel(this))
{
    m_flush.setSingleShot(true);
    m_flush.setInterval(16);
    connect(&m_flush, &QTimer::timeout, this, &Chat::flush);
    // the totals of a running chat include the time it has been answering
    m_usageTimer.setInterval(500);
    connect(&m_usageTimer, &QTimer::timeout, this, [this] { touch(Usage); });
    // relative times and day groups in the chat list
    m_clock.setInterval(30000);
    m_clock.start();
    connect(&m_clock, &QTimer::timeout, this, [this] { touch(SessionList); });
    connect(m_bob, &Bob::statusChanged, this, &Chat::onBobStatus);
    connect(m_prefs, &Prefs::changed, this, &Chat::modelsChanged);
    connect(m_client, &ChatClient::opened, this, &Chat::onOpened);
    connect(m_client, &ChatClient::openFailed, this, [this](const QString &error) {
        setPhase(QStringLiteral("setup"), error);
    });
    connect(m_client, &ChatClient::unauthorized, this, [this] {
        disconnect();
        setPhase(QStringLiteral("setup"),
                 QStringLiteral("The server no longer accepts this password: bob was restarted and has a new one. "
                                "Connect to the bob that runs now."));
    });
    connect(m_client, &ChatClient::changed, this, &Chat::onChanged);
    connect(m_client, &ChatClient::sessionDeleted, this, &Chat::onSessionDeleted);
    connect(m_client, &ChatClient::mcpChanged, this, &Chat::mcpChanged);
    connect(m_client, &ChatClient::streamChanged, this, &Chat::streamChanged);
    connect(m_client, &ChatClient::failed, this, &Chat::fail);
    m_thread->update(threadInput(QString()));

    // Connect to the bob that Bob holds or is joining: it joins by itself when the app opens
    // (unless that is switched off).
    const BobStatus status = m_bob->bobStatus();
    if (status.state == BobStatus::Joined || status.state == BobStatus::Joining)
        joinBob();
    else if (status.state == BobStatus::Lost)
        m_connectError = status.reason;
    else
        m_connectError = status.error;
}

Chat::~Chat() = default;

Chat *Chat::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(instance, QJSEngine::CppOwnership);
    return instance;
}

void Chat::setInstance(Chat *chat)
{
    instance = chat;
}

void Chat::setPhase(const QString &phase, const QString &error)
{
    m_phase = phase;
    m_connectError = error;
    emit phaseChanged();
}

void Chat::fail(const ApiError &error)
{
    m_notice = {{QStringLiteral("text"), error.message}, {QStringLiteral("tone"), QStringLiteral("error")}};
    emit noticeChanged();
}

ChatClient::Done Chat::failNotice()
{
    return [this](const std::optional<ApiError> &error) {
        if (error)
            fail(*error);
    };
}

void Chat::touch(int dirty)
{
    m_dirty |= dirty;
    if (!m_flush.isActive())
        m_flush.start();
}

// ---------- what the window reads ----------

QString Chat::title() const
{
    if (m_currentId.isEmpty())
        return QStringLiteral("New chat");
    const QString title = str(m_client->data().sessions.value(m_currentId), "title");
    return title.isEmpty() ? QStringLiteral("Untitled") : title;
}

bool Chat::hasMessages() const
{
    return !m_currentId.isEmpty() && !m_client->data().messages.value(m_currentId).isEmpty();
}

bool Chat::compacting() const
{
    const QJsonValue compacting = obj(m_client->data().sessions.value(m_currentId), "time").value(QStringLiteral("compacting"));
    return !compacting.isUndefined() && !compacting.isNull() && compacting.toVariant().toBool();
}

QString Chat::revertID() const
{
    return str(obj(m_client->data().sessions.value(m_currentId), "revert"), "messageID");
}

bool Chat::isBusy(const QString &sessionID) const
{
    return !isIdle(m_client->data().status.value(sessionID));
}

bool Chat::running() const
{
    if (busy())
        return true;
    for (auto it = m_children.cbegin(); it != m_children.cend(); ++it) {
        if (isBusy(it.key()))
            return true;
    }
    return false;
}

ModelRef Chat::activeModelRef() const
{
    const ModelRef picked = ModelRef::fromKey(m_prefs->model());
    if (picked.isValid() && !m_client->model(picked).isEmpty())
        return picked;
    return m_client->defaultModel();
}

QVariantList Chat::modelOptions() const
{
    QVariantList options;
    const QJsonArray providers = m_client->providers();
    for (const QJsonValue &value : providers) {
        const QJsonObject provider = value.toObject();
        const QJsonObject models = obj(provider, "models");
        for (auto it = models.begin(); it != models.end(); ++it) {
            const QJsonObject model = it.value().toObject();
            const QString name = str(model, "name").isEmpty() ? it.key() : str(model, "name");
            options << QVariantMap{
                {QStringLiteral("key"), str(provider, "id") + QLatin1Char('/') + it.key()},
                {QStringLiteral("label"), providers.size() > 1 ? str(provider, "name") + QStringLiteral(" · ") + name : name},
            };
        }
    }
    return options;
}

QString Chat::activeModelLabel() const
{
    const ModelRef ref = activeModelRef();
    for (const QVariant &option : modelOptions()) {
        if (option.toMap().value(QStringLiteral("key")).toString() == ref.key())
            return option.toMap().value(QStringLiteral("label")).toString();
    }
    return ref.isValid() ? ref.modelID : QStringLiteral("no model");
}

QString Chat::thinkingVariant() const
{
    return ChatLogic::noThinkingVariant(m_client->model(activeModelRef()));
}

QStringList Chat::agentOptions() const
{
    QStringList names;
    for (const QJsonValue &value : m_client->agents()) {
        const QJsonObject agent = value.toObject();
        if (str(agent, "mode") != QStringLiteral("subagent") && !agent.value(QStringLiteral("hidden")).toBool())
            names << str(agent, "name");
    }
    return names;
}

QString Chat::pickedAgent() const
{
    const QString picked = m_prefs->agent();
    return agentOptions().contains(picked) ? picked : QString();
}

QString Chat::activeAgent() const
{
    const QString picked = pickedAgent();
    return picked.isEmpty() ? m_client->defaultAgent() : picked;
}

QVariantList Chat::mcpServers() const
{
    QVariantList servers;
    const QJsonObject mcp = m_client->mcpStatus();
    for (auto it = mcp.begin(); it != mcp.end(); ++it) {
        const QJsonObject entry = it.value().toObject();
        const QString status = str(entry, "status");
        const McpState state = mcpState(status);
        const QString text = state.text ? QString::fromUtf8(state.text) : status;
        const QString error = str(entry, "error");
        const bool retry = status != QStringLiteral("connected") && status != QStringLiteral("connecting")
            && status != QStringLiteral("disabled");
        const QString detail = QStringLiteral("MCP server %1: %2%3")
                                   .arg(it.key(), text, error.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(error));
        servers << QVariantMap{
            {QStringLiteral("name"), it.key()},
            {QStringLiteral("status"), status},
            {QStringLiteral("error"), error},
            {QStringLiteral("tone"), QString::fromUtf8(state.tone)},
            {QStringLiteral("text"), text},
            {QStringLiteral("retry"), retry},
            {QStringLiteral("detail"), retry ? detail + QStringLiteral(". Click to connect again.") : detail},
        };
    }
    return servers;
}

void Chat::updateRequests()
{
    const auto mine = [this](const QHash<QString, QJsonObject> &requests) {
        QList<QJsonObject> list;
        for (const QJsonObject &request : requests) {
            if (chatOf(m_client->data(), str(request, "sessionID")) == m_currentId)
                list << request;
        }
        std::sort(list.begin(), list.end(), [](const QJsonObject &a, const QJsonObject &b) { return str(a, "id") < str(b, "id"); });
        return list;
    };
    QList<RequestListModel::Row> permissions;
    for (const QJsonObject &request : mine(m_client->data().permissions)) {
        const QList<MessageEntry> entries = m_client->data().messages.value(str(request, "sessionID"));
        const QString callID = str(obj(request, "tool"), "callID");
        QJsonObject tool;
        for (auto entry = entries.crbegin(); entry != entries.crend() && tool.isEmpty() && !callID.isEmpty(); ++entry) {
            for (const QJsonObject &part : entry->parts) {
                if (str(part, "type") == QStringLiteral("tool") && str(part, "callID") == callID) {
                    tool = part;
                    break;
                }
            }
        }
        const ChatLogic::PermissionView view = ChatLogic::describePermission(request, tool);
        QStringList always;
        for (const QJsonValue &pattern : request.value(QStringLiteral("always")).toArray())
            always << pattern.toString();
        const QString id = str(request, "id");
        permissions << RequestListModel::Row{id,
                                             {{QStringLiteral("id"), id},
                                              {QStringLiteral("title"), view.title},
                                              {QStringLiteral("detail"), view.detail},
                                              {QStringLiteral("tool"), str(tool, "tool")},
                                              {QStringLiteral("toolInput"), obj(obj(tool, "state"), "input").toVariantMap()},
                                              {QStringLiteral("permission"), str(request, "permission")},
                                              {QStringLiteral("subAgent"), str(request, "sessionID") != m_currentId},
                                              {QStringLiteral("always"), always}},
                                             m_answering.contains(id)};
    }
    m_permissions->update(permissions);
    QList<RequestListModel::Row> questions;
    for (const QJsonObject &request : mine(m_client->data().questions))
        questions << RequestListModel::Row{str(request, "id"), request.toVariantMap(), m_answering.contains(str(request, "id"))};
    m_questions->update(questions);
}

QVariantList Chat::todos() const
{
    return m_client->data().todos.value(m_currentId).toVariantList();
}

QVariantList Chat::changes() const
{
    const QList<PromptChanges> changes = m_client->data().changes.value(m_currentId);
    const QString revert = revertID();
    QVariantList list;
    for (auto it = changes.crbegin(); it != changes.crend(); ++it) {
        list << QVariantMap{
            {QStringLiteral("messageID"), it->messageID},
            {QStringLiteral("prompt"), it->prompt},
            {QStringLiteral("undone"), !revert.isEmpty() && it->messageID >= revert},
            {QStringLiteral("files"), it->files.toVariantList()},
        };
    }
    return list;
}

int Chat::changedFiles() const
{
    QSet<QString> files;
    for (const PromptChanges &change : m_client->data().changes.value(m_currentId)) {
        for (const QJsonValue &file : change.files)
            files.insert(str(file.toObject(), "file"));
    }
    return int(files.size());
}

QString Chat::lostReason() const
{
    const BobStatus status = m_bob->bobStatus();
    if (status.state != BobStatus::Lost || status.name != str(m_client->connection(), "name"))
        return {};
    return status.reason;
}

// ---------- refreshing the views ----------

ThreadModel::Input Chat::threadInput(const QString &sessionID) const
{
    ThreadModel::Input input;
    auto entries = m_client->data().messages.constFind(sessionID);
    input.entries = sessionID.isEmpty() || entries == m_client->data().messages.cend() ? nullptr : &entries.value();
    input.loading = m_client->isLoading(sessionID);
    input.missing = m_client->isMissing(sessionID) ? sessionID : QString();
    input.busy = isBusy(sessionID);
    for (const QJsonObject &request : m_client->data().permissions) {
        if (str(request, "sessionID") == sessionID)
            input.permissions << request;
    }
    input.revertID = str(obj(m_client->data().sessions.value(sessionID), "revert"), "messageID");
    input.sessionError = m_client->data().errors.value(sessionID);
    input.status = m_client->data().status.value(sessionID);
    input.expanded = &m_expanded;
    return input;
}

void Chat::flush()
{
    const int dirty = m_dirty;
    m_dirty = 0;
    if (dirty & SessionList) {
        QSet<QString> waiting;
        for (const QJsonObject &request : m_client->data().permissions)
            waiting.insert(chatOf(m_client->data(), str(request, "sessionID")));
        for (const QJsonObject &request : m_client->data().questions)
            waiting.insert(chatOf(m_client->data(), str(request, "sessionID")));
        const QDate today = QDate::currentDate();
        QList<SessionListModel::Row> rows;
        for (const QJsonObject &session : sortedSessions(m_client->data().sessions)) {
            const QString id = str(session, "id");
            const double updated = updatedAt(session);
            rows << SessionListModel::Row{id,
                                          str(session, "title"),
                                          updated,
                                          ChatLogic::dayGroup(updated, today),
                                          isBusy(id),
                                          waiting.contains(id)};
        }
        m_sessionList->update(rows);
    }
    if (dirty & Thread)
        m_thread->update(threadInput(m_currentId));
    if (dirty & Children) {
        // a copy: a new row can show a sub-agent of the sub-agent
        const QHash<QString, ThreadModel *> children = m_children;
        for (auto it = children.cbegin(); it != children.cend(); ++it)
            it.value()->update(threadInput(it.key()));
    }
    if (dirty & Usage)
        updateUsage();
    if (dirty & Current) {
        if (running() != m_usageTimer.isActive()) {
            if (running())
                m_usageTimer.start();
            else
                m_usageTimer.stop();
        }
        emit currentChanged();
    }
    if (dirty & Requests)
        updateRequests();
    if (dirty & Todos)
        emit todosChanged();
    if (dirty & Changes)
        emit changesChanged();
}

void Chat::updateUsage()
{
    const QList<MessageEntry> entries = m_client->data().messages.value(m_currentId);
    const QList<Turn> turns = groupTurns(entries);
    if (m_currentId.isEmpty() || turns.isEmpty()) {
        if (!m_usage.isEmpty()) {
            m_usage.clear();
            emit usageChanged();
        }
        return;
    }
    Tokens tokens;
    double cost = 0;
    double time = 0;
    int tools = 0;
    int prompts = 0;
    std::optional<TurnStats> last;
    const int live = busy() ? liveTurn(entries, turns) : -1;
    for (int t = 0; t < turns.size(); ++t) {
        const Turn &turn = turns[t];
        // not the messages OpenCode adds when it compacts the chat
        if (turn.user >= 0 && !promptText(entries[turn.user]).isEmpty())
            ++prompts;
        const TurnStats stats = turnStats(entries, turn);
        tokens += stats.tokens;
        cost += stats.cost;
        time += t == live ? qMax(0.0, double(QDateTime::currentMSecsSinceEpoch()) - stats.startMs) : stats.elapsedMs;
        tools += stats.toolCalls;
        // a stopped or running turn has no token count yet: keep the last one that has
        if (stats.contextTokens > 0)
            last = stats;
    }
    const double context = last ? last->contextTokens : 0;
    const double limit = last ? obj(m_client->model({last->providerID, last->modelID}), "limit").value(QStringLiteral("context")).toDouble() : 0;
    const QVariantMap usage{
        {QStringLiteral("prompts"), prompts},
        {QStringLiteral("time"), formatDuration(time)},
        {QStringLiteral("input"), formatTokens(tokens.input)},
        {QStringLiteral("output"), formatTokens(tokens.output)},
        {QStringLiteral("reasoning"), tokens.reasoning > 0 ? formatTokens(tokens.reasoning) : QString()},
        {QStringLiteral("cached"), tokens.cacheRead > 0 ? formatTokens(tokens.cacheRead) : QString()},
        {QStringLiteral("context"), formatTokens(context)},
        {QStringLiteral("contextTokens"), context},
        {QStringLiteral("limit"), limit > 0 ? formatTokens(limit) : QString()},
        {QStringLiteral("limitTokens"), limit},
        {QStringLiteral("fill"), limit > 0 ? qMin(1.0, context / limit) : 0.0},
        {QStringLiteral("tools"), tools},
        {QStringLiteral("cost"), cost > 0 ? formatCost(cost) : QString()},
    };
    if (usage != m_usage) {
        m_usage = usage;
        emit usageChanged();
    }
}

// ---------- bob ----------

void Chat::onBobStatus()
{
    emit lostChanged();
    evaluateJoin();
}

void Chat::joinBob()
{
    dismissRestart();
    setPhase(QStringLiteral("starting"));
    m_awaitingJoin = true;
    m_bob->join();
    evaluateJoin();
}

void Chat::evaluateJoin()
{
    if (!m_awaitingJoin)
        return;
    const BobStatus status = m_bob->bobStatus();
    if (status.state == BobStatus::Joining)
        return;
    m_awaitingJoin = false;
    if (status.state != BobStatus::Joined) {
        setPhase(QStringLiteral("setup"), status.state == BobStatus::Idle ? status.error : QString());
        return;
    }
    const auto connection = Connection::fromJson(status.connection);
    if (!connection) {
        setPhase(QStringLiteral("setup"), QStringLiteral("bob's broker sent a connection without URL or password"));
        return;
    }
    connectTo(connection->toVariantMap());
    m_offerRestart = status.runsOtherConfig();
}

void Chat::leaveBob()
{
    m_awaitingJoin = false;
    m_bob->leave();
    disconnect();
}

void Chat::restartBob()
{
    disconnect();
    setPhase(QStringLiteral("starting"));
    m_bob->restart();
    m_awaitingJoin = true;
    evaluateJoin();
}

void Chat::dismissRestart()
{
    if (!m_restartOffer)
        return;
    m_restartOffer = false;
    emit restartOfferChanged();
}

// ---------- the connection ----------

void Chat::resetViews()
{
    m_usageTimer.stop();
    resetThread();
    m_offerRestart = false;
    dismissRestart();
    m_currentId.clear();
    m_newChat.reset();
    m_outboxes.clear();
    m_answering.clear();
    // nobody says any more whether these arrived
    while (!m_sending.isEmpty())
        returnToDraft(m_sending.takeLast());
}

void Chat::resetThread()
{
    // its rows show the sub-agents' steps
    m_thread->reset();
    qDeleteAll(m_children);
    m_children.clear();
}

void Chat::disconnect()
{
    m_client->close();
    resetViews();
    setPhase(QStringLiteral("setup"));
    touch(SessionList | Thread | Current | Usage | Requests | Todos | Changes);
}

void Chat::connectTo(const QVariantMap &connection)
{
    dismissNotice();
    resetViews();
    m_client->open(QJsonObject::fromVariantMap(connection));
    setPhase(QStringLiteral("connecting"));
    touch(SessionList | Thread | Current | Usage | Requests | Todos | Changes);
}

void Chat::onOpened()
{
    const QList<QJsonObject> sessions = sortedSessions(m_client->data().sessions);
    if (m_reopen && (m_reopen->isEmpty() || m_client->data().sessions.contains(*m_reopen)))
        setCurrent(*m_reopen);
    else
        setCurrent(sessions.isEmpty() ? QString() : str(sessions.first(), "id"));
    setPhase(QStringLiteral("ready"));
    emit modelsChanged();
    emit mcpChanged();
    m_client->needMessages(m_currentId);
    m_client->loadExtras(m_currentId);
    if (m_offerRestart) {
        m_offerRestart = false;
        m_restartOffer = true;
        emit restartOfferChanged();
    }
}

// Which views show what changed: the open chat's, a sub-agent's steps, or the chat list.
void Chat::onChanged(const QString &sessionID, int areas)
{
    const bool all = sessionID.isEmpty();
    const bool open = all || sessionID == m_currentId;
    const bool child = all || m_children.contains(sessionID);
    int dirty = 0;
    if (areas & EventEffect::Sessions)
        // an undo, also one in another window, marks the changes it took back
        dirty |= SessionList | (open ? Thread | Current | Changes : 0);
    if (areas & EventEffect::Status)
        dirty |= SessionList | (open ? Thread | Current | Usage : 0) | (child ? Children | Current : 0);
    if (areas & EventEffect::Messages)
        // a request shows its tool call, whose input can arrive after it
        dirty |= (open ? Thread | Current | Usage : 0) | (child ? Children : 0) | (m_permissions->count() > 0 ? Requests : 0);
    if (areas & EventEffect::Requests)
        dirty |= SessionList | Children | Thread | Requests;
    if (areas & EventEffect::Errors)
        dirty |= open ? Thread : 0;
    if (areas & EventEffect::Todos)
        dirty |= open ? Todos : 0;
    if (areas & EventEffect::Changes)
        dirty |= open ? Changes : 0;
    touch(dirty);
}

void Chat::onSessionDeleted(const QString &sessionID)
{
    if (sessionID != m_currentId)
        return;
    const QList<QJsonObject> sessions = sortedSessions(m_client->data().sessions);
    selectSession(sessions.isEmpty() ? QString() : str(sessions.first(), "id"));
}

void Chat::setCurrent(const QString &id)
{
    if (id != m_currentId) {
        resetThread();
        m_recall = {};
    }
    m_currentId = id;
    m_newChat.reset();
    m_reopen = id;
    m_client->setFocus(id);
    touch(SessionList | Thread | Current | Usage | Requests | Todos | Changes);
}

// ---------- actions ----------

void Chat::selectSession(const QString &id)
{
    setCurrent(id);
    dismissNotice();
    m_client->needMessages(id);
    m_client->loadExtras(id);
}

void Chat::setDraft(const QString &text)
{
    if (text == m_draft)
        return;
    m_draft = text;
    // the next Up starts from this text
    m_recall = {};
    // an undone prompt the user changed is the user's own
    if (!m_draft.endsWith(m_undone))
        m_undone.clear();
    emit draftChanged();
}

void Chat::sendDraft()
{
    const QString prompt = m_draft.trimmed();
    if (!submit(prompt, true))
        return;
    m_sending << prompt;
    m_sent << prompt;
    setDraft({});
}

void Chat::returnToDraft(const QString &prompt)
{
    setDraft(m_draft.trimmed().isEmpty() ? prompt : prompt + QLatin1Char('\n') + m_draft);
}

void Chat::send(const QString &text)
{
    submit(text.trimmed(), false);
}

bool Chat::submit(const QString &text, bool fromDraft)
{
    if (text.isEmpty() || !m_client->isOpen())
        return false;
    dismissNotice();
    const ModelRef model = activeModelRef();
    const QString variant = m_prefs->thinking() ? QString() : ChatLogic::noThinkingVariant(m_client->model(model));
    const Prompt prompt{text, model, pickedAgent(), variant, fromDraft};
    std::shared_ptr<Outbox> outbox = m_currentId.isEmpty() ? m_newChat : m_outboxes.value(m_currentId);
    if (outbox) {
        // the second click of a double click is no prompt of its own
        if (fromDraft || text != outbox->prompts.last().text)
            outbox->prompts << prompt;
        return true;
    }
    outbox = std::make_shared<Outbox>(Outbox{m_currentId, {prompt}});
    if (m_currentId.isEmpty()) {
        m_newChat = outbox;
        makeChat(outbox);
    } else {
        m_outboxes.insert(m_currentId, outbox);
        sendNext(outbox);
    }
    return true;
}

void Chat::makeChat(const std::shared_ptr<Outbox> &outbox)
{
    m_client->createSession([this, outbox](const QString &id, const std::optional<ApiError> &error) {
        // the user may have opened another chat meanwhile
        const bool open = outbox == m_newChat;
        if (error) {
            if (open)
                m_newChat.reset();
            giveBack(outbox->prompts, *error);
            return;
        }
        outbox->sessionID = id;
        m_outboxes.insert(id, outbox);
        if (open)
            setCurrent(id);
        sendNext(outbox);
    });
}

void Chat::sendNext(const std::shared_ptr<Outbox> &outbox)
{
    const Prompt &prompt = outbox->prompts.first();
    m_client->prompt(outbox->sessionID, prompt.text, prompt.model, prompt.agent, prompt.variant,
                     [this, outbox](const std::optional<ApiError> &error) {
        if (error) {
            // those behind it would arrive without it
            m_outboxes.remove(outbox->sessionID);
            giveBack(outbox->prompts, *error);
            return;
        }
        const Prompt arrived = outbox->prompts.takeFirst();
        if (arrived.draft)
            m_sending.removeOne(arrived.text);
        if (outbox->prompts.isEmpty())
            m_outboxes.remove(outbox->sessionID);
        else
            sendNext(outbox);
    });
}

void Chat::giveBack(const QList<Prompt> &prompts, const ApiError &error)
{
    fail(error);
    for (auto prompt = prompts.crbegin(); prompt != prompts.crend(); ++prompt) {
        if (!prompt->draft)
            continue;
        m_sending.removeOne(prompt->text);
        returnToDraft(prompt->text);
    }
}

void Chat::abort()
{
    if (!m_currentId.isEmpty())
        m_client->abort(m_currentId, failNotice());
}

void Chat::renameSession(const QString &id, const QString &title)
{
    m_client->renameSession(id, title, failNotice());
}

void Chat::deleteSession(const QString &id)
{
    m_client->deleteSession(id, failNotice());
}

void Chat::answer(const QString &id, const std::function<bool(ChatClient::Done)> &send)
{
    if (m_answering.contains(id))
        return;
    m_answering.insert(id);
    const bool sent = send([this, id](const std::optional<ApiError> &error) {
        m_answering.remove(id);
        touch(Requests);
        if (error)
            fail(*error);
    });
    if (!sent)
        m_answering.remove(id);
    touch(Requests);
}

void Chat::replyPermission(const QString &id, const QString &reply)
{
    answer(id, [&](ChatClient::Done done) { return m_client->replyPermission(id, reply, done); });
}

void Chat::replyQuestion(const QString &id, const QVariantList &answers)
{
    answer(id, [&](ChatClient::Done done) { return m_client->replyQuestion(id, QJsonArray::fromVariantList(answers), done); });
}

void Chat::rejectQuestion(const QString &id)
{
    answer(id, [&](ChatClient::Done done) { return m_client->rejectQuestion(id, done); });
}

void Chat::compact()
{
    const ModelRef model = activeModelRef();
    if (!m_currentId.isEmpty() && model.isValid())
        m_client->compact(m_currentId, model, failNotice());
}

void Chat::revert(const QString &messageID)
{
    const QString sessionID = m_currentId;
    if (sessionID.isEmpty())
        return;
    m_client->revert(sessionID, messageID, [this, sessionID, messageID](const std::optional<ApiError> &error) {
        if (error) {
            fail(*error);
            return;
        }
        if (sessionID != m_currentId)
            return;
        for (const MessageEntry &entry : m_client->data().messages.value(sessionID)) {
            if (entry.id() != messageID)
                continue;
            // like OpenCode's /undo: the undone prompt goes back into the composer, in place of one
            // undone before
            takeOutUndone();
            insertPrompt(promptText(entry));
            m_undone = promptText(entry);
            m_undoneIn = sessionID;
            break;
        }
    });
}

void Chat::unrevert()
{
    const QString sessionID = m_currentId;
    if (sessionID.isEmpty())
        return;
    m_client->unrevert(sessionID, [this, sessionID](const std::optional<ApiError> &error) {
        if (error) {
            fail(*error);
            return;
        }
        if (sessionID == m_undoneIn)
            takeOutUndone();
        if (sessionID == m_currentId)
            emit composeRequested();
    });
}

void Chat::takeOutUndone()
{
    if (!m_undone.isEmpty())
        setDraft(m_draft.chopped(m_undone.size()).trimmed());
}

void Chat::fork(const QString &messageID)
{
    const QString sessionID = m_currentId;
    if (sessionID.isEmpty())
        return;
    m_client->fork(sessionID, messageID, [this, sessionID](const QString &id, const std::optional<ApiError> &error) {
        if (error)
            fail(*error);
        else if (sessionID == m_currentId)
            selectSession(id);
    });
}

void Chat::reconnectMcp(const QString &name)
{
    m_client->reconnectMcp(name, failNotice());
}

void Chat::insertPrompt(const QString &text)
{
    const QString draft = m_draft.trimmed();
    setDraft(draft.isEmpty() ? text : draft + QLatin1Char('\n') + text);
    emit composeRequested();
}

void Chat::setNotice(const QString &text)
{
    m_notice = {{QStringLiteral("text"), text}, {QStringLiteral("tone"), QStringLiteral("info")}};
    emit noticeChanged();
}

void Chat::dismissNotice()
{
    if (m_notice.isEmpty())
        return;
    m_notice.clear();
    emit noticeChanged();
}

void Chat::setModel(const QString &key)
{
    m_prefs->setModel(key);
}

void Chat::setAgent(const QString &name)
{
    m_prefs->setAgent(name);
}

void Chat::setExpanded(const QString &key, bool expanded)
{
    m_expanded.insert(key, expanded);
    touch(Thread | Children);
    emit rowToggled();
}

void Chat::loadAgain(const QString &sessionID)
{
    m_client->needMessages(sessionID);
}

ThreadModel *Chat::stepsModel(const QString &sessionID)
{
    if (sessionID.isEmpty())
        return nullptr;
    m_client->needMessages(sessionID);
    ThreadModel *model = m_children.value(sessionID);
    if (!model) {
        model = new ThreadModel(true, this);
        QJSEngine::setObjectOwnership(model, QJSEngine::CppOwnership);
        m_children.insert(sessionID, model);
        model->update(threadInput(sessionID));
        touch(Current);
    }
    return model;
}

void Chat::copyChat()
{
    if (m_currentId.isEmpty())
        return;
    QGuiApplication::clipboard()->setText(ChatLogic::chatMarkdown(m_client->data().sessions.value(m_currentId),
                                                                  m_client->data().messages.value(m_currentId), false,
                                                                  QDateTime::currentDateTime()));
    setNotice(QStringLiteral("Copied the chat as Markdown."));
}

void Chat::exportChat()
{
    if (m_currentId.isEmpty())
        return;
    const QJsonObject session = m_client->data().sessions.value(m_currentId);
    const QString markdown = ChatLogic::chatMarkdown(session, m_client->data().messages.value(m_currentId), false,
                                                     QDateTime::currentDateTime());
    Desktop desktop;
    const QVariantMap saved = desktop.saveDownload(ChatLogic::exportFileName(session), markdown);
    if (saved.contains(QStringLiteral("path")))
        setNotice(QStringLiteral("Saved the chat to %1.").arg(saved.value(QStringLiteral("path")).toString()));
    else
        setNotice(QStringLiteral("Could not save the chat: %1").arg(saved.value(QStringLiteral("error")).toString()));
}

bool Chat::recall(bool up)
{
    const QStringList history = ChatLogic::promptHistory(m_client->data().messages.value(m_currentId), m_sent);
    const auto step = ChatLogic::recallStep(history, m_recall, m_draft, up);
    if (!step)
        return false;
    setDraft(step->text);
    m_recall = step->recall;
    return true;
}
