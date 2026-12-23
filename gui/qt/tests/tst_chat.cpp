// What the window shows of the chats, against a fake OpenCode server.

#include "bob.h"
#include "chat.h"
#include "fakebroker.h"
#include "fakeopencode.h"
#include "prefs.h"

#include <QPointer>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>

namespace {

const QString promptRequest = QStringLiteral("POST /session/ses_1/prompt_async");

QJsonObject session(const QString &id, int updated, const QString &revert = {})
{
    QJsonObject object{{"id", id}, {"title", id}, {"time", QJsonObject{{"updated", updated}}}};
    if (!revert.isEmpty())
        object.insert("revert", QJsonObject{{"messageID", revert}});
    return object;
}

QJsonObject question(const QString &id, const QString &sessionID = QStringLiteral("ses_1"))
{
    return {{"id", id}, {"sessionID", sessionID}, {"questions", QJsonArray{QJsonObject{{"question", "Which motor?"}}}}};
}

QJsonObject prompt(const QString &id, const QString &text)
{
    return {{"info", QJsonObject{{"id", id}, {"sessionID", "ses_1"}, {"role", "user"}}},
            {"parts", QJsonArray{QJsonObject{{"type", "text"}, {"text", text}}}}};
}

}  // namespace

class TestChat : public QObject
{
    Q_OBJECT

private:
    // short: a Unix socket's path has room for about 100 characters
    QTemporaryDir m_dir{QStringLiteral("/tmp/bobqt-XXXXXX")};
    std::unique_ptr<FakeOpencode> m_server;
    std::unique_ptr<Bob> m_bob;
    std::unique_ptr<Prefs> m_prefs;
    std::unique_ptr<Chat> m_chat;

    void connectChat()
    {
        m_chat->connectTo(m_server->connection().toVariantMap());
        QTRY_COMPARE(m_chat->phase(), QStringLiteral("ready"));
        QTRY_VERIFY(m_chat->currentId().isEmpty() || !m_chat->data().messages.value(m_chat->currentId()).isEmpty());
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("bob-test"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
    }

    void init()
    {
        QSettings().clear();
        m_server = std::make_unique<FakeOpencode>();
        m_bob = std::make_unique<Bob>(m_dir.filePath(QStringLiteral("settings.json")));
        m_prefs = std::make_unique<Prefs>(nullptr);
        m_chat = std::make_unique<Chat>(m_bob.get(), m_prefs.get());
        connectChat();
    }

    void cleanup()
    {
        m_chat.reset();
        m_prefs.reset();
        m_bob.reset();
        m_server.reset();
    }

    void sendsTheDraftAndEmptiesIt()
    {
        QCOMPARE(m_chat->currentId(), QStringLiteral("ses_1"));
        m_chat->setDraft(QStringLiteral("  \n"));
        m_chat->sendDraft();
        QCOMPARE(m_chat->draft(), QStringLiteral("  \n"));

        m_chat->setDraft(QStringLiteral(" read samx\n"));
        m_chat->sendDraft();
        QCOMPARE(m_chat->draft(), QString());
        QTRY_COMPARE(m_server->requests.count(promptRequest), 1);
        QCOMPARE(m_server->lastBody.value("parts").toArray().first().toObject().value("text").toString(), QStringLiteral("read samx"));
        QCOMPARE(m_chat->notice(), QVariantMap());
    }

    void givesAPromptBackThatDidNotArrive()
    {
        m_server->failures.insert(promptRequest, 500);
        m_chat->setDraft(QStringLiteral("read samx"));
        m_chat->sendDraft();
        QCOMPARE(m_chat->draft(), QString());
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("read samx"));
        QCOMPARE(m_chat->notice().value("tone").toString(), QStringLiteral("error"));

        // what the user typed while it was under way stays
        m_chat->sendDraft();
        m_chat->setDraft(QStringLiteral("and samy"));
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("read samx\nand samy"));

