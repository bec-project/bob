// The BEC plugin's cards and scan calls, against recorded tool results (the plugin's fixtures).
#include "beccards.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStringList>
#include <QTest>

using namespace BecCards;

namespace {
QString output(const QString &name)
{
    QFile file(QStringLiteral(BEC_FIXTURES "/%1.json").arg(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("no fixture %s", qPrintable(name));
    return QString::fromUtf8(file.readAll());
}

// The card for a recorded result of `tool` (the fixture of its name, or another one)
QJsonObject card(const QString &tool, const QString &fixture = {})
{
    return buildCard(tool, parseToolResult(output(fixture.isEmpty() ? tool : fixture)));
}

// A row of a card's table, as its cells' texts or tones
QStringList row(const QJsonObject &card, int index, const char *part = "text")
{
    QStringList cells;
    for (const QJsonValue &cell : card.value("table").toObject().value("rows").toArray().at(index).toArray())
        cells << cell.toObject().value(QLatin1String(part)).toString();
    return cells;
}

// A card's badges or stats as "text: tone" or "label: value"
QStringList chips(const QJsonObject &card, const QString &list)
{
    QStringList chips;
    for (const QJsonValue &value : card.value(list).toArray()) {
        const QJsonObject chip = value.toObject();
        chips << (list == "badges" ? chip.value("text").toString() + ": " + chip.value("tone").toString()
                                   : chip.value("label").toString() + ": " + chip.value("value").toString());
    }
    return chips;
}

QJsonObject json(const char *text)
{
    return QJsonDocument::fromJson(text).object();
}

QJsonObject find(const QJsonArray &list, const std::function<bool(const QJsonObject &)> &match)
{
    for (const QJsonValue &item : list) {
        if (match(item.toObject()))
            return item.toObject();
    }
    return {};
}
} // namespace

class TestBec : public QObject
{
    Q_OBJECT

public:
    // PSI's time zone, spelled out so that it needs no time zone database
    static void initMain() { qputenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3"); }

private slots:
    void readsTheServersJsonText()
    {
        QVERIFY(!parseToolResult(output("bec_queue")).value("summary").toString().isEmpty());
        QVERIFY(parseToolResult(QStringLiteral("total 8\ndrwxr-xr-x")).isEmpty());
        QVERIFY(parseToolResult(QStringLiteral("{\"no\":\"summary\"}")).isEmpty());
        QVERIFY(parseToolResult(QStringLiteral("[1,2]")).isEmpty());
        QVERIFY(!parseToolResult(json("{\"summary\": \"structured\"}")).isEmpty());
    }

    void drawsEveryFixture_data()
    {
        QTest::addColumn<QString>("name");
        for (const char *name : {"bec_beamline_states", "bec_code_read", "bec_code_search", "bec_code_traceback",
                                 "bec_device_diagnose", "bec_device_read", "bec_devices", "bec_diagnose", "bec_docs_search",
                                 "bec_log_analysis", "bec_log_range", "bec_logs", "bec_ping", "bec_queue", "bec_scan_help",
                                 "bec_scan_history", "bec_scans", "bec_status", "mcp_status"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }
    void drawsEveryFixture()
    {
        QFETCH(QString, name);
        const QJsonObject result = parseToolResult(output(name));
        QVERIFY(!result.isEmpty());
        QCOMPARE(buildCard(name, result).value("summary"), result.value("summary"));
        QCOMPARE(unreachable(result), QString());
    }

    // Every tool answers this way, without any data of its own.
    void saysOnlyThatBecIsUnreachable_data() { drawsEveryFixture_data(); }
    void saysOnlyThatBecIsUnreachable()
    {
        QFETCH(QString, name);
        const QJsonObject answer = card(name, "bec_unreachable");
        QCOMPARE(answer.value("title").toString(), title(name));
        QCOMPARE(answer.value("tone").toString(), QString("error"));
        QCOMPARE(answer.value("summary").toString(), unreachable(parseToolResult(output("bec_unreachable"))));
        QCOMPARE(answer.value("findings").toArray().size(), 1);
        const bool namesRedis = name == "bec_ping" || name == "bec_status";
        QCOMPARE(chips(answer, "badges"), namesRedis ? QStringList("Redis 127.0.0.1:6379: error") : QStringList());
        QCOMPARE(chips(answer, "stats"), QStringList());
        QCOMPARE(row(answer, 0), QStringList());
        // an empty list of incidents would say that there are none
        QVERIFY(!answer.contains("incidents"));
    }

    void showsADeviceReadingWithoutADevice()
    {
        const QJsonObject answer = buildCard("bec_device_read", json(R"({"ok": false, "summary": "Name a device, e.g. samx.",
            "findings": [], "data": {"device_count": 216}})"));
        QCOMPARE(answer.value("summary").toString(), QString("Name a device, e.g. samx."));
        QCOMPARE(chips(answer, "badges"), QStringList());
    }

    void showsADeviceReadingAgainstItsLimits()
    {
        const QJsonObject reading = card("bec_device_read");
        const QJsonObject gauge = reading.value("gauge").toObject();
        QCOMPARE(gauge.value("label").toString(), QString("samx"));
        QCOMPARE(gauge.value("value").toString(), QString("5.005 mm"));
        QCOMPARE(gauge.value("low").toString(), QString("-50"));
        QVERIFY(gauge.value("fraction").toDouble() > 0.5);
        QCOMPARE(reading.value("table").toObject().value("columns").toArray(), QJsonArray({"Signal", "Value", "Age"}));

        const QJsonObject moving = buildCard("bec_device_read", json(R"({"summary": "s", "data": {"name": "samx", "egu": "mm",
            "limits": {"low": -50, "high": 50}, "readback": {"samx_motor_is_moving": {"value": 0, "age_s": 2.5}}}})"));
        QVERIFY(!moving.contains("gauge"));
        QCOMPARE(row(moving, 0), QStringList({"samx_motor_is_moving", "0", "2.5 s"}));
    }

    void roundsReadingsToSixDigitsButNoWholeOnes_data()
    {
        QTest::addColumn<double>("value");
        QTest::addColumn<QString>("shown");
        QTest::newRow("whole") << 1234567.0 << "1234567";
        QTest::newRow("small") << 5.005004481443811 << "5.005";
        QTest::newRow("below one") << 0.000123456789 << "0.000123457";
        QTest::newRow("six before the point") << -123456.7 << "-123457";
        QTest::newRow("more before the point") << 1234567.8 << "1234568";
        QTest::newRow("a time in seconds") << 1765872000.12 << "1765872000";
    }
    void roundsReadingsToSixDigitsButNoWholeOnes()
    {
        QFETCH(double, value);
        const QJsonObject readback{{"samx", QJsonObject{{"value", value}}}};
        QTEST(row(buildCard("bec_device_read", QJsonObject{{"summary", "s"}, {"data", QJsonObject{{"readback", readback}}}}), 0).at(1), "shown");
    }

    void listsDevicesWithANoteWhenThePageIsPartial()
    {
        const QJsonObject devices = card("bec_devices");
        const QJsonObject table = devices.value("table").toObject();
        QCOMPARE(table.value("rows").toArray().size(), 5);
        QCOMPARE(table.value("note").toString(), QString("Showing 1–5 of 216"));
        QVERIFY(!find(devices.value("stats").toArray(), [](const QJsonObject &s) { return s.value("label") == "positioner"; }).isEmpty());
    }

    void showsWhatRunsAndWaitsInTheQueue()
    {
        const QJsonObject queue = card("bec_queue", "bec_queue_running");
        QCOMPARE(chips(queue, "badges"), QStringList({"primary: RUNNING, locked: warn"}));
        QCOMPARE(chips(queue, "stats"), QStringList({"primary waiting: 1"}));
        QCOMPARE(row(queue, 0), QStringList({"12", "line_scan", "RUNNING", "10 of 50 · 20 % · about 3 min left"}));
        QCOMPARE(row(queue, 1), QStringList({"–", "line_scan", "PENDING", "samx [-5, 5], steps=50, exp_time=0.1, relative=True"}));
        QCOMPARE(row(queue, 2), QStringList({"10", "line_scan", "COMPLETED", ""}));
        QCOMPARE(row(queue, 3), QStringList({"11", "line_scan", "STOPPED", "user"}));
        // the lock is a finding already
        QCOMPARE(queue.value("findings").toArray().size(), 1);
    }

    void showsOtherQueuesAndWhatTheListLeavesOut()
    {
        const QJsonObject queue = buildCard("bec_queue", json(R"({"summary": "s", "data": {
            "queues": {"alignment": {"status": "PAUSED", "locks": [], "size": 12, "items": [
                {"position": 0, "status": "PENDING", "requests": [{"request": "mv", "scan_number": null, "args": ""}],
                 "waiting_for_device_locks": ["samx", "samy"], "more_requests": 2}]}},
            "running": null, "history": []}})"));
        QCOMPARE(row(queue, 0), QStringList({"–", "mv (alignment)", "PENDING", "waits for samx, samy"}));
        QCOMPARE(chips(queue, "stats"), QStringList({"alignment waiting: 12"}));
        QCOMPARE(queue.value("table").toObject().value("note").toString(), QString("13 more waiting"));
    }

    void showsMovesThatDidNotFinish()
    {
        const QJsonObject queue = buildCard("bec_queue", json(R"({"summary": "s", "data": {"queues": {}, "running": null, "history": [
            {"status": "COMPLETED", "reason": null, "queue": "primary", "requests": ["mv"], "scan_numbers": [],
             "failed_devices": {"samx": "LimitError: position=100", "samy": "no reason given"}},
            {"status": "STOPPED", "reason": "user", "queue": "primary", "requests": ["mv"], "scan_numbers": [],
             "failed_devices": {"samx": "DeviceStopped"}}]}})"));
        QCOMPARE(row(queue, 0).last(), QString("samx: LimitError: position=100 · samy: no reason given"));
        QCOMPARE(row(queue, 0, "tone").at(2), QString("warn"));
        QCOMPARE(row(queue, 1).last(), QString("user · samx: DeviceStopped"));
        QCOMPARE(row(queue, 1, "tone").at(2), QString("error"));
    }

    void showsBeamlineStatesAndTheInterlock()
    {
        const QJsonObject states = card("bec_beamline_states", "bec_beamline_states_tripped");
        QCOMPARE(chips(states, "badges"), QStringList({"interlock tripped: error", "queue locked: warn"}));
        QCOMPARE(row(states, 0), QStringList({"samx_in_range", "valid", "samx within limits", "3.2 s"}));
        QCOMPARE(row(states, 1), QStringList({"shutter_open", "invalid", "Shutter is closed", "3.2 s"}));
        QCOMPARE(row(states, 0, "tone").at(1), QString("ok"));
        QCOMPARE(row(states, 1, "tone").at(1), QString("error"));
        QCOMPARE(row(states, 2, "tone").at(1), QString("warn"));
    }

    void showsServicesThatAreMissingOrMeasureNothing()
    {
        const QJsonObject status = card("bec_status", "bec_status_missing");
        QCOMPARE(row(status, 0), QStringList({"DeviceServer", "RUNNING", "1.5 %", "321 MB", "60 min", "4.1.6"}));
        QCOMPARE(row(status, 1), QStringList({"ScanServer", "RUNNING", "–", "–", "–", "4.1.6"}));
        QCOMPARE(row(status, 2), QStringList({"ScanBundler", "MISSING", "–", "–", "–", "–"}));
        QCOMPARE(row(status, 2, "tone").at(1), QString("error"));
    }

    void showsThePing()
    {
        const QJsonObject ping = card("bec_ping");
        QCOMPARE(chips(ping, "badges"), QStringList({"Redis localhost:6379 · 10.4 ms: ok"}));
        QCOMPARE(chips(ping, "stats"), QStringList({"services: 4", "clients: 2"}));
    }

    void listsTheScansAndExplainsOne()
    {
        QCOMPARE(row(card("bec_scans"), 0), QStringList({"acquire", "A simple acquisition at the current position."}));

        const QJsonObject help = card("bec_scan_help");
        QCOMPARE(help.value("title").toString(), QString("Scan · line_scan"));
        QCOMPARE(chips(help, "badges"), QStringList({"pass (device, start, stop) as a group, at least 1 time: neutral"}));
        QCOMPARE(row(help, 3), QStringList({"steps", "int", "required", "steps · > 0"}));
        QCOMPARE(row(help, 5), QStringList({"exp_time", "float", "optional", "Exposure time in seconds · default 0, s, >= 0"}));
        QCOMPARE(help.value("code").toObject().value("text").toString(),
                 QString("scans.line_scan(dev.samx, -1.0, 1.0, steps=10, relative=True)"));
    }

    void linksTheDocumentationPages()
    {
        const QJsonArray links = card("bec_docs_search").value("links").toArray();
        QCOMPARE(links.size(), 5);
        const QJsonObject page = links.first().toObject();
        QCOMPARE(page.value("title").toString(), QString("Run Your First Scan"));
        QCOMPARE(page.value("subtitle").toString(), QString("1. Submit a simple line scan"));
        QCOMPARE(page.value("url").toString(),
                 QString("https://bec-project.github.io/bec_docs/getting-started/quick-start/04-run-your-first-scan.html"));
        QVERIFY(page.value("snippet").toString().startsWith("Run a short line scan"));
    }

    void showsADiagnosisInNumbers()
    {
        QCOMPARE(chips(card("bec_diagnose"), "stats"),
                 QStringList({"services up: 7/7", "devices: 216", "primary queue: RUNNING"}));

        const QJsonObject device = card("bec_device_diagnose");
        QCOMPARE(chips(device, "badges"), QStringList({"enabled: ok"}));
        QCOMPARE(device.value("gauge").toObject().value("value").toString(), QString("5.005"));
        const QJsonObject note = device.value("findings").toArray().first().toObject();
        QCOMPARE(note.value("severity").toString(), QString("info"));
        QCOMPARE(note.value("next").toString(), QString("bec_device_read(device=\"samx\")"));
    }

    void describesADeviceByWhatIsSet()
    {
        const QJsonObject device = buildCard("bec_device_info", json(R"({"summary": "s", "data": {
            "name": "samx", "type": "positioner", "device_class": "SimPositioner", "enabled": true, "read_only": false,
            "readout_priority": "baseline", "description": null, "egu": "mm", "tags": [], "hinted_signals": ["samx"],
            "device_config": {"delay": 1}, "signal_count": 7}})"));
        QCOMPARE(row(device, 0), QStringList({"name", "samx"}));
        QCOMPARE(row(device, 3), QStringList({"enabled", "yes"}));
        QCOMPARE(row(device, 5), QStringList({"read only", "no"}));
        QCOMPARE(row(device, 6), QStringList({"egu", "mm"}));
        QCOMPARE(row(device, 7), QStringList({"hinted signals", "samx"}));
        QCOMPARE(row(device, 8), QStringList({"device config", "{\"delay\":1}"}));
    }

