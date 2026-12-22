#include "beccards.h"

#include <QDateTime>
#include <QHash>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {

using Card = QJsonObject;

// Of services, queues and their items (upper case), scans and beamline states (lower case)
const QHash<QString, QString> toneForStatus{
    {"RUNNING", "ok"}, {"IDLE", "ok"}, {"BUSY", "info"}, {"ERROR", "error"}, {"MISSING", "error"},
    {"PENDING", "info"}, {"COMPLETED", "ok"}, {"PAUSED", "warn"}, {"DEFERRED_PAUSE", "warn"}, {"LOCKED", "warn"},
    {"CANCELLED", "warn"}, {"STOPPED", "error"},
    {"closed", "ok"}, {"user_completed", "info"}, {"halted", "warn"}, {"aborted", "error"},
    {"valid", "ok"}, {"warning", "warn"}, {"invalid", "error"}};
const QHash<QString, QString> severityTone{{"error", "error"}, {"warning", "warn"}, {"info", "info"}};
const QHash<QString, QString> levelTone{{"ERROR", "error"}, {"CRITICAL", "error"}, {"WARNING", "warn"},
                                        {"SUCCESS", "ok"},   {"INFO", "neutral"},   {"DEBUG", "neutral"}};

const QHash<QString, QString> titles{
    {"bec_status", "BEC services"}, {"bec_ping", "Connection"}, {"bec_devices", "Devices"},
    {"bec_device_info", "Device"}, {"bec_device_read", "Reading"}, {"bec_queue", "Scan queue"},
    {"bec_beamline_states", "Beamline states"}, {"bec_scans", "Available scans"}, {"bec_scan_help", "Scan"},
    {"bec_scan_history", "Recent scans"}, {"bec_logs", "Service logs"}, {"bec_diagnose", "Beamline diagnosis"},
    {"bec_device_diagnose", "Device diagnosis"}, {"bec_docs_search", "Documentation"},
    {"bec_docs_page", "Documentation"}, {"mcp_status", "MCP server"}, {"bec_run_scan", "Scan"},
    {"bec_log_range", "Log records"}, {"bec_log_analysis", "Log analysis"}, {"bec_code_traceback", "Traceback"},
    {"bec_code_read", "Code"}, {"bec_code_search", "Code search"}, {"bec_queue_control", "Queue control"},
    {"bec_service_control", "Service control"}};

// What the tool row says while the call runs, in the user's words.
const QHash<QString, QString> activities{
    {"bec_status", "Checking BEC services"}, {"bec_ping", "Pinging BEC"}, {"bec_devices", "Listing devices"},
    {"bec_device_info", "Looking up the device"}, {"bec_device_read", "Reading the device"},
    {"bec_queue", "Checking the scan queue"}, {"bec_beamline_states", "Checking beamline states"},
    {"bec_scans", "Listing scans"}, {"bec_scan_help", "Looking up the scan"},
    {"bec_scan_history", "Reading the scan history"}, {"bec_logs", "Reading service logs"},
    {"bec_diagnose", "Diagnosing the beamline"}, {"bec_device_diagnose", "Diagnosing the device"},
    {"bec_docs_search", "Searching the docs"}, {"bec_docs_page", "Reading the docs"},
    {"mcp_status", "Checking the MCP server"}, {"bec_run_scan", "Running the scan"},
    {"bec_log_range", "Reading the log"}, {"bec_log_analysis", "Analysing the log"},
    {"bec_code_traceback", "Reading the code behind the traceback"}, {"bec_code_read", "Reading code"},
    {"bec_code_search", "Searching the code"}, {"bec_queue_control", "Controlling the queue"},
    {"bec_service_control", "Controlling the services"}};

// --- the server's JSON, read the way its Python-written results are meant -----------------------

bool given(const QJsonValue &value)
{
    return !value.isNull() && !value.isUndefined();
}

bool truthy(const QJsonValue &value)
{
    switch (value.type()) {
    case QJsonValue::Bool:
        return value.toBool();
    case QJsonValue::Double:
        return value.toDouble() != 0 && !std::isnan(value.toDouble());
    case QJsonValue::String:
        return !value.toString().isEmpty();
    case QJsonValue::Array:
    case QJsonValue::Object:
        return true;
    default:
        return false;
    }
}

// `value`, or `fallback` when it is empty, zero, false or missing
QJsonValue orElse(const QJsonValue &value, const QJsonValue &fallback)
{
    return truthy(value) ? value : fallback;
}

QString number(double value)
{
    if (std::isnan(value))
        return QStringLiteral("NaN");
    if (std::isinf(value))
        return value > 0 ? QStringLiteral("Infinity") : QStringLiteral("-Infinity");
    if (value == 0)
        return QStringLiteral("0");
    const double size = std::abs(value);
    if (value == std::floor(value) && size < 1e21)
        return QString::number(value, 'f', 0);
    return QString::number(value, size < 1e-6 || size >= 1e21 ? 'g' : 'f', QLocale::FloatingPointShortest);
}

QString str(const QJsonValue &value);

QString join(const QJsonArray &list, const QString &separator, const std::function<QString(const QJsonValue &)> &format)
{
    QStringList parts;
    for (const QJsonValue &item : list)
        parts << format(item);
    return parts.join(separator);
}

// A value as text, as the server's own String() would write it
QString str(const QJsonValue &value)
{
    switch (value.type()) {
    case QJsonValue::String:
        return value.toString();
    case QJsonValue::Double:
        return number(value.toDouble());
    case QJsonValue::Bool:
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    case QJsonValue::Null:
        return QStringLiteral("null");
    case QJsonValue::Array:
        return join(value.toArray(), QStringLiteral(","), [](const QJsonValue &item) { return given(item) ? str(item) : QString(); });
    case QJsonValue::Object:
        return QStringLiteral("[object Object]");
    default:
        return QStringLiteral("undefined");
    }
}

double toNumber(const QJsonValue &value)
{
    switch (value.type()) {
    case QJsonValue::Double:
        return value.toDouble();
    case QJsonValue::Bool:
        return value.toBool() ? 1 : 0;
    case QJsonValue::Null:
        return 0;
    case QJsonValue::String: {
        const QString text = value.toString().trimmed();
        if (text.isEmpty())
            return 0;
        bool ok = false;
        const double parsed = text.toDouble(&ok);
        return ok ? parsed : std::nan("");
    }
    default:
        return std::nan("");
    }
}

QString fixed(double value, int decimals)
{
    return QString::number(value, 'f', decimals);
}