        // a suggestion is still on screen
        m_chat->setDraft(QString());
        const auto sent = m_server->requests.count(promptRequest);
        m_chat->send(QStringLiteral("What can you do?"));
        QTRY_COMPARE(m_server->requests.count(promptRequest), sent + 1);
        QTRY_COMPARE(m_chat->notice().value("tone").toString(), QStringLiteral("error"));
        QCOMPARE(m_chat->draft(), QString());
    }

    void givesAPromptBackWhoseConnectionClosed()
    {
        m_server->delays.insert(promptRequest, 60000);
        m_chat->setDraft(QStringLiteral("read samx"));
        m_chat->sendDraft();
        m_chat->setDraft(QStringLiteral("read samy"));
        m_chat->sendDraft();
        m_chat->setDraft(QStringLiteral("and samz"));
        m_chat->disconnect();
        QCOMPARE(m_chat->draft(), QStringLiteral("read samx\nread samy\nand samz"));

        // one that arrived stays sent
        m_server->delays.clear();
        connectChat();
        m_chat->sendDraft();
        QTRY_COMPARE(m_server->requests.count(promptRequest), 1);
        QTest::qWait(500);
        connectChat();
        QCOMPARE(m_chat->draft(), QString());
    }

    void makesOneChatForItsFirstPrompt()
    {
        m_chat->selectSession(QString());
        m_server->failures.insert(QStringLiteral("POST /session"), 500);
        m_chat->setDraft(QStringLiteral("read samx"));
        m_chat->sendDraft();
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("read samx"));
        QCOMPARE(m_chat->currentId(), QString());

        m_server->failures.clear();
        m_server->requests.clear();
        m_server->prompts.clear();
        // a double click, and Enter before the chat is there
        m_chat->send(QStringLiteral("What can you do?"));
        m_chat->send(QStringLiteral("What can you do?"));
        m_chat->sendDraft();
        QCOMPARE(m_chat->draft(), QString());
        QTRY_COMPARE(m_server->prompts, (QStringList{"ses_new What can you do?", "ses_new read samx"}));
        QCOMPARE(m_server->requests.count(QStringLiteral("POST /session")), 1);
        QCOMPARE(m_chat->currentId(), QStringLiteral("ses_new"));
    }

    void sendsPromptsInTheirOrder()
    {
        m_server->held.insert(promptRequest);
        for (const char *text : {"read samx", "read samy", "read samz"}) {
            m_chat->setDraft(QString::fromLatin1(text));
            m_chat->sendDraft();
            QCOMPARE(m_chat->draft(), QString());
        }
        QTRY_COMPARE(m_server->prompts, QStringList{"ses_1 read samx"});
        QTest::qWait(100);
        QCOMPARE(m_server->prompts.size(), 1);
        m_server->release(promptRequest);
        QTRY_COMPARE(m_server->prompts, (QStringList{"ses_1 read samx", "ses_1 read samy", "ses_1 read samz"}));
        QTest::qWait(100);

        // what waits behind one that does not arrive comes back with it
        m_server->prompts.clear();
        m_server->failures.insert(promptRequest, 500);
        for (const char *text : {"read samx", "read samy"}) {
            m_chat->setDraft(QString::fromLatin1(text));
            m_chat->sendDraft();
        }
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("read samx\nread samy"));
        QCOMPARE(m_server->prompts.size(), 1);
        m_server->failures.clear();
        m_chat->sendDraft();
        QTRY_COMPARE(m_server->prompts.last(), QStringLiteral("ses_1 read samx\nread samy"));
    }

    void staysInTheChatTheUserOpenedMeanwhile()
    {
        const QString create = QStringLiteral("POST /session");
        m_server->held.insert(create);
        m_chat->selectSession(QString());
        m_chat->send(QStringLiteral("What can you do?"));
        m_chat->selectSession(QStringLiteral("ses_1"));
        m_chat->send(QStringLiteral("read samx"));
        QTRY_COMPARE(m_server->prompts, QStringList{"ses_1 read samx"});
        m_server->release(create);
        QTRY_COMPARE(m_server->prompts, (QStringList{"ses_1 read samx", "ses_new What can you do?"}));
        QCOMPARE(m_chat->currentId(), QStringLiteral("ses_1"));

        // also in another new one
        m_server->prompts.clear();
        m_server->held.insert(create);
        m_chat->selectSession(QString());
        m_chat->send(QStringLiteral("read samx"));
        QTRY_COMPARE(m_server->requests.count(create), 2);
        m_server->answers.insert(create, session("ses_other", 3));
        m_chat->selectSession(QString());
        m_chat->send(QStringLiteral("read samy"));
        QTRY_COMPARE(m_server->requests.count(create), 3);
        m_server->release(create);
        QTRY_COMPARE(m_server->prompts.size(), 2);
        m_server->prompts.sort();
        QCOMPARE(m_server->prompts, (QStringList{"ses_new read samx", "ses_other read samy"}));
        QCOMPARE(m_chat->currentId(), QStringLiteral("ses_other"));
    }

    void putsAnUndonePromptIntoTheDraft()
    {
        m_server->answers.insert(QStringLiteral("GET /session/ses_1/message"),
                                 QJsonArray{prompt("msg_1", "read samx"), prompt("msg_2", "read samy")});
        connectChat();
        QTRY_COMPARE(m_chat->data().messages.value("ses_1").size(), 2);
        QSignalSpy focus(m_chat.get(), &Chat::composeRequested);
        const QString revert = QStringLiteral("POST /session/ses_1/revert");
        const QString unrevert = QStringLiteral("POST /session/ses_1/unrevert");
        m_server->answers.insert(revert, session("ses_1", 2, "msg_2"));
        m_server->answers.insert(unrevert, session("ses_1", 3));

        m_chat->revert(QStringLiteral("msg_2"));
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("read samy"));
        QCOMPARE(m_chat->revertID(), QStringLiteral("msg_2"));
        QCOMPARE(focus.size(), 1);
        // undoing more replaces it
        m_chat->revert(QStringLiteral("msg_1"));
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("read samx"));
        m_chat->unrevert();
        QTRY_COMPARE(m_chat->draft(), QString());
        QCOMPARE(m_chat->revertID(), QString());

        // the user's own text stays, in both directions
        m_chat->setDraft(QStringLiteral("scan samx"));
        m_chat->revert(QStringLiteral("msg_2"));
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("scan samx\nread samy"));
        m_chat->revert(QStringLiteral("msg_1"));
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("scan samx\nread samx"));
        m_chat->unrevert();
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("scan samx"));
        m_chat->revert(QStringLiteral("msg_2"));
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("scan samx\nread samy"));
        // which an undone prompt is as well, once it was changed
        m_chat->setDraft(QStringLiteral("scan samx\nread samy twice"));
        focus.clear();
        m_chat->unrevert();
        QTRY_COMPARE(focus.size(), 1);
        QCOMPARE(m_chat->draft(), QStringLiteral("scan samx\nread samy twice"));

        // another chat's undo leaves the draft alone
        m_chat->setDraft(QString());
        m_chat->revert(QStringLiteral("msg_2"));
        m_chat->selectSession(QString());
        QTRY_COMPARE(m_server->requests.count(revert), 6);
        QTRY_COMPARE(m_chat->data().sessions.value("ses_1").value("time").toObject().value("updated").toInt(), 2);
        QCOMPARE(m_chat->draft(), QString());
    }

    void keepsAnUndonePromptWhenAnotherChatsRedoEnds()
    {
        m_server->answers.insert(QStringLiteral("GET /session"), QJsonArray{session("ses_1", 2), session("ses_2", 1)});
        m_server->answers.insert(QStringLiteral("GET /session/ses_1/message"), QJsonArray{prompt("msg_1", "read samx")});
        m_server->answers.insert(QStringLiteral("GET /session/ses_2/message"), QJsonArray{prompt("msg_2", "read samy")});
        const QString unrevert = QStringLiteral("POST /session/ses_1/unrevert");
        m_server->answers.insert(QStringLiteral("POST /session/ses_1/revert"), session("ses_1", 3, "msg_1"));
        m_server->answers.insert(QStringLiteral("POST /session/ses_2/revert"), session("ses_2", 3, "msg_2"));
        m_server->answers.insert(unrevert, session("ses_1", 4));
        m_server->held.insert(unrevert);
        connectChat();
        m_chat->revert(QStringLiteral("msg_1"));
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("read samx"));
        m_chat->unrevert();
        m_chat->selectSession(QStringLiteral("ses_2"));
        QTRY_COMPARE(m_chat->data().messages.value("ses_2").size(), 1);
        m_chat->revert(QStringLiteral("msg_2"));
        QTRY_COMPARE(m_chat->draft(), QStringLiteral("read samy"));
        QTRY_COMPARE(m_server->requests.count(unrevert), 1);

        QSignalSpy focus(m_chat.get(), &Chat::composeRequested);
        m_server->release(unrevert);
        QTRY_VERIFY(!m_chat->data().sessions.value("ses_1").contains("revert"));
        QCOMPARE(m_chat->draft(), QStringLiteral("read samy"));
        QCOMPARE(focus.size(), 0);
    }

    void marksWhatAnotherWindowUndid()
    {
        const QJsonObject patch{{"info", QJsonObject{{"id", "msg_2"}, {"sessionID", "ses_1"}, {"role", "assistant"}, {"parentID", "msg_1"}}},
                                {"parts", QJsonArray{QJsonObject{{"id", "prt_1"}, {"type", "patch"}}}}};
        m_server->answers.insert(QStringLiteral("GET /session/ses_1/message"), QJsonArray{prompt("msg_1", "write it"), patch});
        m_server->answers.insert(QStringLiteral("GET /session/ses_1/diff"), QJsonArray{QJsonObject{{"file", "scan.py"}}});
        connectChat();
        QTRY_COMPARE(m_chat->changedFiles(), 1);
        QVERIFY(!m_chat->changes().first().toMap().value("undone").toBool());
        QSignalSpy changed(m_chat.get(), &Chat::changesChanged);
        QTest::qWait(100);
        changed.clear();
        m_server->push(QStringLiteral("session.updated"), {{"info", session("ses_1", 2, "msg_1")}});
        QTRY_VERIFY(!changed.isEmpty());
        QVERIFY(m_chat->changes().first().toMap().value("undone").toBool());
    }

    void countsTheUsersMessages()
    {
        // a compaction and what OpenCode says after it are messages of the user's role too
        auto own = [](const QString &id, const QJsonObject &part) {
            return QJsonObject{{"info", QJsonObject{{"id", id}, {"sessionID", "ses_1"}, {"role", "user"}}}, {"parts", QJsonArray{part}}};
        };
        m_server->answers.insert("GET /session/ses_1/message", QJsonArray{
            prompt("msg_1", "Is it healthy?"),
            own("msg_2", {{"id", "prt_2"}, {"type", "compaction"}, {"auto", true}}),
            own("msg_3", {{"id", "prt_3"}, {"type", "text"}, {"text", "Continue"}, {"synthetic", true}}),
            prompt("msg_4", "And now?")});
        m_server->answers.insert("GET /session", QJsonArray{session("ses_1", 1)});
        connectChat();
        QTRY_COMPARE(m_chat->usage()["prompts"].toInt(), 2);
    }

    void stepsThroughEarlierPrompts()
    {
        m_server->answers.insert(QStringLiteral("GET /session/ses_1/message"),
                                 QJsonArray{prompt("msg_1", "read samx"), prompt("msg_2", "read samy")});
        connectChat();
        QTRY_COMPARE(m_chat->data().messages.value("ses_1").size(), 2);
        m_chat->setDraft(QStringLiteral("scan"));
        QVERIFY(!m_chat->recall(false));
        QVERIFY(m_chat->recall(true));
        QCOMPARE(m_chat->draft(), QStringLiteral("read samy"));
        QVERIFY(m_chat->recall(true));
        QCOMPARE(m_chat->draft(), QStringLiteral("read samx"));
        QVERIFY(!m_chat->recall(true));
        QVERIFY(m_chat->recall(false));
        QVERIFY(m_chat->recall(false));
        QCOMPARE(m_chat->draft(), QStringLiteral("scan"));

        // typing ends it: the next Up starts from the newest prompt again
        QVERIFY(m_chat->recall(true));
        QVERIFY(m_chat->recall(true));
        m_chat->setDraft(QStringLiteral("read samx again"));
        QVERIFY(m_chat->recall(true));
        QCOMPARE(m_chat->draft(), QStringLiteral("read samy"));
    }

    void usesAnAgentTheServerOffers()
    {
        // picked while connected to a bob with other agents
        m_prefs->setAgent(QStringLiteral("build"));
        QCOMPARE(m_chat->activeAgent(), QStringLiteral("plan"));
        m_chat->send(QStringLiteral("read samx"));
        QTRY_COMPARE(m_server->requests.count(promptRequest), 1);
        QVERIFY(!m_server->lastBody.contains("agent"));

        m_server->answers.insert(QStringLiteral("GET /agent"),
                                 QJsonArray{QJsonObject{{"name", "plan"}, {"mode", "primary"}}, QJsonObject{{"name", "build"}, {"mode", "primary"}}});
        connectChat();
        QCOMPARE(m_chat->activeAgent(), QStringLiteral("build"));
        m_chat->send(QStringLiteral("read samx"));
        QTRY_COMPARE(m_server->requests.count(promptRequest), 2);
        QCOMPARE(m_server->lastBody.value("agent").toString(), QStringLiteral("build"));
    }

    // The card of a request holds what the user chose and typed, as long as the request has its row.
    void keepsARequestsRowUntilItIsAnswered()
    {
        RequestListModel *questions = m_chat->questions();
        QSignalSpy resets(questions, &QAbstractItemModel::modelReset);
        m_server->push(QStringLiteral("question.asked"), question("que_2"));
        QTRY_COMPARE(questions->count(), 1);
        const QPersistentModelIndex row = questions->index(0);
        m_server->push(QStringLiteral("question.asked"), question("que_0", "ses_2"));
        m_server->push(QStringLiteral("question.asked"), question("que_1"));
        QTRY_COMPARE(questions->count(), 2);
        QCOMPARE(row.row(), 1);
        QCOMPARE(row.data(RequestListModel::RequestRole).toMap().value("id").toString(), QStringLiteral("que_2"));
        m_server->push(QStringLiteral("question.replied"), {{"sessionID", "ses_1"}, {"requestID", "que_1"}});
        QTRY_COMPARE(questions->count(), 1);
        QCOMPARE(row.row(), 0);

        // everything loads again after a lost connection
        m_server->answers.insert(QStringLiteral("GET /session/status"), QJsonObject{{"ses_1", QJsonObject{{"type", "busy"}}}});
        m_server->answers.insert(QStringLiteral("GET /question"), QJsonArray{question("que_2"), question("que_3")});
        m_server->dropStreams();
        QTRY_COMPARE_WITH_TIMEOUT(questions->count(), 2, 10000);
        QCOMPARE(row.row(), 0);
        QCOMPARE(resets.size(), 0);

        // another chat has its own
        m_chat->selectSession(QString());
        QTRY_COMPARE(questions->count(), 0);
    }

    void showsWhatASubAgentAsks()
    {
        const QJsonObject call{{"id", "prt_1"}, {"sessionID", "ses_sub"}, {"messageID", "msg_2"}, {"type", "tool"}, {"tool", "bec_device_read"}, {"callID", "c1"},
                               {"state", QJsonObject{{"status", "running"}, {"input", QJsonObject{{"device", "samx"}}}}}};
        m_server->answers.insert(QStringLiteral("GET /session/ses_sub/message"),
                                 QJsonArray{QJsonObject{{"info", QJsonObject{{"id", "msg_2"}, {"sessionID", "ses_sub"}, {"role", "assistant"}}},
                                                        {"parts", QJsonArray{call}}}});
        m_server->push(QStringLiteral("session.created"), {{"info", QJsonObject{{"id", "ses_sub"}, {"parentID", "ses_1"}}}});
        m_server->push(QStringLiteral("permission.asked"),
                       {{"id", "per_1"}, {"sessionID", "ses_sub"}, {"permission", "bec_device_read"}, {"tool", QJsonObject{{"messageID", "msg_2"}, {"callID", "c1"}}}});
        RequestListModel *permissions = m_chat->permissions();
        QTRY_COMPARE(permissions->count(), 1);
        auto request = [permissions] { return permissions->index(0).data(RequestListModel::RequestRole).toMap(); };
        // the call it is for is in the sub-agent's own messages
        QTRY_COMPARE(request().value("tool").toString(), QStringLiteral("bec_device_read"));
        QVERIFY(request().value("detail").toString().contains("samx"));
        QJsonObject complete = call;
        complete["state"] = QJsonObject{{"status", "running"}, {"input", QJsonObject{{"device", "samy"}}}};
        m_server->push(QStringLiteral("message.part.updated"), {{"part", complete}});
        QTRY_VERIFY(request().value("detail").toString().contains("samy"));
        QVERIFY(request().value("subAgent").toBool());
        QCOMPARE(m_chat->sessions()->count(), 1);
        QVERIFY(m_chat->sessions()->index(0).data(SessionListModel::WaitingRole).toBool());
    }

    void followsTheSubAgentsOfTheOpenChat()
    {
        m_server->push(QStringLiteral("session.created"), {{"info", QJsonObject{{"id", "ses_sub"}, {"parentID", "ses_1"}}}});
        QPointer<ThreadModel> steps = m_chat->stepsModel(QStringLiteral("ses_sub"));
        QVERIFY(steps);
        QCOMPARE(m_chat->stepsModel(QStringLiteral("ses_sub")), steps.data());
        const auto status = [this](const QString &type) {
            m_server->push(QStringLiteral("session.status"), {{"sessionID", "ses_sub"}, {"status", QJsonObject{{"type", type}}}});
        };
        status(QStringLiteral("busy"));
        QTRY_VERIFY(m_chat->running());
        QVERIFY(!m_chat->busy());

        // it goes on behind another chat
        m_chat->selectSession(QString());
        QVERIFY(!m_chat->running());
        QVERIFY(!steps);
        m_chat->selectSession(QStringLiteral("ses_1"));
        m_chat->stepsModel(QStringLiteral("ses_sub"));
        QVERIFY(m_chat->running());
        status(QStringLiteral("idle"));
        QTRY_VERIFY(!m_chat->running());
    }

    void sendsOneAnswerToARequest()
    {
        const QString reply = QStringLiteral("POST /permission/per_1/reply");
        RequestListModel *permissions = m_chat->permissions();
        m_server->push(QStringLiteral("permission.asked"), {{"id", "per_1"}, {"sessionID", "ses_1"}, {"permission", "bash"}});
        QTRY_COMPARE(permissions->count(), 1);
        const QPersistentModelIndex row = permissions->index(0);

        // it did not arrive: the request can be answered again
        m_server->failures.insert(reply, 500);
        m_server->delays.insert(reply, 300);
        m_chat->replyPermission(QStringLiteral("per_1"), QStringLiteral("once"));
        QTRY_VERIFY(row.data(RequestListModel::AnsweringRole).toBool());
        QTRY_VERIFY(!row.data(RequestListModel::AnsweringRole).toBool());
        QCOMPARE(m_chat->notice().value("tone").toString(), QStringLiteral("error"));

        // a double click
        m_server->failures.clear();
        m_server->delays.clear();
        m_server->requests.clear();
        m_server->answers.insert(reply, QJsonObject());
        m_chat->replyPermission(QStringLiteral("per_1"), QStringLiteral("once"));
        m_chat->replyPermission(QStringLiteral("per_1"), QStringLiteral("reject"));
        QTRY_COMPARE(permissions->count(), 0);
        QCOMPARE(m_server->requests.count(reply), 1);
        QCOMPARE(m_server->lastBody.value("reply").toString(), QStringLiteral("once"));
    }

    void opensTheSameChatAfterAReconnect()
    {
        m_server->answers.insert(QStringLiteral("GET /session"), QJsonArray{session("ses_1", 1), session("ses_2", 2)});
        m_chat->disconnect();
        QCOMPARE(m_chat->phase(), QStringLiteral("setup"));
        QCOMPARE(m_chat->currentId(), QString());
        m_chat->setDraft(QStringLiteral("scan"));
        connectChat();
        QCOMPARE(m_chat->currentId(), QStringLiteral("ses_1"));
        QCOMPARE(m_chat->draft(), QStringLiteral("scan"));

        // a new chat stays a new chat
        m_chat->selectSession(QString());
        connectChat();
        QCOMPARE(m_chat->currentId(), QString());

        // the chat is gone: the newest one
        m_chat->selectSession(QStringLiteral("ses_1"));
        m_server->answers.insert(QStringLiteral("GET /session"), QJsonArray{session("ses_2", 2), session("ses_3", 1)});
        connectChat();
        QCOMPARE(m_chat->currentId(), QStringLiteral("ses_2"));
    }

    void offersARestartOnlyForTheBobItJoined()
    {
        const QString config = m_dir.filePath(QStringLiteral("bob.toml"));
        QVERIFY(QFile(config).open(QIODevice::WriteOnly));
        const QString socket = m_dir.filePath(QStringLiteral("b.sock"));
        QCOMPARE(m_bob->saveSettings(config, printingSocket(socket), false), QString());
        // a bob that runs with another bob.toml
        auto broker = [&](const QJsonObject &connection) {
            const QJsonObject reply{{"connection", connection}, {"config", "/elsewhere/bob.toml"}, {"consumers", 1}};
            return std::make_unique<FakeBroker>(socket, QJsonDocument(reply).toJson(QJsonDocument::Compact), QString());
        };
        auto running = broker(m_server->connection());
        m_chat->joinBob();
        QTRY_VERIFY(m_chat->restartOffer());
        m_chat->leaveBob();
        QVERIFY(!m_chat->restartOffer());

        // one whose server does not answer, and then another server by hand
        running.reset();
        running = broker({{"url", "http://127.0.0.1:1"}, {"password", "p"}, {"name", "gone"}});
        m_chat->joinBob();
        QTRY_COMPARE(m_chat->phase(), QStringLiteral("setup"));
        QCOMPARE(running->hellos.size(), 1);
        connectChat();
        QVERIFY(!m_chat->restartOffer());
    }
};

QTEST_GUILESS_MAIN(TestChat)
#include "tst_chat.moc"