    void listsLogMessagesAndNamesEachAlarmOnce()
    {
        const QJsonObject logs = buildCard("bec_logs", json(R"({"summary": "s", "findings": ["Error: MAJOR alarm on samx, raised once: limit"],
            "data": {"alarms": [{"severity": "MAJOR", "device": "samx", "count": 1, "message": "limit"}],
                     "entries": [{"service": "ScanServer", "level": "ERROR", "count": 3, "message": "failed"}]}})"));
        QCOMPARE(logs.value("findings").toArray().size(), 1);
        const QJsonObject line = logs.value("lines").toArray().first().toObject();
        QCOMPARE(line.value("text").toString(), QString("failed"));
        QVERIFY(line.value("meta").toString().startsWith("ScanServer · ERROR ×3"));
    }

    void marksWhereALongTextIsCut()
    {
        const QString line = QStringLiteral("word ").repeated(100);
        const QJsonObject logs = buildCard("bec_logs", QJsonObject{{"summary", "s"}, {"data", QJsonObject{{"entries", QJsonArray{
            QJsonObject{{"message", line}, {"level", "ERROR"}}, QJsonObject{{"message", "short"}, {"level", "ERROR"}}}}}}});
        const QJsonArray lines = logs.value("lines").toArray();
        QCOMPARE(lines[0].toObject().value("text").toString(), line.left(399) + QStringLiteral("…"));
        QCOMPARE(lines[1].toObject().value("text").toString(), QString("short"));
    }

