// The plugins' MCP client, against a fake MCP server on the loopback interface.

#include "fakemcpserver.h"
#include "mcpclient.h"

#include <QElapsedTimer>

namespace {

struct Answer
{
    bool done = false;
    QJsonValue result;
    QString error;
};

McpClient::Callback into(Answer &answer)
{
    return [&answer](const QJsonValue &result, const QString &error) {
        answer.done = true;
        answer.result = result;
        answer.error = error;
    };
}

}  // namespace

class TestMcp : public QObject
{
    Q_OBJECT

private slots:
    void callsOnlyLoopbackServers()
    {
        QVERIFY(McpClient::loopbackTarget("http://127.0.0.1:8000/mcp"));
        QVERIFY(McpClient::loopbackTarget("http://localhost:8000/mcp"));
        QVERIFY(McpClient::loopbackTarget("http://[::1]:8000/mcp"));
        QString error;
        QVERIFY(!McpClient::loopbackTarget("https://127.0.0.1/mcp", &error));
        QVERIFY(!McpClient::loopbackTarget("http://bec.psi.ch/mcp", &error));
        QVERIFY(error.startsWith("only http://"));
        QVERIFY(!McpClient::loopbackTarget("http://user:pw@127.0.0.1/mcp", &error));
    }

    void findsTheResponseInJsonOrAnEventStream()
    {
        const QByteArray json = "[{\"id\":1,\"result\":{}},{\"id\":2,\"result\":{\"a\":1}}]";
        QCOMPARE(findMcpResponse(json, "application/json", 2)->value("result").toObject().value("a").toInt(), 1);
        const QByteArray stream = "event: message\ndata: {\"id\":7,\"method\":\"ping\"}\n\ndata: {\"id\":7,\n"
                                  "data: \"result\":{}}\n\n";
        QVERIFY(findMcpResponse(stream, "text/event-stream", 7)->contains("result"));
        QVERIFY(!findMcpResponse(stream, "text/event-stream", 8));
    }

