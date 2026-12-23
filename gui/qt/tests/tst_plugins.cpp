// The plugins' side of the app: the MCP servers of the bob it holds, their versions and calls, and
// the BEC plugin's queue control.

#include "becserver.h"
#include "bob.h"
#include "chat.h"
#include "fakebroker.h"
#include "fakemcpserver.h"
#include "fakeopencode.h"
#include "plugins.h"
#include "prefs.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <memory>

class TestPlugins : public QObject
{
    Q_OBJECT

private:
    // short: a Unix socket's path has room for about 100 characters
    QTemporaryDir m_dir{QStringLiteral("/tmp/bobqt-XXXXXX")};
    std::unique_ptr<FakeOpencode> m_opencode;
    std::unique_ptr<FakeMcpServer> m_mcp;
    std::unique_ptr<FakeBroker> m_broker;
    std::unique_ptr<Bob> m_bob;
    std::unique_ptr<Prefs> m_prefs;
    std::unique_ptr<Chat> m_chat;
    std::unique_ptr<Plugins> m_plugins;

    // Starts a bob named `name` whose bob.toml names these MCP servers.
    void startBob(const QString &name, const QJsonObject &mcpServers)
    {
        QJsonObject connection = m_opencode->connection();
        connection.insert("name", name);
        connection.insert("mcpServers", mcpServers);
        const QJsonObject reply{{"connection", connection}, {"config", "CONFIG"}, {"consumers", 1}};
        m_broker.reset();
        m_broker = std::make_unique<FakeBroker>(m_dir.filePath("b.sock"), QJsonDocument(reply).toJson(QJsonDocument::Compact),
                                                m_dir.filePath("bob.toml"));
    }

    QJsonObject becServer(const QString &plugin = QStringLiteral("bec")) const
    {
        return {{"bec", QJsonObject{{"url", m_mcp->url()}, {"plugin", plugin}}}};
    }