    // the server's times are UTC
    void showsTimesOnThisComputersClock()
    {
        QCOMPARE(row(card("bec_scan_history"), 0), QStringList({"6", "line_scan", "closed", "62.8 s", "60", "2026-10-09 00:21:32"}));
        const auto started = [](const QString &time) {
            return row(buildCard("bec_scan_history", QJsonObject{{"summary", "s"}, {"data", QJsonObject{
                {"scans", QJsonArray{QJsonObject{{"start_time", time}}}}}}}), 0).last();
        };
        const QDateTime noon(QDate::currentDate(), QTime(12, 0));
        QCOMPARE(started(noon.toUTC().toString(Qt::ISODate)), QString("12:00:00"));
        QCOMPARE(started("2026-12-08T09:00:01.250+00:00"), QString("2026-12-08 10:00:01"));
        QCOMPARE(started("yesterday"), QString("yesterday"));
        QCOMPARE(started(QString()), QString());

        const auto when = [](const char *first, const char *last) {
            const QJsonObject incident{{"first", first}, {"last", last}};
            return buildCard("bec_log_analysis", QJsonObject{{"summary", "s"}, {"data", QJsonObject{{"incidents", QJsonArray{incident}}}}})
                .value("incidents").toArray().first().toObject().value("when").toString();
        };
        QCOMPARE(when("2026-12-08T09:00:01.250+00:00", "2026-12-08T09:00:01.750+00:00"), QString("2026-12-08 10:00:01"));
        QCOMPARE(when("2026-12-08T09:00:01.250+00:00", "2026-12-08T09:03:00.000+00:00"), QString("2026-12-08 10:00:01–10:03:00"));
        QCOMPARE(when("2026-12-08T22:59:59.000+00:00", "2026-12-08T23:00:00.000+00:00"), QString("2026-12-08 23:59:59–2026-12-09 00:00:00"));
    }

