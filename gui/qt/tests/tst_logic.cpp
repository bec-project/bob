#include "tst_logic.h"

#include "bobsettings.h"
#include "chatlogic.h"
#include "connection.h"
#include "eventstream.h"
#include "sessiondata.h"
#include "sessionlistmodel.h"
#include "threadmodel.h"
#include "turns.h"

#include <QAbstractItemModelTester>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

namespace {

QJsonObject json(const char *text)
{
    return QJsonDocument::fromJson(text).object();
}

QJsonObject serverEvent(const QString &type, const QJsonObject &properties)
{
    return {{"type", type}, {"properties", properties}};
}

MessageEntry user(const QString &id, double created, const QString &text = QStringLiteral("hi"))
{
    return {QJsonObject{{"id", id}, {"sessionID", "ses_1"}, {"role", "user"}, {"time", QJsonObject{{"created", created}}},
                        {"model", QJsonObject{{"providerID", "p"}, {"modelID", "m"}}}},
            {QJsonObject{{"id", "prt_" + id}, {"sessionID", "ses_1"}, {"messageID", id}, {"type", "text"}, {"text", text}}}};
}

MessageEntry compaction(const QString &id, double created)
{
    MessageEntry entry = user(id, created);
    entry.parts = {QJsonObject{{"id", "prt_" + id}, {"sessionID", "ses_1"}, {"messageID", id}, {"type", "compaction"}, {"auto", true}}};
    return entry;
}

MessageEntry assistant(const QString &id, const QString &parent, double created, double completed = 0, double input = 10)
{
    QJsonObject time{{"created", created}};
    if (completed > 0)
        time.insert("completed", completed);
    return {QJsonObject{{"id", id},
                        {"sessionID", "ses_1"},
                        {"role", "assistant"},
                        {"parentID", parent},
                        {"time", time},
                        {"modelID", "m"},
                        {"providerID", "p"},
                        {"cost", 0},
                        {"tokens", QJsonObject{{"input", input}, {"output", 2}, {"reasoning", 1},
                                                {"cache", QJsonObject{{"read", 0}, {"write", 0}}}}}},
            {}};
}

QStringList keys(const ThreadModel &model)
{
    QStringList list;
    for (const auto &row : model.rows())
        list << row.key;
    return list;
}

QStringList kinds(const ThreadModel &model)
{
    QStringList list;
    for (const auto &row : model.rows())
        list << row.kind;
    return list;
}

}  // namespace

// ---------- the connection and the event stream ----------