// A value as a table cell or a stat shows it
QString text(const QJsonValue &value)
{
    switch (value.type()) {
    case QJsonValue::Null:
    case QJsonValue::Undefined:
        return QStringLiteral("–");
    case QJsonValue::Bool:
        return value.toBool() ? QStringLiteral("yes") : QStringLiteral("no");
    case QJsonValue::Double: {
        const double d = value.toDouble();
        if (d == std::floor(d))
            return number(d);
        // six digits, but never fewer than there are before the point
        const int whole = std::abs(d) < 1 ? 0 : int(std::log10(std::abs(d))) + 1;
        return number(QString::number(d, 'g', std::max(6, whole)).toDouble());
    }
    case QJsonValue::Array: {
        const QString joined = join(value.toArray(), QStringLiteral(", "), text);
        return joined.isEmpty() ? QStringLiteral("–") : joined;
    }
    case QJsonValue::Object:
        return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    default:
        return value.toString();
    }
}

// At most `length` characters of a text, with an ellipsis where the rest was
QString shortened(const QString &text, qsizetype length)
{
    return text.size() > length ? text.left(length).trimmed() + QStringLiteral("…") : text;
}

QString underscoresToSpaces(QString name)
{
    return name.replace(QLatin1Char('_'), QLatin1Char(' '));
}

QJsonObject cell(const QJsonValue &value, const QString &tone = {})
{
    return {{"text", text(value)}, {"tone", tone}};
}

QString duration(const QJsonValue &seconds)
{
    const double s = toNumber(seconds);
    if (!given(seconds) || std::isnan(s))
        return QStringLiteral("–");
    if (s < 1)
        return fixed(s * 1000, 0) + QStringLiteral(" ms");
    if (s < 90)
        return fixed(s, 1) + QStringLiteral(" s");
    if (s < 5400)
        return fixed(s / 60, 0) + QStringLiteral(" min");
    if (s < 172800)
        return fixed(s / 3600, 1) + QStringLiteral(" h");
    return fixed(s / 86400, 1) + QStringLiteral(" d");
}