    void splitsFindingsIntoTextAndNextStep()
    {
        const QJsonObject diagnosis = buildCard("bec_diagnose", json("{\"ok\": true, \"summary\": \"s\", \"findings\": [\"Warning: the queue is paused. Next: bec_queue().\"]}"));
        const QJsonObject finding = diagnosis.value("findings").toArray().first().toObject();
        QCOMPARE(finding.value("severity").toString(), QString("warning"));
        QCOMPARE(finding.value("tone").toString(), QString("warn"));
        QCOMPARE(finding.value("text").toString(), QString("the queue is paused."));
        QCOMPARE(finding.value("next").toString(), QString("bec_queue()"));
        QCOMPARE(diagnosis.value("tone").toString(), QString("warn"));
        QCOMPARE(buildCard("bec_status", json("{\"ok\": false, \"summary\": \"BEC is down\"}")).value("tone").toString(), QString("error"));
    }

    void keepsTheSummaryForAShapeItDoesNotKnow()
    {
        const QJsonObject unknown = buildCard("bec_new_tool", json("{\"summary\": \"fine\", \"data\": {\"x\": 1}}"));
        QCOMPARE(unknown.value("title").toString(), QString("bec new tool"));
        QCOMPARE(unknown.value("summary").toString(), QString("fine"));
        QVERIFY(title("bec_new_tool").isEmpty());
    }