    void readsAToolsOutput()
    {
        QString error;
        const QJsonObject text{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "{\"summary\":\"s\"}"}}}}};
        QCOMPARE(mcpToolOutput("t", text, &error).toObject().value("summary").toString(), QString("s"));
        const QJsonObject plain{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "hello"}}}}};
        QCOMPARE(mcpToolOutput("t", plain, &error).toString(), QString("hello"));
        const QJsonObject lines{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", "one"}}, QJsonObject{{"type", "image"}},
                                                       QJsonObject{{"type", "text"}, {"text", "two"}}}}};
        QCOMPARE(mcpToolOutput("t", lines, &error).toString(), QString("one\ntwo"));
        const QJsonObject failed{{"isError", true}, {"content", QJsonArray()}};
        mcpToolOutput("bec_ping", failed, &error);
        QCOMPARE(error, QString("bec_ping failed"));
    }

    void initializesOnceThenListsAndCallsTools()
    {
        FakeMcpServer server;
        McpClient client(QUrl(server.url()), "secret");
        Answer tools, call;
        client.tools(into(tools));
        client.call("text", {}, 0, into(call));
        QTRY_VERIFY(tools.done && call.done);
        QCOMPARE(server.initializations, 1);
        QCOMPARE(tools.error, QString());
        QCOMPARE(tools.result.toArray().first().toObject().value("name").toString(), QString("bec_ping"));
        QCOMPARE(call.result.toObject().value("summary").toString(), QString("ok"));
        QCOMPARE(server.lastToken, QString("Bearer secret"));
        QCOMPARE(client.serverInfo().value("version").toString(), QString("1.4.0"));

        Answer structured, failed;
        client.call("structured", {}, 0, into(structured));
        client.call("broken", {}, 0, into(failed));
        QTRY_VERIFY(structured.done && failed.done);
        QCOMPARE(structured.result.toObject().value("summary").toString(), QString("s"));
        QCOMPARE(failed.error, QString("no such device"));
        QCOMPARE(server.initializations, 1);
    }

    void holdsRequestsUntilTheServerKnowsTheSessionIsUp()
    {
        FakeMcpServer server;
        server.initializedDelayMs = 100;
        McpClient client(QUrl(server.url()), {});
        Answer first, second, info;
        client.tools(into(first));
        QTRY_VERIFY(server.methods.contains("notifications/initialized"));
        client.call("text", {}, 0, into(second));
        client.initialize(into(info));
        QTRY_VERIFY(first.done && second.done && info.done);
        QCOMPARE(first.error, QString());
        QCOMPARE(second.error, QString());
        QCOMPARE(info.error, QString());
        QCOMPARE(server.initializations, 1);
    }

    void namesTheProtocolVersionTheServerChose()
    {
        FakeMcpServer server;
        server.protocolVersion = "2025-03-26";
        McpClient client(QUrl(server.url()), {});
        Answer answer;
        client.call("text", {}, 0, into(answer));
        QTRY_VERIFY(answer.done);
        QCOMPARE(server.lastProtocolVersion, QString("2025-03-26"));
    }

    void answersEveryRequestWhenClosed()
    {
        FakeMcpServer server;
        McpClient client(QUrl(server.url()), {});
        Answer underWay;
        client.call("trickle", {}, 0, into(underWay));
        QTRY_VERIFY(server.methods.contains("tools/call"));
        client.close("the token changed");
        QVERIFY(underWay.done);
        QCOMPARE(underWay.error, QString("the token changed"));

        McpClient starting(QUrl(server.url()), {});
        Answer waiting, info;
        starting.tools(into(waiting));
        starting.initialize(into(info));
        starting.close("the server moved");
        QCOMPARE(waiting.error, QString("the server moved"));
        QCOMPARE(info.error, QString("the server moved"));
    }

    void startsANewSessionWhenTheServerForgotIt()
    {
        FakeMcpServer server;
        McpClient client(QUrl(server.url()), {});
        Answer first;
        client.call("text", {}, 0, into(first));
        QTRY_VERIFY(first.done);
        server.forget = true;
        Answer second;
        client.call("text", {}, 0, into(second));
        QTRY_VERIFY(second.done);
        QCOMPARE(second.error, QString());
        QCOMPARE(server.initializations, 2);
    }

    void reportsTheServersVersion()
    {
        FakeMcpServer server;
        McpClient client(QUrl(server.url()), {});
        Answer info;
        client.initialize(into(info));
        QTRY_VERIFY(info.done);
        QCOMPARE(info.result.toObject().value("version").toString(), QString("1.4.0"));
    }

    void givesUpOnACallThatKeepsStreamingPastItsTimeout()
    {
        FakeMcpServer server;
        McpClient client(QUrl(server.url()), {});
        Answer answer;
        QElapsedTimer clock;
        clock.start();
        client.call("trickle", {}, 400, into(answer));
        QTRY_VERIFY_WITH_TIMEOUT(answer.done, 5000);
        QVERIFY2(answer.error.contains("within"), qPrintable(answer.error));
        QVERIFY(clock.elapsed() < 3000);
    }

    void givesUpOnACallWhoseSessionDoesNotStart()
    {
        FakeMcpServer server;
        server.initializedDelayMs = 60000;
        Answer hurried, patient;
        McpClient client(QUrl(server.url()), {});
        client.call("text", {}, 300, into(hurried));
        client.call("text", {}, 0, into(patient));
        QTRY_VERIFY(hurried.done);
        QVERIFY2(hurried.error.contains("within 1 s"), qPrintable(hurried.error));
        QVERIFY(!patient.done);
    }

    void saysWhenTheServerIsNotThere()
    {
        QString gone;
        {
            FakeMcpServer server;
            gone = server.url();
        }
        McpClient client(QUrl(gone), {});
        Answer answer;
        client.tools(into(answer));
        QTRY_VERIFY(answer.done);
        QVERIFY2(answer.error.contains("cannot reach"), qPrintable(answer.error));
    }
};

QTEST_GUILESS_MAIN(TestMcp)
#include "tst_mcp.moc"