// A time from the server (ISO 8601, in UTC) on this computer's clock, with the date unless it is
// today; a text that is no time stays as it is.
QString localTime(const QJsonValue &iso)
{
    const QString text = str(orElse(iso, QString()));
    const QDateTime time = QDateTime::fromString(text, Qt::ISODateWithMs).toLocalTime();
    if (!time.isValid())
        return text;
    return time.toString(time.date() == QDate::currentDate() ? QStringLiteral("HH:mm:ss") : QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

// From one time to another, the day named once
QString timeSpan(const QJsonValue &first, const QJsonValue &last)
{
    const QString from = localTime(first);
    const QString to = localTime(last);
    if (to.isEmpty() || to == from)
        return from;
    const bool sameDay = to.size() > 10 && to.left(10) == from.left(10);
    return from + "–" + (sameDay ? to.mid(11) : to);
}

QString toneFor(const QJsonValue &status)
{
    return toneForStatus.value(str(status), QStringLiteral("neutral"));
}

QJsonObject object(const QJsonValue &value)
{
    return value.toObject();
}

QJsonArray array(const QJsonValue &value)
{
    return value.toArray();
}

void append(Card &card, const QString &key, const QJsonValue &item)
{
    QJsonArray list = card.value(key).toArray();
    list.append(item);
    card.insert(key, list);
}

QJsonObject table(const QStringList &columns, const QJsonArray &rows, const QString &note = {})
{
    return {{"columns", QJsonArray::fromStringList(columns)}, {"rows", rows}, {"note", note}};
}

Card emptyCard(const QString &kind, const QString &title, const QString &summary, const QString &tone)
{
    return {{"kind", kind},          {"title", title},       {"summary", summary}, {"tone", tone},
            {"badges", QJsonArray()}, {"stats", QJsonArray()}, {"findings", QJsonArray()},
            {"links", QJsonArray()},  {"lines", QJsonArray()}};
}

// --- the cards ---------------------------------------------------------------------------------

QJsonArray findings(const QJsonObject &answer)
{
    const QJsonArray texts = array(answer.value("findings"));
    const QJsonArray structured = array(object(answer.value("data")).value("findings"));
    QJsonArray list;
    for (qsizetype index = 0; index < texts.size(); ++index) {
        const QJsonObject info = object(structured.at(index));
        const QString raw = str(texts.at(index));
        QString severity = truthy(info.value("severity")) ? str(info.value("severity"))
                                                          : raw.section(QLatin1Char(':'), 0, 0).trimmed().toLower();
        if (!severityTone.contains(severity))
            severity = QStringLiteral("info");
        const qsizetype split = raw.indexOf(QStringLiteral(" Next: "));
        QString body = split == -1 ? raw : raw.left(split);
        QString next = split == -1 ? QString() : raw.mid(split + 7);
        if (next.endsWith(QLatin1Char('.')))
            next.chop(1);
        next = next.trimmed();
        const QString prefix = severity.left(1).toUpper() + severity.mid(1) + QStringLiteral(": ");
        if (body.startsWith(prefix))
            body = body.mid(prefix.size());
        list.append(QJsonObject{{"severity", severity}, {"tone", severityTone.value(severity)},
                                {"text", body.trimmed()}, {"next", next}});
    }
    return list;
}

QString overallTone(const QJsonArray &list, bool ok)
{
    if (!ok)
        return QStringLiteral("error");
    bool warning = false;
    for (const QJsonValue &finding : list) {
        const QString severity = finding.toObject().value("severity").toString();
        if (severity == QStringLiteral("error"))
            return QStringLiteral("error");
        warning = warning || severity == QStringLiteral("warning");
    }
    return warning ? QStringLiteral("warn") : QStringLiteral("ok");
}

// A service's measurement; services publish theirs some time after they start, if at all
QString measured(const QJsonValue &value, int decimals, const QString &unit)
{
    return value.isDouble() ? fixed(value.toDouble(), decimals) + unit : text(QJsonValue());
}

// The Redis connection, and how many services and clients publish through it
void pingCard(Card &card, const QJsonObject &data)
{
    const QJsonObject redis = object(data.value("redis"));
    if (redis.isEmpty())
        return;
    QString badge = "Redis " + str(orElse(redis.value("address"), QString()));
    if (redis.value("round_trip_ms").isDouble())
        badge += " · " + fixed(redis.value("round_trip_ms").toDouble(), 1) + " ms";
    append(card, "badges", QJsonObject{{"text", badge}, {"tone", truthy(redis.value("answered")) ? "ok" : "error"}});
    for (const char *who : {"services", "clients"}) {
        const QJsonValue count = redis.value(who + QStringLiteral("_publishing"));
        if (given(count))
            append(card, "stats", QJsonObject{{"label", who}, {"value", str(count)}});
    }
}

void statusCard(Card &card, const QJsonObject &data)
{
    pingCard(card, data);
    QJsonArray services = array(data.value("core_services"));
    for (const QJsonValue &service : array(data.value("other_services")))
        services.append(service);
    QJsonArray rows;
    for (const QJsonValue &entry : services) {
        const QJsonObject s = entry.toObject();
        rows.append(QJsonArray{cell(s.value("name")), cell(s.value("status"), toneFor(s.value("status"))),
                               cell(measured(s.value("cpu_percent"), 1, " %")), cell(measured(s.value("memory_mb"), 0, " MB")),
                               cell(duration(s.value("uptime_s"))), cell(s.value("bec_lib"))});
    }
    if (!rows.isEmpty())
        card.insert("table", table({"Service", "Status", "CPU", "Memory", "Uptime", "bec_lib"}, rows));
    const QJsonObject clients = object(data.value("clients"));
    if (given(clients.value("count")))
        append(card, "stats", QJsonObject{{"label", "clients"}, {"value", str(clients.value("count"))}});
}

void devicesCard(Card &card, const QJsonObject &data)
{
    const QJsonObject byType = object(data.value("by_type"));
    for (auto it = byType.begin(); it != byType.end(); ++it)
        append(card, "stats", QJsonObject{{"label", underscoresToSpaces(it.key())}, {"value", str(it.value())}});
    QJsonArray rows;
    for (const QJsonValue &entry : array(data.value("devices"))) {
        const QJsonObject d = entry.toObject();
        const bool enabled = truthy(d.value("enabled"));
        rows.append(QJsonArray{cell(d.value("name"), "accent"), cell(d.value("type")), cell(d.value("device_class")),
                               cell(d.value("readout_priority")),
                               cell(enabled ? "enabled" : "disabled", enabled ? "ok" : "warn")});
    }
    QString note;
    const QJsonValue total = data.value("total");
    const QJsonValue returned = data.value("returned");
    if (total.isDouble() && returned.isDouble() && total.toDouble() > returned.toDouble()) {
        const double start = toNumber(orElse(data.value("offset"), 0)) + 1;
        note = QStringLiteral("Showing %1–%2 of %3")
                   .arg(number(start), number(start + returned.toDouble() - 1), number(total.toDouble()));
    }
    card.insert("table", table({"Name", "Type", "Class", "Readout", "State"}, rows, note));
}

void deviceReadCard(Card &card, const QJsonObject &data)
{
    const QString name = str(orElse(data.value("name"), QString()));
    const QString egu = str(orElse(data.value("egu"), QString()));
    const QJsonObject readback = object(data.value("readback"));
    // the unit and the limits are those of the reading named like the device
    const QJsonObject main = object(readback.value(name));
    const QJsonValue value = main.value("value");
    const QJsonObject limits = object(data.value("limits"));
    const QJsonValue low = limits.value("low");
    const QJsonValue high = limits.value("high");
    if (value.isDouble()) {
        QJsonObject gauge{{"label", name},
                          {"value", (text(value) + QLatin1Char(' ') + egu).trimmed()},
                          {"age", truthy(main.value("age_s")) ? "updated " + duration(main.value("age_s")) + " ago" : QString()},
                          {"low", ""}, {"high", ""}, {"fraction", -1}, {"tone", "ok"}};
        if (low.isDouble() && high.isDouble() && high.toDouble() > low.toDouble()) {
            const double fraction = (value.toDouble() - low.toDouble()) / (high.toDouble() - low.toDouble());
            gauge.insert("low", text(low));
            gauge.insert("high", text(high));
            gauge.insert("fraction", std::clamp(fraction, 0.0, 1.0));
            if (fraction <= 0.02 || fraction >= 0.98)
                gauge.insert("tone", "warn");
        }
        card.insert("gauge", gauge);
    }
    QJsonArray rows;
    const auto addSignals = [&](const QJsonObject &signalMap) {
        for (auto it = signalMap.begin(); it != signalMap.end(); ++it) {
            const QJsonObject info = object(it.value());
            rows.append(QJsonArray{cell(it.key()), cell(info.value("value"), it.key() == name ? "accent" : ""),
                                   cell(duration(info.value("age_s")))});
        }
    };
    addSignals(readback);
    addSignals(object(data.value("configuration")));
    if (!rows.isEmpty())
        card.insert("table", table({"Signal", "Value", "Age"}, rows));
    if (given(data.value("enabled"))) {
        const bool enabled = truthy(data.value("enabled"));
        append(card, "badges", QJsonObject{{"text", enabled ? "enabled" : "disabled"}, {"tone", enabled ? "ok" : "warn"}});
    }
    if (truthy(data.value("type")))
        append(card, "badges", QJsonObject{{"text", str(data.value("type"))}, {"tone", "neutral"}});
}

void deviceInfoCard(Card &card, const QJsonObject &data)
{
    QJsonArray rows;
    for (const char *key : {"name", "type", "device_class", "description", "enabled", "readout_priority", "on_failure", "read_only",
                            "software_trigger", "egu", "tags", "hinted_signals", "sub_devices", "device_config"}) {
        const QJsonValue value = data.value(QLatin1String(key));
        if (truthy(value) ? !(value.isArray() && value.toArray().isEmpty()) : value.isBool())
            rows.append(QJsonArray{cell(underscoresToSpaces(QString::fromLatin1(key))), cell(value)});
    }
    if (!rows.isEmpty())
        card.insert("table", table({"Field", "Value"}, rows));
}

// How far the running request is, as far as the server knows
QString progress(const QJsonObject &running)
{
    const QJsonObject done = object(running.value("progress"));
    QStringList parts;
    if (given(done.value("value")) && given(done.value("max_value")))
        parts << text(done.value("value")) + " of " + text(done.value("max_value"));
    if (given(done.value("percent")))
        parts << text(done.value("percent")) + " %";
    const QJsonValue left = running.value("remaining_s_estimate");
    if (left.isDouble())
        parts << "about " + (left.toDouble() < 90 ? number(left.toDouble()) + " s" : duration(left)) + " left";
    return parts.join(" · ");
}

// What runs, what waits behind it in the order it will run, then what finished last
void queueCard(Card &card, const QJsonObject &data)
{
    QJsonArray rows;
    const auto add = [&rows](const QString &queue, const QJsonValue &scan, const QJsonValue &request, const QJsonObject &status,
                             const QString &note) {
        rows.append(QJsonArray{cell(scan), cell(text(request) + (queue == QLatin1String("primary") ? QString() : " (" + queue + ")")),
                               status, cell(note)});
    };
    const QJsonObject running = object(data.value("running"));
    const QJsonObject queues = object(data.value("queues"));
    int unlisted = 0;
    for (auto it = queues.begin(); it != queues.end(); ++it) {
        const QJsonObject queue = object(it.value());
        const QJsonArray items = array(queue.value("items"));
        const int size = queue.value("size").toInt();
        const bool active = running.value("queue") == it.key();
        const bool locked = !array(queue.value("locks")).isEmpty();
        append(card, "badges", QJsonObject{{"text", it.key() + ": " + str(queue.value("status")) + (locked ? ", locked" : "")},
                                           {"tone", locked ? "warn" : toneFor(queue.value("status"))}});
        append(card, "stats", QJsonObject{{"label", it.key() + " waiting"}, {"value", QString::number(active ? size - 1 : size)}});
        unlisted += size - int(items.size());
        for (qsizetype index = 0; index < items.size(); ++index) {
            const QJsonObject item = items.at(index).toObject();
            const QJsonArray locks = array(item.value("waiting_for_device_locks"));
            unlisted += item.value("more_requests").toInt();
            for (const QJsonValue &entry : array(item.value("requests"))) {
                const QJsonObject request = entry.toObject();
                // only a queue's first item runs, and one request of it at a time
                const bool runs = active && index == 0 && request.value("scan_number") == running.value("scan_number");
                QString note = runs ? progress(running) : QString();
                if (note.isEmpty())
                    note = str(orElse(request.value("args"), QString()));
                if (!locks.isEmpty())
                    note += (note.isEmpty() ? "waits for " : " · waits for ") + text(locks);
                add(it.key(), request.value("scan_number"), request.value("request"),
                    cell(item.value("status"), toneFor(item.value("status"))), note);
            }
        }
    }
    for (const QJsonValue &entry : array(data.value("history"))) {
        const QJsonObject item = entry.toObject();
        QStringList notes;
        if (truthy(item.value("reason")))
            notes << str(item.value("reason"));
        // BEC records a plain move as COMPLETED whatever became of its motors
        const QJsonObject failed = object(item.value("failed_devices"));
        for (auto it = failed.begin(); it != failed.end(); ++it)
            notes << it.key() + ": " + str(it.value());
        QString tone = toneFor(item.value("status"));
        if (!failed.isEmpty() && tone == QStringLiteral("ok"))
            tone = QStringLiteral("warn");
        add(str(item.value("queue")), item.value("scan_numbers"), item.value("requests"), cell(item.value("status"), tone),
            notes.join(" · "));
    }
    if (!rows.isEmpty())
        card.insert("table", table({"Scan #", "Request", "Status", "Note"}, rows,
                                   unlisted > 0 ? QStringLiteral("%1 more waiting").arg(unlisted) : QString()));
}

void historyCard(Card &card, const QJsonObject &data)
{
    QJsonArray rows;
    for (const QJsonValue &entry : array(data.value("scans"))) {
        const QJsonObject scan = entry.toObject();
        rows.append(QJsonArray{cell(scan.value("scan_number"), "accent"), cell(scan.value("scan_name")),
                               cell(scan.value("status"), toneFor(scan.value("status"))),
                               cell(duration(scan.value("duration_s"))), cell(scan.value("num_points")),
                               cell(localTime(scan.value("start_time")))});
    }
    card.insert("table", table({"#", "Scan", "Status", "Duration", "Points", "Started"}, rows));
}

void scansCard(Card &card, const QJsonObject &data)
{
    QJsonArray rows;
    for (const QJsonValue &entry : array(data.value("scans"))) {
        const QJsonObject scan = entry.toObject();
        rows.append(QJsonArray{cell(scan.value("name"), "accent"), cell(scan.value("description"))});
    }
    card.insert("table", table({"Scan", "Description"}, rows));
}

void scanHelpCard(Card &card, const QJsonObject &data)
{
    if (truthy(data.value("name")))
        card.insert("title", "Scan · " + str(data.value("name")));
    QJsonArray rows;
    for (const QJsonValue &entry : array(data.value("arguments"))) {
        const QJsonObject arg = entry.toObject();
        QStringList extra;
        if (arg.contains("default"))
            extra << "default " + text(arg.value("default"));
        if (truthy(arg.value("units")))
            extra << str(arg.value("units"));
        if (truthy(arg.value("constraint")))
            extra << str(arg.value("constraint"));
        QString detail = str(orElse(arg.value("description"), QString()));
        if (detail.endsWith(QLatin1Char('.')))
            detail.chop(1);
        QStringList details;
        for (const QString &part : {detail, extra.join(", ")}) {
            if (!part.isEmpty())
                details << part;
        }
        const bool required = truthy(arg.value("required"));
        rows.append(QJsonArray{cell(arg.value("name"), required ? "accent" : ""), cell(arg.value("type")),
                               cell(required ? "required" : "optional", required ? "info" : ""), cell(details.join(" · "))});
    }
    card.insert("table", table({"Argument", "Type", "", "Details"}, rows));
    if (truthy(data.value("example")))
        card.insert("code", QJsonObject{{"label", "Example call"}, {"text", str(data.value("example"))}});
    if (truthy(data.value("repeat")))
        append(card, "badges", QJsonObject{{"text", str(data.value("repeat"))}, {"tone", "neutral"}});
}

void logsCard(Card &card, const QJsonObject &data)
{
    const QJsonObject levels = object(data.value("levels"));
    for (auto it = levels.begin(); it != levels.end(); ++it)
        append(card, "stats", QJsonObject{{"label", it.key().toLower()}, {"value", str(it.value())}, {"tone", levelTone.value(it.key())}});
    // the alarms in the data are findings too
    for (const QJsonValue &record : array(data.value("entries"))) {
        const QJsonObject entry = record.toObject();
        const double count = toNumber(orElse(entry.value("count"), 1));
        const QString repeat = count > 1 ? QStringLiteral(" ×") + str(entry.value("count")) : QString();
        append(card, "lines", QJsonObject{
            {"text", shortened(str(orElse(entry.value("message"), QString())), 400)},
            {"tone", levelTone.value(str(entry.value("level")), QStringLiteral("neutral"))},
            {"meta", str(orElse(entry.value("service"), QString())) + " · " + str(orElse(entry.value("level"), QString())) + repeat
                         + " · " + localTime(entry.value("last"))}});
    }
}

void diagnoseCard(Card &card, const QJsonObject &data)
{
    if (data.value("services").isObject()) {
        const QJsonObject services = data.value("services").toObject();
        if (!services.isEmpty()) {
            qsizetype up = 0;
            for (const QJsonValue &status : services) {
                const QString tone = toneFor(status);
                up += tone == QStringLiteral("ok") || tone == QStringLiteral("info") ? 1 : 0;
            }
            append(card, "stats", QJsonObject{{"label", "services up"}, {"value", QStringLiteral("%1/%2").arg(up).arg(services.size())},
                                              {"tone", up == services.size() ? "ok" : "warn"}});
        }
    }
    const QJsonObject devices = object(data.value("devices"));
    if (devices.contains("configured")) {
        append(card, "stats", QJsonObject{{"label", "devices"}, {"value", str(devices.value("configured"))}});
        if (truthy(devices.value("disabled")))
            append(card, "stats", QJsonObject{{"label", "disabled"}, {"value", str(devices.value("disabled"))}, {"tone", "warn"}});
    }
    const QJsonObject queues = object(data.value("queues"));
    for (auto it = queues.begin(); it != queues.end(); ++it) {
        const QJsonValue status = object(it.value()).value("status");
        append(card, "stats", QJsonObject{{"label", it.key() + " queue"}, {"value", str(orElse(status, QString()))}, {"tone", toneFor(status)}});
    }
    if (given(data.value("readback"))) {
        const QJsonArray limits = array(data.value("limits"));
        QJsonObject reading{{"value", data.value("readback")}};
        if (!data.value("readback_age_s").isUndefined())
            reading.insert("age_s", data.value("readback_age_s"));
        QJsonObject device{{"name", data.value("device")},
                           {"readback", QJsonObject{{str(data.value("device")), reading}}},
                           {"limits", QJsonObject{{"low", limits.at(0)}, {"high", limits.at(1)}}},
                           {"enabled", data.value("enabled")}};
        deviceReadCard(card, device);
        card.remove("table");
    }
}

void docsCard(Card &card, const QJsonObject &data)
{
    for (const QJsonValue &entry : array(data.value("results"))) {
        const QJsonObject result = entry.toObject();
        append(card, "links", QJsonObject{
            {"title", str(orElse(result.value("title"), orElse(result.value("path"), QString())))},
            {"subtitle", str(orElse(result.value("heading"), QString()))},
            {"url", str(orElse(result.value("url"), QString()))},
            {"snippet", shortened(str(orElse(result.value("snippet"), QString())), 240)}});
    }
}

void statesCard(Card &card, const QJsonObject &data)
{
    const QJsonObject interlock = object(data.value("interlock"));
    if (!interlock.isEmpty()) {
        const bool enabled = truthy(interlock.value("enabled"));
        const bool tripped = enabled && !array(interlock.value("tripped_by")).isEmpty();
        append(card, "badges", QJsonObject{{"text", tripped ? "interlock tripped" : enabled ? "interlock on" : "interlock off"},
                                           {"tone", tripped ? "error" : enabled ? "info" : "neutral"}});
        if (truthy(interlock.value("primary_queue_locked")))
            append(card, "badges", QJsonObject{{"text", "queue locked"}, {"tone", "warn"}});
    }
    QJsonArray rows;
    for (const QJsonValue &entry : array(data.value("states"))) {
        const QJsonObject state = entry.toObject();
        rows.append(QJsonArray{cell(state.value("name")), cell(state.value("status"), toneFor(state.value("status"))),
                               cell(state.value("label")), cell(duration(state.value("age_s")))});
    }
    if (!rows.isEmpty())
        card.insert("table", table({"State", "Status", "Details", "Age"}, rows));
}

QString where(const QJsonObject &origin)
{
    return str(orElse(origin.value("path"), origin.value("file"))) + ":" + str(origin.value("line")) + " ("
        + str(origin.value("function")) + ")";
}

QJsonObject logLine(const QJsonValue &entry)
{
    const QJsonObject record = entry.toObject();
    const QJsonValue tb = record.value("traceback");
    const QString level = str(orElse(record.value("level"), QString()));
    QJsonObject line{{"time", localTime(record.value("time"))},
                     {"service", str(orElse(record.value("service"), QString()))},
                     {"level", level},
                     {"tone", levelTone.value(level.toUpper(), QStringLiteral("neutral"))},
                     {"message", str(orElse(record.value("message"), QString()))}};
    if (record.value("id").isDouble())
        line.insert("id", record.value("id"));
    if (truthy(record.value("source")))
        line.insert("source", str(record.value("source")));
    if (truthy(tb)) {
        const QJsonObject traceback = tb.toObject();
        const QJsonValue origin = traceback.value("origin");
        line.insert("traceback", QJsonObject{
            {"exception", str(orElse(traceback.value("root_cause"), orElse(traceback.value("exception"), QString())))},
            {"origin", truthy(origin) ? where(origin.toObject()) : QString()}});
    }
    return line;
}

QJsonObject incident(const QJsonValue &entry)
{
    const QJsonObject raw = entry.toObject();
    const QJsonValue tb = raw.value("traceback");
    const QJsonObject traceback = tb.toObject();
    const QJsonValue origin = traceback.value("origin");
    const QJsonValue scan = raw.value("scan");
    const QJsonArray ids = array(raw.value("ids"));
    const QString severity = str(raw.value("severity"));
    QString scanText;
    if (truthy(scan)) {
        QStringList parts;
        const QJsonObject s = scan.toObject();
        if (truthy(s.value("name")))
            parts << str(s.value("name"));
        if (s.contains("scan_number"))
            parts << "#" + str(s.value("scan_number"));
        scanText = parts.join(" ");
    }
    QJsonArray context;
    for (const QJsonValue &record : array(raw.value("before")))
        context.append(logLine(record));
    for (const QJsonValue &record : array(raw.value("after")))
        context.append(logLine(record));
    const QString message = str(orElse(raw.value("message"), QString()));
    // names the failure while the log moves on: the records of a repeating one, and the numbers in
    // its message, change
    static const QRegularExpression numbers(QStringLiteral("(?<!\\w)[-+]?(?:0x)?[\\da-f.-]*\\d[\\da-f.-]*(?!\\w)"),
                                            QRegularExpression::CaseInsensitiveOption);
    const QStringList key{str(raw.value("kind")), str(raw.value("title")), truthy(origin) ? where(origin.toObject()) : QString(),
                          QString(message).replace(numbers, QStringLiteral("#"))};
    QJsonObject item{
        {"key", key.join(QLatin1Char('\n'))},
        {"ref", str(orElse(raw.value("ref"), QString()))},
        {"title", str(orElse(raw.value("title"), QString()))},
        {"kind", str(orElse(raw.value("kind"), QString()))},
        {"tone", severityTone.value(severity, severity == QStringLiteral("critical") ? "error" : "neutral")},
        {"count", toNumber(orElse(raw.value("count"), 1))},
        {"when", timeSpan(raw.value("first"), raw.value("last"))},
        {"services", orElse(raw.value("services"), QJsonArray())},
        {"devices", orElse(raw.value("devices"), QJsonArray())},
        {"scan", scanText},
        {"related", orElse(raw.value("related"), QJsonArray())},
        {"message", message},
        {"likelyCause", str(orElse(raw.value("likely_cause"), QString()))},
        {"suggestion", str(orElse(raw.value("suggestion"), QString()))},
        {"rootCause", truthy(tb) ? str(orElse(traceback.value("root_cause"), QString())) : QString()},
        {"context", context}};
    if (truthy(origin))
        item.insert("origin", QJsonObject{{"where", where(origin.toObject())},
                                          {"code", str(orElse(origin.toObject().value("code"), QString()))}});
    if (raw.value("first_id").isDouble())
        item.insert("firstId", raw.value("first_id"));
    if (raw.value("last_id").isDouble())
        item.insert("lastId", raw.value("last_id"));
    if (truthy(tb))
        item.insert("tracebackRecord", ids.isEmpty() ? raw.value("last_id") : ids.last());
    return item;
}

void logAnalysisCard(Card &card, const QJsonObject &data)
{
    const QJsonObject cache = object(data.value("cache"));
    if (!data.value("incidents_found").isUndefined())
        append(card, "stats", QJsonObject{{"label", "incidents"}, {"value", str(data.value("incidents_found"))},
                                          {"tone", truthy(data.value("incidents_found")) ? "warn" : "ok"}});
    if (!cache.value("records").isUndefined())
        append(card, "stats", QJsonObject{{"label", "records cached"},
                                          {"value", str(cache.value("records"))
                                                        + (truthy(cache.value("capacity")) ? " / " + str(cache.value("capacity")) : QString())}});
    if (!data.contains("incidents"))
        return;
    QJsonArray incidents;
    for (const QJsonValue &raw : array(data.value("incidents")))
        incidents.append(incident(raw));
    card.insert("incidents", incidents);
}

void logRangeCard(Card &card, const QJsonObject &data)
{
    QJsonArray records;
    for (const QJsonValue &record : array(data.value("records")))
        records.append(logLine(record));
    card.insert("records", records);
    const QJsonObject selection = object(data.value("selection"));
    if (!selection.value("first_id").isUndefined())
        append(card, "badges", QJsonObject{{"text", "records " + str(selection.value("first_id")) + "–" + str(selection.value("last_id"))},
                                           {"tone", "neutral"}});
}

void codeTracebackCard(Card &card, const QJsonObject &data)
{
    QJsonArray exceptions;
    for (const QJsonValue &entry : array(data.value("exceptions"))) {
        const QJsonObject e = entry.toObject();
        exceptions.append(QJsonObject{{"text", str(orElse(e.value("exception"), QString()))},
                                      {"relation", str(orElse(e.value("relation"), QString()))}});
    }
    card.insert("exceptions", exceptions);
    QJsonArray frames;
    for (const QJsonValue &entry : array(data.value("frames"))) {
        const QJsonObject frame = entry.toObject();
        frames.append(QJsonObject{{"index", toNumber(orElse(frame.value("frame"), 0))},
                                  {"where", str(frame.value("file")) + ":" + str(frame.value("line"))},
                                  {"function", str(orElse(frame.value("in"), orElse(frame.value("function"), QString())))},
                                  {"code", str(orElse(frame.value("code"), QString()))},
                                  {"underRoots", frame.value("under_roots") != QJsonValue(false)},
                                  {"sourceCheck", str(orElse(frame.value("source_check"), QString()))},
                                  {"exceptionIndex", toNumber(orElse(frame.value("exception_index"), 0))}});
    }
    card.insert("frames", frames);
    const QJsonObject record = object(data.value("record"));
    if (truthy(record.value("service")))
        append(card, "badges", QJsonObject{{"text", str(record.value("service")) + " · record " + str(record.value("id"))},
                                           {"tone", "neutral"}});
}

void codeReadCard(Card &card, const QJsonObject &data)
{
    const QJsonArray range = array(data.value("range"));
    QStringList parts;
    for (const QJsonValue &part : {data.value("file"), object(data.value("symbol")).value("name")}) {
        if (truthy(part))
            parts << str(part);
    }
    if (range.size() == 2)
        parts << "lines " + str(range.at(0)) + "–" + str(range.at(1));
    if (truthy(data.value("code")))
        card.insert("code", QJsonObject{{"label", parts.join(" · ")}, {"text", str(data.value("code"))}});
}

void codeSearchCard(Card &card, const QJsonObject &data)
{
    QJsonArray rows;
    for (const QJsonValue &entry : array(data.value("matches"))) {
        const QJsonObject m = entry.toObject();
        rows.append(QJsonArray{cell(str(m.value("file")) + ":" + str(m.value("line")), "accent"),
                               cell(orElse(m.value("in"), QString())), cell(m.value("text"))});
    }
    card.insert("table", table({"Where", "In", "Line"}, rows));
}

using Builder = void (*)(Card &, const QJsonObject &);
const QHash<QString, Builder> builders{
    {"bec_log_analysis", logAnalysisCard}, {"bec_log_range", logRangeCard}, {"bec_code_traceback", codeTracebackCard},
    {"bec_code_read", codeReadCard}, {"bec_code_search", codeSearchCard}, {"bec_status", statusCard},
    {"bec_ping", pingCard}, {"bec_devices", devicesCard}, {"bec_device_info", deviceInfoCard},
    {"bec_device_read", deviceReadCard}, {"bec_queue", queueCard}, {"bec_scan_history", historyCard},
    {"bec_scans", scansCard}, {"bec_scan_help", scanHelpCard}, {"bec_logs", logsCard},
    {"bec_diagnose", diagnoseCard}, {"bec_device_diagnose", diagnoseCard}, {"bec_docs_search", docsCard},
    {"bec_beamline_states", statesCard}};

// --- scan calls ----------------------------------------------------------------------------------

// a string as Python writes it: what does not print, such as a line break or a character that turns
// the reading direction, shows as its escape
QString pyString(const QString &text)
{
    QString out;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar unit = text.at(i);
        char32_t code = unit.unicode();
        if (unit.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate())
            code = QChar::surrogateToUcs4(unit, text.at(++i));
        if (code == U'\\' || code == U'\'')
            out += QLatin1Char('\\') + QChar(char16_t(code));
        else if (code == U'\n')
            out += QStringLiteral("\\n");
        else if (code == U'\r')
            out += QStringLiteral("\\r");
        else if (code == U'\t')
            out += QStringLiteral("\\t");
        else if (QChar::isPrint(code) && (code == U' ' || !QChar::isSpace(code)))
            out += QString::fromUcs4(&code, 1);
        else if (code < 0x100)
            out += QStringLiteral("\\x%1").arg(uint(code), 2, 16, QLatin1Char('0'));
        else if (code < 0x10000)
            out += QStringLiteral("\\u%1").arg(uint(code), 4, 16, QLatin1Char('0'));
        else
            out += QStringLiteral("\\U%1").arg(uint(code), 8, 16, QLatin1Char('0'));
    }
    return "'" + out + "'";
}

QString pyRepr(const QJsonValue &value, const QStringList &devices)
{
    switch (value.type()) {
    case QJsonValue::String:
        return devices.contains(value.toString()) ? "dev." + value.toString() : pyString(value.toString());
    case QJsonValue::Null:
    case QJsonValue::Undefined:
        return QStringLiteral("None");
    case QJsonValue::Bool:
        return value.toBool() ? QStringLiteral("True") : QStringLiteral("False");
    case QJsonValue::Double:
        return number(value.toDouble());
    case QJsonValue::Array:
        return "[" + join(value.toArray(), ", ", [&](const QJsonValue &item) { return pyRepr(item, devices); }) + "]";
    case QJsonValue::Object: {
        QStringList entries;
        const QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it)
            entries << pyString(it.key()) + ": " + pyRepr(it.value(), {});
        return "{" + entries.join(", ") + "}";
    }
    }
    return {};
}