void TestLogic::readsTheConnectionBobPrints()
{
    const auto connection = Connection::parse(
        R"({"url":"http://127.0.0.1:52997","password":"s3cret","name":"bob-1"})", QString());
    QVERIFY(connection);
    QCOMPARE(connection->value("url").toString(), QStringLiteral("http://127.0.0.1:52997"));
    QCOMPARE(connection->value("name").toString(), QStringLiteral("bob-1"));

    const auto bare = Connection::parse(QStringLiteral("http://host:4096/"), QStringLiteral("pw"));
    QVERIFY(bare);
    QCOMPARE(*bare, (QJsonObject{{"url", "http://host:4096"}, {"password", "pw"}}));

    QVERIFY(!Connection::parse(QString(), QString()));
    QVERIFY(!Connection::parse(QStringLiteral(R"({"url":"http://x"})"), QString()));
    QVERIFY(!Connection::parse(QStringLiteral("ftp://x"), QString()));
    QVERIFY(!Connection::parse(QStringLiteral("{broken"), QString()));

    QVERIFY(Connection::fromJson(json(R"({"url":"http://127.0.0.1:1","password":"p","name":"c"})")));
    QVERIFY(!Connection::fromJson(json(R"({"url":"http://127.0.0.1:1"})")));
    QVERIFY(!Connection::fromJson(QJsonValue("text")));
}

void TestLogic::splitsTheEventStream()
{
    SseParser parser;
    QCOMPARE(parser.push(R"(data: {"a":)"), QStringList());
    QCOMPARE(parser.push("1}\n\ndata: {\"b\":2}\r\n"), QStringList{R"({"a":1})"});
    QCOMPARE(parser.push("\r\n: comment\n\n"), QStringList{R"({"b":2})"});
    QCOMPARE(parser.push("data: one\ndata: two\n\n"), QStringList{"one\ntwo"});
}

// ---------- the event reducer ----------

void TestLogic::streamsTextDeltasIntoThePart()
{
    SessionData data;
    data.messages.insert("ses_1", {user("msg_1", 1), assistant("msg_2", "msg_1", 2)});
    applyEvent(data, serverEvent("message.part.updated",
                           {{"part", json(R"({"id":"prt_a","sessionID":"ses_1","messageID":"msg_2","type":"text","text":""})")}}));
    applyEvent(data, serverEvent("message.part.delta", json(R"({"sessionID":"ses_1","messageID":"msg_2","partID":"prt_a","field":"text","delta":"Hel"})")));
    const EventEffect effect = applyEvent(
        data, serverEvent("message.part.delta", json(R"({"sessionID":"ses_1","messageID":"msg_2","partID":"prt_a","field":"text","delta":"lo"})")));
    QCOMPARE(data.messages["ses_1"][1].parts[0].value("text").toString(), QStringLiteral("Hello"));
    QCOMPARE(effect.areas, int(EventEffect::Messages));
    QCOMPARE(effect.sessionID, QStringLiteral("ses_1"));
}

void TestLogic::ignoresEventsItDoesNotUse()
{
    SessionData data;
    data.messages.insert("ses_1", {});
    QVERIFY(!applyEvent(data, serverEvent("server.heartbeat", {})).changed());
    QVERIFY(!applyEvent(data, serverEvent("message.part.delta", json(R"({"sessionID":"ses_x","messageID":"m","partID":"p","field":"text","delta":"x"})"))).changed());
    // a part before its message waits for message.updated
    QVERIFY(!applyEvent(data, serverEvent("message.part.updated", {{"part", json(R"({"id":"p","sessionID":"ses_1","messageID":"msg_9","type":"text"})")}})).changed());
}

void TestLogic::keepsMessagesInIdOrder()
{
    SessionData data;
    data.messages.insert("ses_1", {user("msg_1", 1)});
    applyEvent(data, serverEvent("message.updated", {{"info", assistant("msg_3", "msg_1", 3).info}}));
    applyEvent(data, serverEvent("message.updated", {{"info", assistant("msg_2", "msg_1", 2).info}}));
    applyEvent(data, serverEvent("message.updated", {{"info", assistant("msg_2", "msg_1", 2, 5).info}}));
    QStringList ids;
    for (const MessageEntry &entry : data.messages["ses_1"])
        ids << entry.id();
    QCOMPARE(ids, (QStringList{"msg_1", "msg_2", "msg_3"}));
    QCOMPARE(data.messages["ses_1"][1].info["time"].toObject()["completed"].toDouble(), 5.0);
}

void TestLogic::tracksRequestsUntilAnswered()
{
    SessionData data;
    applyEvent(data, serverEvent("permission.asked", json(R"({"id":"per_1","sessionID":"ses_1","permission":"bash","patterns":["ls"],"metadata":{},"always":[]})")));
    QCOMPARE(data.permissions.keys(), QStringList{"per_1"});
    applyEvent(data, serverEvent("permission.replied", json(R"({"sessionID":"ses_1","requestID":"per_1","reply":"once"})")));
    QVERIFY(data.permissions.isEmpty());
    applyEvent(data, serverEvent("question.asked", json(R"({"id":"que_1","sessionID":"ses_1","questions":[]})")));
    applyEvent(data, serverEvent("question.rejected", json(R"({"sessionID":"ses_1","requestID":"que_1"})")));
    QVERIFY(data.questions.isEmpty());
}

void TestLogic::dropsWhatAStoppedAnswerAsked()
{
    SessionData data;
    for (const QString &id : {QStringLiteral("ses_1"), QStringLiteral("ses_2")}) {
        applyEvent(data, serverEvent("session.status", {{"sessionID", id}, {"status", json(R"({"type":"busy"})")}}));
        applyEvent(data, serverEvent("permission.asked", {{"id", "per_" + id}, {"sessionID", id}}));
        applyEvent(data, serverEvent("question.asked", {{"id", "que_" + id}, {"sessionID", id}}));
    }
    // OpenCode only says that the session is idle
    const EventEffect effect = applyEvent(data, serverEvent("session.status", json(R"({"sessionID":"ses_1","status":{"type":"idle"}})")));
    QCOMPARE(effect.areas, int(EventEffect::Status | EventEffect::Requests));
    QCOMPARE(data.permissions.keys(), QStringList{"per_ses_2"});
    QCOMPARE(data.questions.keys(), QStringList{"que_ses_2"});
    QCOMPARE(applyEvent(data, serverEvent("session.idle", json(R"({"sessionID":"ses_1"})"))).areas, int(EventEffect::Status));
    applyEvent(data, serverEvent("session.status", json(R"({"sessionID":"ses_2","status":{"type":"retry","attempt":1}})")));
    QCOMPARE(data.permissions.size(), 1);
    applyEvent(data, serverEvent("session.idle", json(R"({"sessionID":"ses_2"})")));
    QVERIFY(data.permissions.isEmpty());
    QVERIFY(data.questions.isEmpty());
}

void TestLogic::dropsADeletedSession()
{
    SessionData data;
    data.sessions.insert("ses_1", json(R"({"id":"ses_1"})"));
    data.messages.insert("ses_1", {user("msg_1", 1)});
    applyEvent(data, serverEvent("todo.updated", json(R"({"sessionID":"ses_1","todos":[{"content":"x","status":"pending"}]})")));
    QCOMPARE(data.todos["ses_1"].size(), 1);
    applyEvent(data, serverEvent("permission.asked", json(R"({"id":"per_1","sessionID":"ses_1"})")));
    applyEvent(data, serverEvent("session.deleted", json(R"({"info":{"id":"ses_1"}})")));
    QVERIFY(data.sessions.isEmpty());
    QVERIFY(data.messages.isEmpty());
    QVERIFY(data.todos.isEmpty());
    QVERIFY(data.permissions.isEmpty());
}

void TestLogic::findsTheChatASubAgentWorksFor()
{
    SessionData data;
    applyEvent(data, serverEvent("session.created", json(R"({"info":{"id":"ses_1"}})")));
    // a sub-agent's session never joins the chat list
    QVERIFY(!applyEvent(data, serverEvent("session.created", json(R"({"info":{"id":"ses_2","parentID":"ses_1"}})"))).changed());
    applyEvent(data, serverEvent("session.created", json(R"({"info":{"id":"ses_3","parentID":"ses_2"}})")));
    QCOMPARE(data.sessions.keys(), QStringList{"ses_1"});
    QCOMPARE(chatOf(data, "ses_1"), QStringLiteral("ses_1"));
    QCOMPARE(chatOf(data, "ses_3"), QStringLiteral("ses_1"));
    applyEvent(data, serverEvent("session.deleted", json(R"({"info":{"id":"ses_3","parentID":"ses_2"}})")));
    QCOMPARE(chatOf(data, "ses_3"), QStringLiteral("ses_3"));
    // each the other's parent
    applyEvent(data, serverEvent("session.updated", json(R"({"info":{"id":"ses_4","parentID":"ses_5"}})")));
    applyEvent(data, serverEvent("session.updated", json(R"({"info":{"id":"ses_5","parentID":"ses_4"}})")));
    QVERIFY(!data.sessions.contains(chatOf(data, "ses_4")));
}

void TestLogic::recordsSessionErrorsInWords()
{
    SessionData data;
    applyEvent(data, serverEvent("session.error", json(R"({"sessionID":"ses_1","error":{"name":"APIError","data":{"message":"rate limited"}}})")));
    QCOMPARE(data.errors["ses_1"], QStringLiteral("rate limited"));
    QCOMPARE(errorText(json(R"({"name":"MessageAbortedError"})")), QStringLiteral("Stopped."));

    applyEvent(data, serverEvent("session.status", json(R"({"sessionID":"ses_1","status":{"type":"idle"}})")));
    QCOMPARE(data.errors["ses_1"], QStringLiteral("rate limited"));
    // it goes on, as when another window sends a prompt or the chat is compacted
    const auto effect = applyEvent(data, serverEvent("session.status", json(R"({"sessionID":"ses_1","status":{"type":"busy"}})")));
    QVERIFY(data.errors.isEmpty());
    QVERIFY(effect.areas & EventEffect::Errors);
}

// ---------- turns ----------

void TestLogic::groupsTheStepsOfEachPrompt()
{
    const QList<MessageEntry> entries = {user("msg_1", 1000), assistant("msg_2", "msg_1", 1100, 2000, 100),
                                         assistant("msg_3", "msg_1", 2000, 4000, 150), user("msg_4", 5000),
                                         assistant("msg_5", "msg_4", 5100)};
    const QList<Turn> turns = groupTurns(entries);
    QCOMPARE(turns.size(), 2);
    QCOMPARE(turns[0].steps.size(), 2);
    const TurnStats done = turnStats(entries, turns[0]);
    QCOMPARE(done.elapsedMs, 3000.0);
    QCOMPARE(done.contextTokens, 150.0);
    QCOMPARE(done.tokens.input, 250.0);
}

void TestLogic::endsATurnThatBrokeOff()
{
    // as OpenCode keeps an answer it was killed in: without an end and without an error
    QList<MessageEntry> entries = {user("msg_1", 1000), assistant("msg_2", "msg_1", 1100)};
    auto elapsed = [&entries] { return turnStats(entries, groupTurns(entries).last()).elapsedMs; };
    QCOMPARE(elapsed(), 100.0);
    entries[1].parts = {json(R"({"id":"prt_1","type":"tool","state":{"status":"completed","time":{"start":1200,"end":1500}}})"),
                        json(R"({"id":"prt_2","type":"text","text":"","time":{"start":1700}})")};
    QCOMPARE(elapsed(), 700.0);
    entries << user("msg_3", 9000);
    QCOMPARE(elapsed(), 0.0);
}

void TestLogic::findsTheTurnThatRuns()
{
    QList<MessageEntry> entries;
    auto live = [&entries] { return liveTurn(entries, groupTurns(entries)); };
    QCOMPARE(live(), -1);
    entries << user("msg_1", 1000);
    QCOMPARE(live(), 0);
    // a prompt sent while a step runs waits for it
    entries << assistant("msg_2", "msg_1", 1100) << user("msg_3", 1200);
    QCOMPARE(live(), 0);
    // the next step answers it
    entries[1] = assistant("msg_2", "msg_1", 1100, 1300);
    QCOMPARE(live(), 1);
    entries << assistant("msg_4", "msg_3", 1310);
    QCOMPARE(live(), 1);
    // a stopped step may have no time of its end
    entries[3].info.insert("error", json(R"({"name":"MessageAbortedError"})"));
    entries << user("msg_5", 1400);
    QCOMPARE(live(), 2);
}

void TestLogic::formatsNumbers()
{
    QCOMPARE(formatTokens(999), QStringLiteral("999"));
    QCOMPARE(formatTokens(1234), QStringLiteral("1.2k"));
    QCOMPARE(formatTokens(9999), QStringLiteral("10k"));
    QCOMPARE(formatTokens(262144), QStringLiteral("262k"));
    QCOMPARE(formatTokens(999999), QStringLiteral("1.0M"));
    QCOMPARE(formatTokens(1500000), QStringLiteral("1.5M"));
    QCOMPARE(formatDuration(450), QStringLiteral("450 ms"));
    QCOMPARE(formatDuration(999.6), QStringLiteral("1.0 s"));
    QCOMPARE(formatDuration(2100), QStringLiteral("2.1 s"));
    QCOMPARE(formatDuration(59960), QStringLiteral("1 min 0 s"));
    QCOMPARE(formatDuration(119600), QStringLiteral("2 min 0 s"));
    QCOMPARE(formatDuration(125000), QStringLiteral("2 min 5 s"));
    QCOMPARE(formatDuration(3720000), QStringLiteral("1 h 2 min"));
    QCOMPARE(formatCost(0.5), QStringLiteral("$0.50"));
    QCOMPARE(formatCost(0.0012), QStringLiteral("$0.0012"));
}

// ---------- the composer's history ----------

void TestLogic::takesTheChatsOwnPrompts()
{
    auto message = [](const QString &role, const QString &text, bool synthetic = false) {
        return MessageEntry{QJsonObject{{"role", role}},
                            {QJsonObject{{"type", "text"}, {"text", text}, {"synthetic", synthetic}}}};
    };
    const QList<MessageEntry> entries = {message("user", "list devices"), message("assistant", "samx, samy"),
                                         message("user", "read samx"), message("user", "read samx"),
                                         message("user", "added by OpenCode", true)};
    QCOMPARE(ChatLogic::promptHistory(entries, {"elsewhere"}), (QStringList{"list devices", "read samx"}));
    QCOMPARE(ChatLogic::promptHistory({}, {"a", "b"}), (QStringList{"a", "b"}));
    QCOMPARE(ChatLogic::promptHistory({message("assistant", "hi")}, {}), QStringList());
}

void TestLogic::stepsThroughEarlierPrompts()
{
    const QStringList history = {"first", "second", "third"};
    auto step = ChatLogic::recallStep(history, {}, "my draft", true);
    QVERIFY(step);
    QCOMPARE(step->text, QStringLiteral("third"));
    QCOMPARE(step->recall.index, 2);
    QCOMPARE(step->recall.draft, QStringLiteral("my draft"));
    step = ChatLogic::recallStep(history, step->recall, step->text, true);
    step = ChatLogic::recallStep(history, step->recall, step->text, true);
    QCOMPARE(step->text, QStringLiteral("first"));
    QVERIFY(!ChatLogic::recallStep(history, step->recall, step->text, true));

    const auto down = ChatLogic::recallStep(history, {1, "my draft"}, "second", false);
    QCOMPARE(down->text, QStringLiteral("third"));
    const auto back = ChatLogic::recallStep(history, down->recall, "third", false);
    QCOMPARE(back->text, QStringLiteral("my draft"));
    QCOMPARE(back->recall.index, -1);

    QVERIFY(!ChatLogic::recallStep({}, {}, "", true));
    QVERIFY(!ChatLogic::recallStep(history, {}, "", false));

    // the chat has fewer prompts than at the last step
    const auto shorter = ChatLogic::recallStep({"first"}, {2, "my draft"}, "third", true);
    QCOMPARE(shorter->text, QStringLiteral("first"));
    QCOMPARE(shorter->recall.index, 0);
    QCOMPARE(shorter->recall.draft, QStringLiteral("my draft"));
    QCOMPARE(ChatLogic::recallStep({"first"}, {2, "my draft"}, "third", false)->text, QStringLiteral("my draft"));
    QVERIFY(!ChatLogic::recallStep({}, {2, "my draft"}, "third", true));
    QCOMPARE(ChatLogic::recallStep({}, {2, "my draft"}, "third", false)->text, QStringLiteral("my draft"));
}

// ---------- export ----------

void TestLogic::exportsTheChatAsMarkdown()
{
    const QJsonObject session = json(R"({"id":"ses_1","title":"Beamline health/check","time":{"created":0,"updated":0}})");
    MessageEntry prompt = user("msg_1", 1000, "Is it healthy?");
    MessageEntry answer = assistant("msg_2", "msg_1", 1100, 3100, 1200);
    answer.info.insert("modelID", "Qwen");
    QJsonObject tokens = answer.info["tokens"].toObject();
    tokens.insert("output", 40);
    answer.info.insert("tokens", tokens);
    answer.parts = {json(R"({"id":"p2","type":"reasoning","text":"Let me check.","time":{"start":1}})"),
                    json(R"({"id":"p3","type":"tool","tool":"bec_mcp_bec_status","callID":"c","state":{"status":"completed","input":{},"output":"{}","title":"","metadata":{},"time":{"start":1,"end":2}}})"),
                    json(R"({"id":"p4","type":"text","text":"Yes, all services run."})")};
    const QDateTime exported(QDate(1970, 1, 2), QTime(8, 5), QTimeZone::UTC);
    const QString markdown = ChatLogic::chatMarkdown(session, {prompt, answer}, false, exported);
    QVERIFY2(markdown.contains("Exported 1970-01-02 08:05 UTC · started 1970-01-01 00:00 UTC\n"), qPrintable(markdown));
    QVERIFY(markdown.contains("# Beamline health/check"));
    QVERIFY(markdown.contains("## You\n\nIs it healthy?"));
    QVERIFY(markdown.contains("- `bec_mcp_bec_status`"));
    QVERIFY(markdown.contains("Yes, all services run."));
    QVERIFY2(markdown.contains("*Qwen · 2.1 s · 1.2k in · 40 out*"), qPrintable(markdown));
    QVERIFY(!markdown.contains("Let me check."));
    QVERIFY(ChatLogic::chatMarkdown(session, {prompt, answer}, true, exported).contains("Let me check."));

    MessageEntry summary = assistant("msg_4", "msg_3", 4100, 5100);
    summary.info.insert("summary", true);
    summary.parts = {json(R"({"id":"p5","type":"text","text":"So far: all is well."})")};
    const QString compacted = ChatLogic::chatMarkdown(session, {prompt, answer, compaction("msg_3", 4000), summary}, false, exported);
    QCOMPARE(compacted.count("## You"), 1);
    QVERIFY2(compacted.contains("out*\n\n## Summary of the earlier chat\n\nSo far: all is well.\n"), qPrintable(compacted));

    QCOMPARE(ChatLogic::exportFileName(session), QStringLiteral("Beamline-healthcheck.md"));
    QCOMPARE(ChatLogic::exportFileName({}), QStringLiteral("chat.md"));
}

void TestLogic::groupsChatsByDay()
{
    // the clocks went forward the night before: that day had 23 hours
    auto group = [](const QDate &day, const QTime &time) {
        return ChatLogic::dayGroup(double(QDateTime(day, time).toMSecsSinceEpoch()), QDate(2026, 3, 30));
    };
    QCOMPARE(group(QDate(2026, 3, 30), QTime(0, 0)), QStringLiteral("Today"));
    QCOMPARE(group(QDate(2026, 3, 30), QTime(9, 1)), QStringLiteral("Today"));
    QCOMPARE(group(QDate(2026, 3, 29), QTime(23, 59)), QStringLiteral("Yesterday"));
    QCOMPARE(group(QDate(2026, 3, 29), QTime(0, 0)), QStringLiteral("Yesterday"));
    QCOMPARE(group(QDate(2026, 3, 28), QTime(23, 30)), QStringLiteral("This week"));
    QCOMPARE(group(QDate(2026, 3, 24), QTime(0, 0)), QStringLiteral("This week"));
    QCOMPARE(group(QDate(2026, 3, 23), QTime(23, 59)), QStringLiteral("March 2026"));
}

void TestLogic::numbersADownloadThatExists()
{
    QTemporaryDir dir;
    const QString first = ChatLogic::freePath(dir.path(), "chat.md");
    QCOMPARE(first, dir.filePath("chat.md"));
    QFile file(first);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    QCOMPARE(ChatLogic::freePath(dir.path(), "chat.md"), dir.filePath("chat (2).md"));
}

void TestLogic::keepsADraggedWidthInTheWindow()
{
    QCOMPARE(ChatLogic::clampWidth(500.4, 280, 1120), 500);
    QCOMPARE(ChatLogic::clampWidth(100, 280, 1120), 280);
    QCOMPARE(ChatLogic::clampWidth(1500, 280, 1120), 1120);
    // where there is less room than that, it keeps the minimum
    QCOMPARE(ChatLogic::clampWidth(400, 280, 120), 280);
}

// ---------- what the thread shows ----------

void TestLogic::splitsCodeBlocksOutOfMarkdown()
{
    const auto blocks = ChatLogic::splitMarkdown("Intro\n\n```python\nprint(1)\n```\n\nOutro\n~~~\nopen");
    QCOMPARE(blocks.size(), 4);
    QVERIFY(!blocks[0].code);
    QCOMPARE(blocks[0].text, QStringLiteral("Intro"));
    QVERIFY(blocks[1].code);
    QCOMPARE(blocks[1].language, QStringLiteral("python"));
    QCOMPARE(blocks[1].text, QStringLiteral("print(1)"));
    QCOMPARE(blocks[2].text, QStringLiteral("Outro"));
    // an unclosed fence runs to the end, as while the answer streams
    QVERIFY(blocks[3].code);
    QCOMPARE(blocks[3].text, QStringLiteral("open"));
    QCOMPARE(ChatLogic::splitMarkdown("````\n```\nnested\n```\n````").first().text, QStringLiteral("```\nnested\n```"));
}

void TestLogic::describesPermissionRequests()
{
    const auto bash = ChatLogic::describePermission(
        json(R"({"permission":"bash","patterns":["rm *"],"metadata":{"command":"rm -rf build"}})"), {});
    QCOMPARE(bash.title, QStringLiteral("Run this command?"));
    QCOMPARE(bash.detail, QStringLiteral("rm -rf build"));
    const auto edit = ChatLogic::describePermission(
        json(R"({"permission":"edit","patterns":["a.py"],"metadata":{"filepath":"a.py","diff":"-x\n+y"}})"), {});
    QCOMPARE(edit.detail, QStringLiteral("a.py\n\n-x\n+y"));
    const auto other = ChatLogic::describePermission(
        json(R"({"permission":"bec_run_scan","patterns":["*"],"metadata":{}})"),
        json(R"({"tool":"bec_run_scan","state":{"input":{"scan":"line_scan"}}})"));
    QCOMPARE(other.title, QStringLiteral("Allow bec_run_scan?"));
    QCOMPARE(other.detail, QStringLiteral("{\n  \"scan\": \"line_scan\"\n}"));
}

void TestLogic::makesToolTextReadable()
{
    QCOMPARE(ChatLogic::pretty(QJsonValue(R"({"a":[1,2]})")), QStringLiteral("{\n  \"a\": [\n    1,\n    2\n  ]\n}"));
    QCOMPARE(ChatLogic::pretty(QJsonValue("plain")), QStringLiteral("plain"));
    QCOMPARE(ChatLogic::pretty(QJsonValue("{not json}")), QStringLiteral("{not json}"));
    QCOMPARE(ChatLogic::pretty(json(R"({"command":"ls"})")), QStringLiteral("{\n  \"command\": \"ls\"\n}"));
    // as it was sent: the keys in their order, the numbers digit by digit
    QCOMPARE(ChatLogic::pretty(QJsonValue(R"({ "summary": "2 { \"open\" }, ok:", "value": 1.0, "data": [ ], "id": 12345678901234567890, "b": {} })")),
             QStringLiteral("{\n  \"summary\": \"2 { \\\"open\\\" }, ok:\",\n  \"value\": 1.0,\n  \"data\": [],\n"
                            "  \"id\": 12345678901234567890,\n  \"b\": {}\n}"));
    QCOMPARE(ChatLogic::pretty(QJsonValue(R"(["5 \u00b5m", "a\u0022b", "C:\\u00b5", "\ud83d\ude00"])")),
             QStringLiteral("[\n  \"5 µm\",\n  \"a\\u0022b\",\n  \"C:\\\\u00b5\",\n  \"😀\"\n]"));
    QCOMPARE(ChatLogic::humanizeTool("bec_device_read"), QStringLiteral("Bec device read"));
    QCOMPARE(ChatLogic::childSessionID(json(R"({"state":{"metadata":{"sessionId":"ses_9"}}})")), QStringLiteral("ses_9"));
    QCOMPARE(ChatLogic::noThinkingVariant(json(R"({"variants":{"fast":{},"no-thinking":{}}})")), QStringLiteral("no-thinking"));
}

void TestLogic::opensACompactionSummaryOntoAllItsParts()
{
    const MessageEntry prompt = compaction("msg_1", 1000);
    MessageEntry summary = assistant("msg_2", "msg_1", 1100, 1300);
    summary.info.insert("summary", true);
    summary.parts = {json(R"({"id":"prt_r","type":"reasoning","text":"Sorting","time":{"start":1100,"end":1150}})"),
                     json(R"({"id":"prt_t","type":"tool","tool":"read","callID":"c1","state":{"status":"completed","input":{},"output":"x","time":{"start":1160,"end":1170}}})"),
                     json(R"({"id":"prt_x","type":"text","text":"So far: the broker."})")};
    QList<MessageEntry> entries = {prompt, summary};
    QHash<QString, bool> expanded;
    ThreadModel model(false);
    ThreadModel::Input input;
    input.entries = &entries;
    input.expanded = &expanded;
    model.update(input);
    QCOMPARE(kinds(model), (QStringList{"compaction", "summary", "footer"}));
    expanded.insert(QStringLiteral("s:msg_2"), true);
    model.update(input);
    QCOMPARE(kinds(model), (QStringList{"compaction", "summary", "thinking", "tool", "markdown", "footer"}));
}

void TestLogic::marksWhereAChatWasCompacted()
{
    QList<MessageEntry> entries = {user("msg_1", 1000, "Explain"), assistant("msg_2", "msg_1", 1100, 1200),
                                   compaction("msg_3", 1300)};
    ThreadModel model(false);
    ThreadModel::Input input;
    input.entries = &entries;
    input.busy = true;
    auto state = [&] {
        model.update(input);
        return model.rows()[2].item["state"].toString();
    };
    QCOMPARE(state(), QStringLiteral("running"));
    QCOMPARE(kinds(model), (QStringList{"user", "footer", "compaction", "working", "footer"}));
    QVERIFY(model.rows()[2].item["auto"].toBool());

    entries << assistant("msg_4", "msg_3", 1310);
    entries[3].info.insert("summary", true);
    entries[3].parts = {json(R"({"id":"prt_x","type":"text","text":"So far: the broker."})")};
    QCOMPARE(state(), QStringLiteral("running"));
    entries[3].info.insert("finish", "stop");
    QCOMPARE(state(), QStringLiteral("done"));

    // a failed one ends too, and a stopped one says nothing of how it ended
    input.busy = false;
    entries[3].info.insert("finish", "error");
    entries[3].info.insert("error", json(R"({"name":"ContextOverflowError","data":{"message":"Session too large to compact"}})"));
    QCOMPARE(state(), QStringLiteral("failed"));
    QCOMPARE(kinds(model), (QStringList{"user", "footer", "compaction", "summary", "error", "footer"}));
    const QList<QJsonObject> text = entries[3].parts;
    entries[3].parts = {json(R"({"id":"prt_s","type":"step-start"})")};
    model.update(input);
    QCOMPARE(kinds(model), (QStringList{"user", "footer", "compaction", "error", "footer"}));
    entries[3].parts = text;
    entries[3].info.remove("finish");
    entries[3].info.remove("error");
    QCOMPARE(state(), QStringLiteral("failed"));

    // OpenCode goes on with a prompt of its own, which nobody typed
    entries[3].info.insert("finish", "stop");
    entries << user("msg_5", 1400) << assistant("msg_6", "msg_5", 1410, 1500);
    entries[4].parts[0].insert("synthetic", true);
    QCOMPARE(state(), QStringLiteral("done"));
    QCOMPARE(kinds(model), (QStringList{"user", "footer", "compaction", "summary", "footer", "footer"}));
}

void TestLogic::buildsTheThreadsRows()
{
    MessageEntry prompt = user("msg_1", 1000, "Explain");
    MessageEntry step = assistant("msg_2", "msg_1", 1100);
    step.parts = {json(R"({"id":"prt_r","type":"reasoning","text":"Hmm","time":{"start":1100}})"),
                  json(R"({"id":"prt_t","type":"tool","tool":"bash","callID":"c1","state":{"status":"running","input":{"command":"ls"},"time":{"start":1200}}})"),
                  json(R"({"id":"prt_x","type":"text","text":"Look:\n\n```sh\nls\n```"})")};
    QList<MessageEntry> entries = {prompt, step};
    QHash<QString, bool> expanded;
    ThreadModel model(false);
    ThreadModel::Input input;
    input.entries = &entries;
    input.busy = true;
    input.expanded = &expanded;
    input.permissions = {json(R"({"id":"per_1","tool":{"callID":"c1"}})")};
    model.update(input);
    QCOMPARE(kinds(model), (QStringList{"user", "thinking", "tool", "markdown", "code", "footer"}));
    const auto &rows = model.rows();
    // the thinking runs and is open; the tool waits for approval and opens for it
    QVERIFY(rows[1].item["running"].toBool());
    QVERIFY(rows[1].item["expanded"].toBool());
    QVERIFY(rows[2].item["waiting"].toBool());
    QVERIFY(rows[2].item["expanded"].toBool());
    QCOMPARE(rows[2].item["summary"].toString(), QStringLiteral("Waiting for your approval"));
    QVERIFY(rows[5].item["live"].toBool());

    // a streaming delta changes its row (and the footer's copy of the answer) and moves none
    QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    entries[1].parts[2].insert("text", "Look:\n\n```sh\nls -la\n```");
    model.update(input);
    QCOMPARE(inserted.size(), 0);
    QCOMPARE(removed.size(), 0);
    QCOMPARE(changed.size(), 2);
    QCOMPARE(changed[0].first().toModelIndex().row(), 4);
    QCOMPARE(changed[1].first().toModelIndex().row(), 5);

    // the answer ends: the user closes the thinking, the tool completes, the footer shows actions
    expanded.insert("prt_r", false);
    entries[1].parts[0].insert("time", json(R"({"start":1100,"end":1500})"));
    entries[1].parts[1].insert("state", json(R"({"status":"completed","input":{"command":"ls"},"output":"a\nb","time":{"start":1200,"end":1300}})"));
    entries[1].info.insert("time", json(R"({"created":1100,"completed":2000})"));
    input.busy = false;
    input.permissions.clear();
    model.update(input);
    QVERIFY(!model.rows()[1].item["expanded"].toBool());
    QCOMPARE(model.rows()[2].item["output"].toString(), QStringLiteral("a\nb"));
    QVERIFY(!model.rows()[5].item["live"].toBool());
    QCOMPARE(model.rows()[5].item["end"].toDouble(), 2000.0);

    // undoing from the prompt marks it and everything after
    input.revertID = "msg_1";
    model.update(input);
    QCOMPARE(keys(model).first(), QStringLiteral("undo"));
    QVERIFY(model.rows()[1].item["undone"].toBool());
}

void TestLogic::showsWhatRunsWhileAPromptWaits()
{
    QList<MessageEntry> entries = {user("msg_1", 1000, "One"), assistant("msg_2", "msg_1", 1100), user("msg_3", 1200, "Two")};
    entries[1].parts = {json(R"({"id":"prt_1","type":"tool","tool":"bash","callID":"c1","state":{"status":"running","input":{},"time":{"start":1100}}})")};
    ThreadModel model(false);
    ThreadModel::Input input;
    input.entries = &entries;
    input.busy = true;
    model.update(input);
    QCOMPARE(kinds(model), (QStringList{"user", "tool", "footer", "user"}));
    QVERIFY(model.rows()[1].item["running"].toBool());
    QVERIFY(model.rows()[2].item["live"].toBool());

    entries[1].info.insert("time", json(R"({"created":1100,"completed":1300})"));
    model.update(input);
    QCOMPARE(kinds(model), (QStringList{"user", "tool", "footer", "user", "working", "footer"}));
    QVERIFY(!model.rows()[2].item["live"].toBool());
}

void TestLogic::keepsTheThreadsRowsRightAsTheChatChanges()
{
    auto tool = [](const QString &id, const QString &call, const QString &status) {
        return QJsonObject{{"id", id}, {"type", "tool"}, {"tool", "bash"}, {"callID", call},
                           {"state", QJsonObject{{"status", status}, {"input", QJsonObject{{"command", "ls"}}}, {"output", "a"}}}};
    };
    auto text = [](const QString &id, const QString &words) {
        return QJsonObject{{"id", id}, {"type", "text"}, {"text", words}};
    };
    QList<MessageEntry> entries = {user("msg_1", 1000, "One"), assistant("msg_2", "msg_1", 1100, 1200),
                                   user("msg_3", 2000, "Two"), assistant("msg_4", "msg_3", 2100, 2200)};
    entries[1].parts = {tool("prt_1", "c1", "completed"), text("prt_2", "First answer")};
    entries[3].parts = {tool("prt_3", "c2", "running"), text("prt_4", "Second answer")};
    QHash<QString, bool> expanded;
    ThreadModel model(false);
    ThreadModel::Input input;
    input.entries = &entries;
    input.expanded = &expanded;

    // after every change the thread is the one a new view of the chat would show
    const QList<std::pair<const char *, std::function<void()>>> changes = {
        {"first shown", [] {}},
        {"a new prompt runs", [&] { entries << user("msg_5", 3000, "Three"); input.busy = true; }},
        {"its answer begins", [&] { entries << assistant("msg_6", "msg_5", 3100); entries[5].parts << text("prt_5", "Th"); }},
        {"it streams", [&] { entries[5].parts[0].insert("text", "Third answer"); }},
        {"an earlier step changes", [&] { entries[1].parts[1].insert("text", "First answer, *edited*"); }},
        {"an earlier call opens", [&] { expanded.insert("prt_1", true); }},
        {"an earlier call asks", [&] { input.permissions << json(R"({"id":"per_1","tool":{"callID":"c2"}})"); }},
        {"it is answered", [&] { input.permissions.clear(); }},
        {"an earlier message goes", [&] { entries.removeAt(3); }},
        {"the answer ends", [&] { entries.last().info.insert("time", json(R"({"created":3100,"completed":3200})")); input.busy = false; }},
        {"undone from the second prompt", [&] { input.revertID = "msg_3"; }},
        {"brought back", [&] { input.revertID.clear(); }},
        {"the last turn goes", [&] { entries.remove(3, 2); }},
        {"another chat", [&] { entries = {user("msg_7", 1, "Hello"), assistant("msg_8", "msg_7", 2, 3)}; }},
    };
    for (const auto &[what, change] : changes) {
        change();
        model.update(input);
        ThreadModel fresh(false);
        fresh.update(input);
        QCOMPARE(keys(model), keys(fresh));
        for (int i = 0; i < model.rowCount(); ++i) {
            QVERIFY2(model.rows()[i].kind == fresh.rows()[i].kind && model.rows()[i].item == fresh.rows()[i].item,
                     qPrintable(QStringLiteral("%1: row %2").arg(QLatin1String(what), model.rows()[i].key)));
        }
    }
}

void TestLogic::showsAnEmptyChatAndASubAgentsSteps()
{
    ThreadModel thread(false);
    thread.update({});
    QCOMPARE(kinds(thread), QStringList{"empty"});

    ThreadModel steps(true);
    steps.update({});
    QCOMPARE(kinds(steps), QStringList{"loading"});
    QList<MessageEntry> entries = {user("msg_1", 1)};
    ThreadModel::Input input;
    input.missing = "ses_1";
    for (ThreadModel *model : {&thread, &steps}) {
        model->update(input);
        QCOMPARE(kinds(*model), QStringList{"missing"});
        QCOMPARE(model->rows().first().item["session"].toString(), QStringLiteral("ses_1"));
    }
    input.missing.clear();
    input.entries = &entries;
    steps.update(input);
    QCOMPARE(kinds(steps), QStringList{"note"});
    MessageEntry step = assistant("msg_2", "msg_1", 2);
    step.parts = {json(R"({"id":"prt_x","type":"text","text":"Done."})")};
    step.info.insert("error", json(R"({"name":"MessageAbortedError"})"));
    entries << step;
    steps.update(input);
    QCOMPARE(kinds(steps), (QStringList{"markdown", "stopped"}));
}

void TestLogic::keepsTheChatListsRowsWhenTheOrderChanges()
{
    SessionListModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
    QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
    QSignalSpy counts(&model, &SessionListModel::countChanged);
    auto rows = [](const QStringList &ids) {
        QList<SessionListModel::Row> list;
        for (const QString &id : ids)
            list << SessionListModel::Row{id, QStringLiteral("Chat ") + id};
        return list;
    };
    auto ids = [&model] {
        QStringList list;
        for (int i = 0; i < model.count(); ++i)
            list << model.index(i).data(SessionListModel::IdRole).toString();
        return list;
    };
    const QStringList letters{"a", "b", "c", "d", "e"};
    model.update(rows(letters));
    QCOMPARE(ids(), letters);
    QCOMPARE(counts.size(), 1);

    // the chat that got a message moves to the top
    const QPersistentModelIndex d = model.index(3);
    model.update(rows({"d", "a", "b", "c", "e"}));
    QCOMPARE(ids(), (QStringList{"d", "a", "b", "c", "e"}));
    QCOMPARE(d.row(), 0);
    QCOMPARE(counts.size(), 1);
    // new, deleted, moved and renamed ones at once
    QList<SessionListModel::Row> mixed = rows({"f", "c", "d", "g", "e"});
    mixed[2].title = QStringLiteral("Renamed");
    model.update(mixed);
    QCOMPARE(ids(), (QStringList{"f", "c", "d", "g", "e"}));
    QCOMPARE(d.row(), 2);
    QCOMPARE(d.data(SessionListModel::TitleRole).toString(), QStringLiteral("Renamed"));
    model.update({});
    QCOMPARE(model.count(), 0);
    QVERIFY(!d.isValid());
    QCOMPARE(resets.size(), 0);

    // a search starts at the top of its own list, which stays filtered
    model.update(mixed);
    model.setQuery(QStringLiteral(" chat "));
    QCOMPARE(resets.size(), 1);
    QCOMPARE(ids(), (QStringList{"f", "c", "g", "e"}));
    model.update(rows(letters));
    QCOMPARE(ids(), letters);
}

// ---------- bob's settings ----------

void TestLogic::readsAndSavesSettings()
{
    QTemporaryDir dir;
    const QString path = dir.filePath("settings.json");
    BobSettingsStore fresh(path);
    QCOMPARE(fresh.get(), BobSettings());
    QVERIFY(fresh.get().autoJoin);
    QCOMPARE(fresh.set({"  /w/bob.toml ", " ", false}), QString());
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    // the Tauri app's keys: unset paths are null
    QCOMPARE(QJsonDocument::fromJson(file.readAll()).object(),
             json(R"({"config":"/w/bob.toml","binary":null,"autoJoin":false})"));
    file.close();
    BobSettingsStore again(path);
    QCOMPARE(again.get().config, QStringLiteral("/w/bob.toml"));
    QVERIFY(again.get().binary.isEmpty());
    QVERIFY(!again.get().autoJoin);

    // paths as a shell reads them: bob-manager runs in the bob.toml's folder, not in this one
    QCOMPARE(again.set({"~/bob.toml", "tools/bob-manager", true}), QString());
    QCOMPARE(again.get().config, QDir::home().filePath("bob.toml"));
    QCOMPARE(again.get().binary, QDir::current().filePath("tools/bob-manager"));

    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("{broken");
    file.close();
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("ignoring .*settings.json"));
    QCOMPARE(BobSettingsStore(path).get(), BobSettings());
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(R"({"config":"/x/bob.toml"})");
    file.close();
    QVERIFY(BobSettingsStore(path).get().autoJoin);
}

QTEST_GUILESS_MAIN(TestLogic)