    void join()
    {
        m_chat->joinBob();
        QTRY_COMPARE(m_chat->phase(), QStringLiteral("ready"));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("bob-test"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
        QVERIFY(QFile(m_dir.filePath("bob.toml")).open(QIODevice::WriteOnly));
    }

    void init()
    {
        QSettings().clear();
        m_opencode = std::make_unique<FakeOpencode>();
        m_mcp = std::make_unique<FakeMcpServer>();
        startBob(QStringLiteral("bob-1"), becServer());
        m_bob = std::make_unique<Bob>(m_dir.filePath("settings.json"));
        QCOMPARE(m_bob->saveSettings(m_dir.filePath("bob.toml"), printingSocket(m_dir.filePath("b.sock")), true), QString());
        m_prefs = std::make_unique<Prefs>(nullptr);
        m_chat = std::make_unique<Chat>(m_bob.get(), m_prefs.get());
        m_plugins = std::make_unique<Plugins>(m_bob.get(), m_chat.get(), m_prefs.get());
        join();
    }

    void cleanup()
    {
        m_plugins.reset();
        m_chat.reset();
        m_prefs.reset();
        m_bob.reset();
        m_broker.reset();
        m_mcp.reset();
        m_opencode.reset();
    }

    void readsTheServersOfEveryNewBob()
    {
        QCOMPARE(m_plugins->servers().size(), 1);
        QCOMPARE(m_plugins->servers().first().toMap().value("plugin").toString(), QStringLiteral("bec"));
        QTRY_COMPARE(m_plugins->versions().value("bec").toString(), QStringLiteral("1.4.0"));

        // bob starts again: another plugin, and a newer server, at the same address
        m_mcp->version = QStringLiteral("1.5.0");
        startBob(QStringLiteral("bob-2"), becServer(QStringLiteral("other")));
        QTRY_VERIFY(!m_chat->lostReason().isEmpty());
        QCOMPARE(m_plugins->servers().size(), 1);
        join();
        QCOMPARE(m_plugins->servers().first().toMap().value("plugin").toString(), QStringLiteral("other"));
        QTRY_COMPARE(m_plugins->versions().value("bec").toString(), QStringLiteral("1.5.0"));
    }

    void callsOnlyTheServersOfTheHeldBob()
    {
        McpServer *server = m_plugins->server(QStringLiteral("bec"));
        QVERIFY(server);
        QVERIFY(!m_plugins->server(QStringLiteral("docs")));
        QString summary, error;
        auto keep = [&](const QJsonValue &result, const QString &failed) {
            summary = result.toObject().value("summary").toString();
            error = failed;
        };
        server->callTool(QStringLiteral("structured"), {}, 0, keep);
        QTRY_COMPARE(summary, QStringLiteral("s"));
        m_bob->leave();
        server->callTool(QStringLiteral("structured"), {}, 0, keep);
        QVERIFY2(error.contains("join bob first"), qPrintable(error));
    }

    void callsNoServerOfAnotherBob()
    {
        QTRY_COMPARE(m_plugins->versions().value("bec").toString(), QStringLiteral("1.4.0"));
        // the app holds bob-1 while the chat goes to a bob connected by hand, with a "bec" of its own
        FakeMcpServer other;
        QJsonObject connection = m_opencode->connection();
        connection.insert("mcpServers", QJsonObject{{"bec", QJsonObject{{"url", other.url()}, {"plugin", "bec"}}}});
        m_mcp->methods.clear();
        m_chat->connectTo(connection.toVariantMap());
        QTRY_COMPARE(m_chat->phase(), QStringLiteral("ready"));
        McpServer *server = m_plugins->server(QStringLiteral("bec"));
        QCOMPARE(server->url(), other.url());
        QString error;
        server->callTool(QStringLiteral("structured"), {}, 0, [&](const QJsonValue &, const QString &failed) { error = failed; });
        QVERIFY2(error.contains("another bec"), qPrintable(error));
        QCOMPARE(m_mcp->methods + other.methods, QStringList());
        QVERIFY(m_plugins->versions().isEmpty());
    }

    void tellsOnlyOfItsOwnSettings()
    {
        QSignalSpy changed(m_plugins.get(), &Plugins::prefsChanged);
        m_prefs->setThinking(!m_prefs->thinking());
        QCOMPARE(changed.count(), 0);
        m_plugins->setEnabled(QStringLiteral("bec"), false);
        QCOMPARE(changed.count(), 1);
        m_plugins->setSettings(QStringLiteral("bec"), {{QStringLiteral("window"), 15}});
        QCOMPARE(changed.count(), 2);
        m_plugins->setEnabled(QStringLiteral("bec"), true);
    }

    void stopsOnlyTheScanItIsMeantFor()
    {
        QTRY_COMPARE(m_plugins->versions().value("bec").toString(), QStringLiteral("1.4.0"));
        const auto running = [](const QString &id) {
            const QJsonObject primary{{"items", QJsonArray{QJsonObject{{"queue_id", id}}}}};
            return QJsonObject{{"summary", "s"}, {"data", QJsonObject{{"running", QJsonObject{{"queue", "primary"}}},
                                                                      {"queues", QJsonObject{{"primary", primary}}}}}};
        };
        m_mcp->outputs = {{"bec_queue", running("first")}, {"bec_queue_control", {{"requested", true}}}};
        QJSEngine engine;
        BecServer bec;
        QJSEngine::setObjectOwnership(&bec, QJSEngine::CppOwnership);
        engine.globalObject().setProperty("bec", engine.newQObject(&bec));
        bec.setServer(m_plugins->server(QStringLiteral("bec")));
        const auto send = [&](const QString &action, const QString &scan) {
            m_mcp->called.clear();
            engine.evaluate(QStringLiteral("said = ''; bec.controlQueue('%1', %2, notice => said = notice)").arg(action, scan));
        };
        const auto said = [&] { return engine.globalObject().property("said").toString(); };

        send("abort", "{id: 'first', name: 'line_scan #12'}");
        QTRY_COMPARE(said(), QStringLiteral("Sent “abort” to the queue."));
        QCOMPARE(m_mcp->called, QStringList({"bec_queue", "bec_queue_control"}));

        // the next scan runs by the time the user has read what stops
        m_mcp->outputs["bec_queue"] = running("second");
        send("abort", "{id: 'first', name: 'line_scan #12'}");
        QTRY_COMPARE(said(), QStringLiteral("“abort” was not sent: line_scan #12 no longer runs."));
        QCOMPARE(m_mcp->called, QStringList("bec_queue"));

        m_mcp->outputs["bec_queue"] = {{"summary", "BEC is unreachable."},
                                       {"data", QJsonObject{{"findings", QJsonArray{QJsonObject{{"code", "bec_unreachable"}}}}}}};
        send("halt", "{id: 'first', name: 'line_scan #12'}");
        QTRY_COMPARE(said(), QStringLiteral("“halt” was not sent: BEC is unreachable."));
        QCOMPARE(m_mcp->called, QStringList("bec_queue"));

        // resuming stops nothing
        send("resume", "{}");
        QTRY_COMPARE(said(), QStringLiteral("Sent “resume” to the queue."));
        QCOMPARE(m_mcp->called, QStringList("bec_queue_control"));

        m_mcp->outputs.remove("bec_queue_control");
        send("resume", "{}");
        QTRY_COMPARE(said(), QStringLiteral("“resume” may not have reached the queue: no such device"));
    }

    void answersCallsUnderWayWhenTheTokenChanges()
    {
        McpServer *server = m_plugins->server(QStringLiteral("bec"));
        QTRY_COMPARE(m_plugins->versions().value("bec").toString(), QStringLiteral("1.4.0"));
        // it never answers by itself
        QString error;
        server->callTool(QStringLiteral("trickle"), {}, 0, [&](const QJsonValue &, const QString &failed) { error = failed; });
        QTRY_VERIFY(m_mcp->methods.contains("tools/call"));
        m_mcp->version = QStringLiteral("1.5.0");
        server->setToken(QStringLiteral("secret"));
        QVERIFY2(error.contains("token"), qPrintable(error));

        // the version is asked again and the next call goes out, both with the new token
        QString summary;
        server->callTool(QStringLiteral("structured"), {}, 0, [&](const QJsonValue &result, const QString &) {
            summary = result.toObject().value("summary").toString();
        });
        QTRY_COMPARE(summary, QStringLiteral("s"));
        QCOMPARE(m_mcp->lastToken, QStringLiteral("Bearer secret"));
        QTRY_COMPARE(m_plugins->versions().value("bec").toString(), QStringLiteral("1.5.0"));
    }

    void answersCallsUnderWayWhenTheServerMoves()
    {
        QPointer<McpServer> old = m_plugins->server(QStringLiteral("bec"));
        QString error, again;
        old->callTool(QStringLiteral("trickle"), {}, 0, [&](const QJsonValue &, const QString &failed) {
            error = failed;
            // what a view does that reloads after every call
            old->callTool(QStringLiteral("structured"), {}, 0, [&](const QJsonValue &, const QString &failed) { again = failed; });
        });
        QTRY_VERIFY(m_mcp->methods.contains("tools/call"));

        auto moved = std::make_unique<FakeMcpServer>();
        std::swap(moved, m_mcp);
        startBob(QStringLiteral("bob-2"), becServer());
        QTRY_VERIFY(!m_chat->lostReason().isEmpty());
        QVERIFY(error.isEmpty());
        join();
        QVERIFY2(error.contains("another bec"), qPrintable(error));
        QVERIFY2(again.contains("another bec"), qPrintable(again));
        QTRY_VERIFY(!old);

        QString summary;
        m_plugins->server(QStringLiteral("bec"))
            ->callTool(QStringLiteral("structured"), {}, 0, [&](const QJsonValue &result, const QString &) {
                summary = result.toObject().value("summary").toString();
            });
        QTRY_COMPARE(summary, QStringLiteral("s"));
        QVERIFY(m_mcp->methods.contains("tools/call"));
    }
};

QTEST_GUILESS_MAIN(TestPlugins)
#include "tst_plugins.moc"