// the value itself, or the JSON a string holds
QJsonValue parseMaybeJson(const QJsonValue &value)
{
    if (!value.isString())
        return value;
    const QJsonDocument document = QJsonDocument::fromJson(value.toString().toUtf8());
    if (document.isArray())
        return document.array();
    if (document.isObject())
        return document.object();
    return value;
}

QJsonValue fromVariant(const QVariant &value)
{
    if (value.metaType() == QMetaType::fromType<QJSValue>())
        return QJsonValue::fromVariant(value.value<QJSValue>().toVariant());
    return QJsonValue::fromVariant(value);
}

} // namespace

namespace BecCards {

QJsonObject parseToolResult(const QJsonValue &output)
{
    QJsonValue value = output;
    if (value.isString()) {
        const QString trimmed = value.toString().trimmed();
        if (!trimmed.startsWith(QLatin1Char('{')))
            return {};
        value = QJsonDocument::fromJson(trimmed.toUtf8()).object();
    }
    const QJsonObject result = value.toObject();
    return result.value("summary").isString() ? result : QJsonObject();
}

QString unreachable(const QJsonObject &result)
{
    for (const QJsonValue &finding : array(object(result.value("data")).value("findings"))) {
        if (finding.toObject().value("code") == QLatin1String("bec_unreachable"))
            return str(result.value("summary"));
    }
    return {};
}

QJsonObject buildCard(const QString &tool, const QJsonObject &answer)
{
    const QJsonArray list = findings(answer);
    const QJsonValue ok = answer.value("ok");
    Card card = emptyCard(tool, titles.value(tool, underscoresToSpaces(tool)), str(orElse(answer.value("summary"), QString())),
                          overallTone(list, ok.isUndefined() || truthy(ok)));
    card.insert("findings", list);
    // a shape this version does not know shows only the summary and findings
    if (const Builder builder = builders.value(tool); builder && answer.value("data").isObject())
        builder(card, answer.value("data").toObject());
    if (truthy(answer.value("truncated")))
        append(card, "badges", QJsonObject{{"text", "truncated"}, {"tone", "warn"}});
    return card;
}

QJsonObject scanResultCard(const QJsonObject &result, const QString &callText)
{
    // What became of a scan the server took, by the status it reports
    struct Outcome
    {
        QString tone;
        QString text;
    };
    static const QHash<QString, Outcome> outcomes{
        {"queued", {"ok", "is in the queue."}},
        {"running", {"ok", "is running."}},
        {"completed", {"ok", "is finished."}},
        {"aborted", {"error", "was aborted."}},
        {"alarm", {"error", "raised an alarm."}},
        {"timeout", {"warn", "had not finished when the tool stopped waiting; it may still be running."}},
        {"never_queued", {"error", "was accepted but never reached the queue."}},
        {"undecided", {"warn", "was submitted, but the scan server has not answered yet."}}};

    QString tone;
    QString summary;
    const bool submitted = truthy(result.value("submitted"));
    const bool rejected = result.value("accepted") == QJsonValue(false);
    if (submitted && !rejected) {
        const QJsonValue number = result.value("scan_number");
        const QString scan = given(number) ? "Scan #" + str(number) : QStringLiteral("The scan");
        const QString status = str(orElse(result.value("status"), QStringLiteral("queued")));
        const Outcome outcome = outcomes.value(status, {"neutral", "was submitted; its status is " + status + "."});
        tone = outcome.tone;
        summary = scan + " " + outcome.text;
        if (truthy(result.value("reason")))
            summary += " Reason: " + str(result.value("reason")) + ".";
        if (truthy(result.value("error")))
            summary += " " + str(result.value("error"));
    } else if (submitted) {
        tone = QStringLiteral("error");
        summary = ("The scan server rejected the scan: " + str(orElse(result.value("guard_message"), QString()))).trimmed();
    } else {
        tone = QStringLiteral("error");
        summary = str(orElse(result.value("error"), orElse(result.value("summary"), QStringLiteral("The scan was not submitted."))));
    }
    Card card = emptyCard("bec_run_scan", "Scan", summary, tone);
    if (!callText.isEmpty())
        card.insert("code", QJsonObject{{"label", "Call"}, {"text", callText}});
    for (const char *key : {"scan_number", "scan_id", "request_id"}) {
        const QJsonValue value = result.value(QLatin1String(key));
        if (given(value))
            append(card, "stats", QJsonObject{{"label", underscoresToSpaces(QString::fromLatin1(key))}, {"value", shortened(str(value), 13)}});
    }
    for (const QJsonValue &entry : array(result.value("alarms"))) {
        const QJsonObject alarm = entry.toObject();
        const QString device = truthy(alarm.value("device")) ? text(alarm.value("device")) + ": " : QString();
        append(card, "findings", QJsonObject{{"severity", "error"}, {"tone", "error"}, {"next", ""},
                                             {"text", device + str(orElse(alarm.value("message"), alarm.value("exception_type")))}});
    }
    if (truthy(result.value("file_path")))
        append(card, "lines", QJsonObject{{"text", str(result.value("file_path"))}, {"tone", "neutral"}, {"meta", "data file"}});
    return card;
}

QJsonObject stoppable(const QJsonObject &result)
{
    const QJsonObject data = object(result.value("data"));
    const QJsonObject running = object(data.value("running"));
    const QJsonObject first = object(array(object(object(data.value("queues")).value("primary")).value("items")).first());
    const QString id = first.value("queue_id").toString();
    if (id.isEmpty() || running.value("queue") != QLatin1String("primary"))
        return {};
    QString name = str(orElse(running.value("request"), "request"));
    if (truthy(running.value("scan_number")))
        name += " #" + str(running.value("scan_number"));
    return {{"id", id}, {"name", name}};
}

QString queueControlNotice(const QString &action, const QJsonObject &result)
{
    // the tool answers {error}, or like the other tools with {ok, summary}
    const bool refused = truthy(result.value("error")) || result.value("ok") == QJsonValue(false);
    if (!refused)
        return QStringLiteral("Sent “%1” to the queue.").arg(action);
    const QString why = str(orElse(result.value("error"), orElse(result.value("summary"), QStringLiteral("no reason given"))));
    return "The queue did not take “" + action + "”: " + why;
}

QString title(const QString &tool)
{
    return titles.value(tool);
}

QString activity(const QString &tool)
{
    return activities.value(tool);
}

QJsonObject toolView(const QString &tool, const QString &status, const QJsonValue &input, const QJsonValue &output)
{
    QJsonObject view;
    const auto label = [&view](const QString &text) {
        if (!text.isEmpty())
            view.insert("label", text);
    };
    if (status == QStringLiteral("pending") || status == QStringLiteral("running")) {
        label(activity(tool).isEmpty() ? title(tool) : activity(tool));
        return view;
    }
    label(title(tool));
    if (status == QStringLiteral("error"))
        return view;
    const QJsonObject result = parseToolResult(output);
    if (tool == QStringLiteral("bec_run_scan")) {
        const QString callText = formatScanCall(input.toObject());
        // the submission's outcome: in a tool_result()'s data, or the output itself
        QJsonObject raw = object(result.value("data"));
        if (!raw.contains("submitted"))
            raw = output.isString() ? QJsonDocument::fromJson(output.toString().toUtf8()).object() : object(output);
        if (raw.isEmpty()) {
            if (!callText.isEmpty())
                view.insert("summary", callText);
            return view;
        }
        QJsonObject scan = scanResultCard(raw, callText);
        QJsonArray found = findings(result);
        for (const QJsonValue &alarm : array(scan.value("findings")))
            found.append(alarm);
        scan.insert("findings", found);
        view.insert("summary", scan.value("summary"));
        view.insert("tone", scan.value("tone"));
        view.insert("card", scan);
        return view;
    }
    if (result.isEmpty())
        return view;
    // tools the cards do not know still share the result shape: summary and findings show
    const QJsonObject card = buildCard(tool, result);
    view.insert("summary", card.value("summary"));
    view.insert("tone", card.value("tone"));
    view.insert("card", card);
    return view;
}

QString formatScanCall(const QJsonObject &input)
{
    static const QRegularExpression pythonName(QStringLiteral("\\A[A-Za-z_][A-Za-z0-9_]*\\z"));
    static const QStringList known{"scan", "scan_name", "args", "kwargs", "wait", "timeout"};
    for (const QString &key : input.keys()) {
        if (!known.contains(key))
            return {};
    }
    const QString name = input.value(input.contains("scan_name") ? "scan_name" : "scan").toString();
    const QJsonValue args = parseMaybeJson(input.value("args"));
    const QJsonValue kwargs = parseMaybeJson(input.value("kwargs"));
    if ((input.contains("scan") && input.contains("scan_name")) || !pythonName.match(name).hasMatch()
        || !(args.isArray() || args.isNull() || args.isUndefined())
        || !(kwargs.isObject() || kwargs.isNull() || kwargs.isUndefined()))
        return {};
    QStringList devices;
    for (const QJsonValue &arg : args.toArray()) {
        if (arg.isString() && pythonName.match(arg.toString()).hasMatch())
            devices << arg.toString();
    }
    QStringList parts;
    for (const QJsonValue &arg : args.toArray())
        parts << pyRepr(arg, devices);
    QJsonObject unnamed;
    const QJsonObject keywords = kwargs.toObject();
    for (auto it = keywords.begin(); it != keywords.end(); ++it) {
        if (pythonName.match(it.key()).hasMatch())
            parts << it.key() + "=" + pyRepr(it.value(), {});
        else
            unnamed.insert(it.key(), it.value());
    }
    if (!unnamed.isEmpty())
        parts << "**" + pyRepr(unnamed, {});
    // how the tool waits for the scan is no argument of the scan
    QStringList waiting;
    for (const QString &key : {QStringLiteral("wait"), QStringLiteral("timeout")}) {
        if (input.contains(key))
            waiting << key + "=" + pyRepr(input.value(key), {});
    }
    return "scans." + name + "(" + parts.join(", ") + ")" + (waiting.isEmpty() ? QString() : "  # " + waiting.join(", "));
}

} // namespace BecCards

