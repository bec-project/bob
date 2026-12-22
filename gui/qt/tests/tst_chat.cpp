// What the window shows of the chats, against a fake OpenCode server.

#include "bob.h"
#include "chat.h"
#include "fakeopencode.h"
#include "prefs.h"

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
    QTemporaryDir m_dir;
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
        // a double click, and Enter before the chat is there
        m_chat->send(QStringLiteral("What can you do?"));
        m_chat->send(QStringLiteral("What can you do?"));
        m_chat->sendDraft();
        QCOMPARE(m_chat->draft(), QStringLiteral("read samx"));
        QTRY_COMPARE(m_server->requests.count(QStringLiteral("POST /session/ses_new/prompt_async")), 1);
        QCOMPARE(m_server->requests.count(QStringLiteral("POST /session")), 1);
        QCOMPARE(m_chat->currentId(), QStringLiteral("ses_new"));
    }

    void staysInTheChatTheUserOpenedMeanwhile()
    {
        m_chat->selectSession(QString());
        m_server->delays.insert(QStringLiteral("POST /session"), 100);
        m_chat->send(QStringLiteral("What can you do?"));
        m_chat->selectSession(QStringLiteral("ses_1"));
        QTRY_COMPARE(m_server->requests.count(QStringLiteral("POST /session/ses_new/prompt_async")), 1);
        QCOMPARE(m_chat->currentId(), QStringLiteral("ses_1"));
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
};

QTEST_GUILESS_MAIN(TestChat)
#include "tst_chat.moc"