    // Keyword arguments come out in Qt's key order (alphabetical), not the order they were sent in.
    void formatsScanCallsAsTypedInTheBecClient()
    {
        QCOMPARE(formatScanCall(json("{\"scan\": \"line_scan\", \"args\": [\"samx\", -1, 1], \"kwargs\": {\"steps\": 10, \"relative\": true}}")),
                 QString("scans.line_scan(dev.samx, -1, 1, relative=True, steps=10)"));
        QCOMPARE(formatScanCall(json("{\"scan_name\": \"acquire\", \"args\": \"[]\", \"kwargs\": \"{\\\"exp_time\\\": 0.1}\"}")),
                 QString("scans.acquire(exp_time=0.1)"));
        QCOMPARE(formatScanCall(json("{\"scan\": \"line_scan\", \"args\": [\"samx\", -1, 1], \"kwargs\": {\"steps\": 10, \"relative\": false, \"name\": \"it's\"}}")),
                 QString("scans.line_scan(dev.samx, -1, 1, name='it\\'s', relative=False, steps=10)"));
        QCOMPARE(formatScanCall(json("{\"scan\": \"grid_scan\", \"args\": [\"samx\", -2, 2, 5], \"kwargs\": {\"md\": {\"sample\": \"Fe\"}, \"positions\": null}}")),
                 QString("scans.grid_scan(dev.samx, -2, 2, 5, md={'sample': 'Fe'}, positions=None)"));
    }

    // An approval shows this text for what will run, so nothing in it may read as something else.
    void escapesTextInScanCallsLikePython()
    {
        const auto call = [](const QString &text) {
            return formatScanCall({{"scan", "acquire"}, {"kwargs", QJsonObject{{"name", text}}}});
        };
        QCOMPARE(call(QStringLiteral("it's C:\\a")), QStringLiteral("scans.acquire(name='it\\'s C:\\\\a')"));
        QCOMPARE(call(QStringLiteral("a\nb\r\tc")), QStringLiteral("scans.acquire(name='a\\nb\\r\\tc')"));
        QCOMPARE(call(QStringLiteral("Prüfung μ 🙂")), QStringLiteral("scans.acquire(name='Prüfung μ 🙂')"));
        // a no-break space, a right-to-left override, half a surrogate pair, a private character
        QCOMPARE(call(QString(QChar(0xa0)) + QChar(0x202e)), QStringLiteral("scans.acquire(name='\\xa0\\u202e')"));
        QCOMPARE(call(QString(QChar(0xd800))), QStringLiteral("scans.acquire(name='\\ud800')"));
        const char32_t unassigned = 0xf0000;
        QCOMPARE(call(QString::fromUcs4(&unassigned, 1)), QStringLiteral("scans.acquire(name='\\U000f0000')"));
        // names that are none in Python, as keywords and in a dict
        const QJsonObject keywords{{"exp_time", 1}, {"steps=5) #", 2}, {"md", QJsonObject{{"a'b", 3}}}};
        QCOMPARE(formatScanCall({{"scan", "acquire"}, {"kwargs", keywords}}),
                 QStringLiteral("scans.acquire(exp_time=1, md={'a\\'b': 3}, **{'steps=5) #': 2})"));
        // only a whole name is a device
        QCOMPARE(formatScanCall(json(R"({"scan": "mv", "args": ["samx\n", "samx", 1]})")),
                 QStringLiteral("scans.mv('samx\\n', dev.samx, 1)"));
    }