QVariant BecCardsQml::parseToolResult(const QVariant &output) const
{
    const QJsonObject result = BecCards::parseToolResult(fromVariant(output));
    return result.isEmpty() ? QVariant() : QVariant(result.toVariantMap());
}

QVariantMap BecCardsQml::buildCard(const QString &tool, const QVariant &answer) const
{
    return BecCards::buildCard(tool, fromVariant(answer).toObject()).toVariantMap();
}

QVariantMap BecCardsQml::scanResultCard(const QVariant &result, const QString &callText) const
{
    return BecCards::scanResultCard(fromVariant(result).toObject(), callText).toVariantMap();
}

QVariantMap BecCardsQml::stoppable(const QVariant &result) const
{
    return BecCards::stoppable(fromVariant(result).toObject()).toVariantMap();
}

QVariant BecCardsQml::title(const QString &tool) const
{
    const QString text = BecCards::title(tool);
    return text.isEmpty() ? QVariant() : QVariant(text);
}

QVariant BecCardsQml::activity(const QString &tool) const
{
    const QString text = BecCards::activity(tool);
    return text.isEmpty() ? QVariant() : QVariant(text);
}

QString BecCardsQml::formatScanCall(const QVariant &input) const
{
    return BecCards::formatScanCall(fromVariant(input).toObject());
}

QVariantMap BecCardsQml::toolView(const QString &tool, const QString &status, const QVariant &input, const QVariant &output) const
{
    return BecCards::toolView(tool, status, fromVariant(input), fromVariant(output)).toVariantMap();
}