    void wordsHowTheToolWaitsForTheScan()
    {
        QCOMPARE(formatScanCall(json(R"({"scan": "acquire", "args": null, "kwargs": null, "wait": false, "timeout": 30})")),
                 QString("scans.acquire()  # wait=False, timeout=30"));
    }

    void leavesInputsThatAreNoPlainScanCallAsSent_data()
    {
        QTest::addColumn<QByteArray>("input");
        QTest::newRow("no scan") << QByteArray(R"({"args": ["samx"]})");
        // the server runs `scan` and does not know `scan_name`
        QTest::newRow("two scans") << QByteArray(R"({"scan": "grid_scan", "scan_name": "acquire"})");
        QTest::newRow("more than a name") << QByteArray("{\"scan\": \"acquire() #\"}");
        QTest::newRow("name with a line break") << QByteArray(R"({"scan": "acquire\n"})");
        QTest::newRow("unknown argument") << QByteArray(R"({"scan": "acquire", "force": true})");
        QTest::newRow("arguments that are no list") << QByteArray(R"({"scan": "mv", "args": "samx, 5"})");
        QTest::newRow("keywords that are no object") << QByteArray(R"({"scan": "acquire", "kwargs": [1]})");
    }

    void leavesInputsThatAreNoPlainScanCallAsSent()
    {
        QFETCH(QByteArray, input);
        QCOMPARE(formatScanCall(json(input)), QString());
        // the row then keeps the app's own summary, and the card shows no call
        QVERIFY(!toolView("bec_run_scan", "running", json(input), QString()).contains("summary"));
        const QJsonObject done = toolView("bec_run_scan", "completed", json(input), QString("{\"submitted\": true, \"scan_number\": 3}"));
        QVERIFY(!done.value("card").toObject().contains("code"));
    }

    void wordsTheSubmissionResult_data()
    {
        QTest::addColumn<QByteArray>("result");
        QTest::addColumn<QString>("summary");
        QTest::addColumn<QString>("tone");
        QTest::newRow("not waited for") << QByteArray(R"({"submitted": true, "accepted": true})") << "The scan is in the queue." << "ok";
        QTest::newRow("queued") << QByteArray(R"({"submitted": true, "status": "queued", "scan_number": 12})")
                                << "Scan #12 is in the queue." << "ok";
        QTest::newRow("running") << QByteArray(R"({"submitted": true, "status": "running", "scan_number": 12})")
                                 << "Scan #12 is running." << "ok";
        QTest::newRow("completed") << QByteArray(R"({"submitted": true, "accepted": true, "status": "completed", "scan_number": 12})")
                                   << "Scan #12 is finished." << "ok";
        QTest::newRow("aborted") << QByteArray(R"({"submitted": true, "accepted": true, "status": "aborted", "reason": "user", "scan_number": 12})")
                                 << "Scan #12 was aborted. Reason: user." << "error";
        QTest::newRow("alarm") << QByteArray(R"({"submitted": true, "accepted": true, "status": "alarm", "error": "LimitError: samx", "scan_number": 12})")
                               << "Scan #12 raised an alarm. LimitError: samx" << "error";
        QTest::newRow("timeout") << QByteArray(R"({"submitted": true, "accepted": true, "status": "timeout", "scan_number": 12})")
                                 << "Scan #12 had not finished when the tool stopped waiting; it may still be running." << "warn";
        QTest::newRow("never queued") << QByteArray(R"({"submitted": true, "accepted": true, "status": "never_queued"})")
                                      << "The scan was accepted but never reached the queue." << "error";
        QTest::newRow("undecided") << QByteArray(R"({"submitted": true, "accepted": null, "status": "undecided"})")
                                   << "The scan was submitted, but the scan server has not answered yet." << "warn";
        QTest::newRow("unknown") << QByteArray(R"({"submitted": true, "status": "parked", "scan_number": 12})")
                                 << "Scan #12 was submitted; its status is parked." << "neutral";
        QTest::newRow("rejected") << QByteArray(R"({"submitted": true, "accepted": false, "guard_message": "locked"})")
                                  << "The scan server rejected the scan: locked" << "error";
        QTest::newRow("refused") << QByteArray(R"({"submitted": false, "error": "unknown scan type 'x'"})") << "unknown scan type 'x'" << "error";
        QTest::newRow("refused like the other tools") << QByteArray(R"({"ok": false, "summary": "Refused by the beamline policy."})")
                                                      << "Refused by the beamline policy." << "error";
        QTest::newRow("no reason") << QByteArray(R"({"submitted": false})") << "The scan was not submitted." << "error";
    }
    void wordsTheSubmissionResult()
    {
        QFETCH(QByteArray, result);
        const QJsonObject card = scanResultCard(json(result), "scans.acquire()");
        QTEST(card.value("summary").toString(), "summary");
        QTEST(card.value("tone").toString(), "tone");
    }

    void findsTheSubmissionInTheAnswer()
    {
        const auto summary = [](const QString &answer) {
            return toolView("bec_run_scan", "completed", QJsonObject(), answer).value("summary").toString();
        };
        QCOMPARE(summary(R"({"submitted": true, "scan_number": 3})"), QString("Scan #3 is in the queue."));
        QCOMPARE(summary(R"({"ok": true, "summary": "s", "data": {"submitted": true, "scan_number": 3}})"), QString("Scan #3 is in the queue."));
        QCOMPARE(summary(output("bec_unreachable")), unreachable(parseToolResult(output("bec_unreachable"))));

        const QJsonObject refused = toolView("bec_run_scan", "completed", json(R"({"scan": "acquire"})"),
            QString(R"({"ok": false, "summary": "Refused by the beamline policy.", "data": {}, "findings": ["Error: scans are off. Next: bec_queue()."]})"));
        QCOMPARE(refused.value("summary").toString(), QString("Refused by the beamline policy."));
        QCOMPARE(refused.value("tone").toString(), QString("error"));
        const QJsonObject card = refused.value("card").toObject();
        QCOMPARE(card.value("findings").toArray().first().toObject().value("next").toString(), QString("bec_queue()"));
        QCOMPARE(card.value("code").toObject().value("text").toString(), QString("scans.acquire()"));
    }

    void showsAFailedScansAlarmsAndFile()
    {
        const QJsonObject card = scanResultCard(json(R"({"submitted": true, "accepted": true, "status": "aborted", "scan_number": 12,
            "alarms": [{"severity": "MAJOR", "device": "samx", "message": "limit reached"}], "file_path": "/data/S00012_master.h5"})"), "x");
        QCOMPARE(card.value("findings").toArray().first().toObject().value("text").toString(), QString("samx: limit reached"));
        QCOMPARE(card.value("lines").toArray().first().toObject().value("text").toString(), QString("/data/S00012_master.h5"));
    }

    void namesWhatAnAbortWouldStop()
    {
        QCOMPARE(stoppable(parseToolResult(output("bec_queue_running"))), QJsonObject({{"id", "q-12"}, {"name", "line_scan #12"}}));
        QCOMPARE(stoppable(parseToolResult(output("bec_queue"))), QJsonObject());
        QCOMPARE(stoppable(parseToolResult(output("bec_unreachable"))), QJsonObject());
        // BEC's control acts on the primary queue, whichever runs
        QCOMPARE(stoppable(json(R"({"summary": "s", "data": {"running": {"queue": "alignment", "request": "mv"}, "queues": {
            "primary": {"items": [{"status": "PENDING", "queue_id": "waiting"}]},
            "alignment": {"items": [{"status": "RUNNING", "queue_id": "runs"}]}}}})")), QJsonObject());
    }

    void saysWhetherTheQueueTookAControl()
    {
        QCOMPARE(queueControlNotice("abort", json(R"({"action": "abort", "requested": true, "queues": {}})")),
                 QString("Sent “abort” to the queue."));
        QCOMPARE(queueControlNotice("abort", json(R"({"error": "scan queue is not available on this client"})")),
                 QString("The queue did not take “abort”: scan queue is not available on this client"));
        QCOMPARE(queueControlNotice("resume", json(R"({"ok": false, "summary": "Refused by the beamline policy."})")),
                 QString("The queue did not take “resume”: Refused by the beamline policy."));
    }

    void drawsAToolRowForEachState()
    {
        QCOMPARE(toolView("bec_queue", "running", QJsonObject(), QJsonValue()).value("label").toString(), QString("Checking the scan queue"));
        QVERIFY(toolView("bec_queue", "error", QJsonObject(), QJsonValue()).value("card").isUndefined());
        const QJsonObject done = toolView("bec_queue", "completed", QJsonObject(), output("bec_queue"));
        QCOMPARE(done.value("label").toString(), QString("Scan queue"));
        QCOMPARE(done.value("card").toObject().value("kind").toString(), QString("bec_queue"));
        const QJsonObject input = json("{\"scan\": \"acquire\", \"args\": [], \"kwargs\": {}}");
        const QJsonObject scan = toolView("bec_run_scan", "completed", input, QString("{\"submitted\": true, \"scan_number\": 3}"));
        QCOMPARE(scan.value("summary").toString(), QString("Scan #3 is in the queue."));
        QCOMPARE(scan.value("card").toObject().value("code").toObject().value("text").toString(), QString("scans.acquire()"));
        QCOMPARE(toolView("bec_run_scan", "completed", input, QString("not json")).value("summary").toString(), QString("scans.acquire()"));
        QVERIFY(toolView("unknown_tool", "completed", QJsonObject(), QString("plain text")).isEmpty());
    }

    void groupsTheLogAnalysisIntoIncidents()
    {
        const QJsonObject analysis = card("bec_log_analysis");
        QVERIFY(!analysis.value("incidents").toArray().isEmpty());
        const QJsonObject limits = find(analysis.value("incidents").toArray(), [](const QJsonObject &i) {
            return i.value("title").toString().startsWith("DeviceInstructionError");
        });
        QVERIFY(limits.value("likelyCause").toString().contains("software limits"));
        QCOMPARE(limits.value("devices").toArray(), QJsonArray({"samx"}));
        QCOMPARE(limits.value("origin").toObject().value("where").toString(),
                 QString("bec_server/scan_server/scans/scan_status.py:183 (_raise_if_failed)"));
        QCOMPARE(limits.value("tracebackRecord").toInt(), 592);
        QVERIFY(!limits.value("context").toArray().isEmpty());
        const QJsonObject cached = find(analysis.value("stats").toArray(), [](const QJsonObject &s) { return s.value("label") == "records cached"; });
        QCOMPARE(cached.value("value").toString(), QString("760 / 3000"));
    }

    void namesAnIncidentWhileTheLogMovesOn()
    {
        const auto key = [](const QString &message, int firstId) {
            const QJsonObject incident{{"kind", "message"}, {"title", "Error in ScanServer"}, {"message", message}, {"first_id", firstId}};
            return buildCard("bec_log_analysis", QJsonObject{{"summary", "s"}, {"data", QJsonObject{{"incidents", QJsonArray{incident}}}}})
                .value("incidents").toArray().first().toObject().value("key").toString();
        };
        const QString first = key("samx1 stuck at -4.2 mm (request 1b2f-77ae)", 10);
        QVERIFY(!first.isEmpty());
        QCOMPARE(key("samx1 stuck at 17 mm (request 9c0d-01ff)", 250), first);
        QVERIFY(key("samx2 stuck at 17 mm (request 9c0d-01ff)", 250) != first);
    }

    void listsLogRecordsWithTheirTracebacks()
    {
        const QJsonObject range = card("bec_log_range");
        QList<int> ids;
        for (const QJsonValue &record : range.value("records").toArray())
            ids << record.toObject().value("id").toInt();
        QCOMPARE(ids, QList<int>({589, 590, 591, 592, 593, 594}));
        const QJsonObject failed = find(range.value("records").toArray(), [](const QJsonObject &r) { return r.value("id").toInt() == 589; });
        QCOMPARE(failed.value("tone").toString(), QString("error"));
        QVERIFY(failed.value("traceback").toObject().value("origin").toString().contains("scan_status.py:183"));
        QCOMPARE(range.value("badges").toArray().first().toObject().value("text").toString(), QString("records 589–594"));
    }

    void showsTracebackFramesWithTheRaisingLineMarked()
    {
        const QJsonObject traceback = card("bec_code_traceback");
        const QJsonArray frames = traceback.value("frames").toArray();
        QCOMPARE(frames.size(), 12);
        const QJsonObject last = frames.at(11).toObject();
        QCOMPARE(last.value("function").toString(), QString("DirectScanWorker._handle_exception"));
        bool marked = false;
        for (const QString &line : last.value("code").toString().split('\n'))
            marked = marked || (line.startsWith('>') && line.contains("raise ScanAbortion"));
        QVERIFY(marked);
        QCOMPARE(traceback.value("exceptions").toArray().at(1).toObject().value("relation").toString(), QString("cause"));
    }

    void showsCodeAndSearchMatches()
    {
        QVERIFY(card("bec_code_read").value("code").toObject().value("label").toString().contains("ScanStatus._raise_if_failed"));
        const QJsonArray rows = card("bec_code_search").value("table").toObject().value("rows").toArray();
        QCOMPARE(rows.first().toArray().first().toObject().value("text").toString(),
                 QString("ophyd_devices/ophyd_devices/sim/sim_positioner.py:174"));
    }
};

QTEST_GUILESS_MAIN(TestBec)
#include "tst_bec.moc"
