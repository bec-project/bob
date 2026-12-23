#include "turns.h"

#include <QHash>
#include <cmath>

namespace {

double number(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toDouble();
}

QJsonObject object(const QJsonObject &parent, const char *key)
{
    return parent.value(QLatin1String(key)).toObject();
}

QString fixed(double value, int decimals)
{
    return QString::number(value, 'f', decimals);
}

// When a step ended, or last did something: one that runs, or that broke off with its server, has
// no time of its end.
double endOf(const MessageEntry &step)
{
    const QJsonObject time = object(step.info, "time");
    double end = number(time, "completed");
    if (end > 0)
        return end;
    end = number(time, "created");
    for (const QJsonObject &part : step.parts) {
        for (const QJsonObject &at : {object(part, "time"), object(object(part, "state"), "time")})
            end = qMax(end, qMax(number(at, "start"), number(at, "end")));
    }
    return end;
}

}  // namespace

Tokens &Tokens::operator+=(const Tokens &other)
{
    input += other.input;
    output += other.output;
    reasoning += other.reasoning;
    cacheRead += other.cacheRead;
    cacheWrite += other.cacheWrite;
    return *this;
}

Tokens messageTokens(const QJsonObject &info)
{
    const QJsonObject tokens = object(info, "tokens");
    const QJsonObject cache = object(tokens, "cache");
    return {number(tokens, "input"), number(tokens, "output"), number(tokens, "reasoning"), number(cache, "read"),
            number(cache, "write")};
}

QList<Turn> groupTurns(const QList<MessageEntry> &entries)
{
    QList<Turn> turns;
    QHash<QString, int> byUser;
    for (int i = 0; i < entries.size(); ++i) {
        const MessageEntry &entry = entries[i];
        const QString role = entry.role();
        if (role == QStringLiteral("user")) {
            byUser.insert(entry.id(), int(turns.size()));
            turns.append({entry.id(), i, {}});
        } else if (role == QStringLiteral("assistant")) {
            const QString parent = entry.info.value(QStringLiteral("parentID")).toString();
            const int owner = byUser.value(parent, int(turns.size()) - 1);
            if (owner >= 0)
                turns[owner].steps.append(i);
            else
                turns.append({entry.id(), -1, {i}});
        }
    }
    return turns;
}

int liveTurn(const QList<MessageEntry> &entries, const QList<Turn> &turns)
{
    const int last = int(turns.size()) - 1;
    for (int t = last; t >= 0; --t) {
        if (!turns[t].steps.isEmpty())
            return isOver(entries[turns[t].steps.last()].info) ? last : t;
    }
    return last;
}

TurnStats turnStats(const QList<MessageEntry> &entries, const Turn &turn)
{
    TurnStats stats;
    for (int index : turn.steps) {
        const MessageEntry &step = entries[index];
        stats.tokens += messageTokens(step.info);
        stats.cost += number(step.info, "cost");
        for (const QJsonObject &part : step.parts) {
            if (part.value(QStringLiteral("type")).toString() == QStringLiteral("tool"))
                ++stats.toolCalls;
        }
        stats.endMs = qMax(stats.endMs, endOf(step));
    }
    const QJsonObject *last = turn.steps.isEmpty() ? nullptr : &entries[turn.steps.last()].info;
    const QJsonObject *user = turn.user >= 0 ? &entries[turn.user].info : nullptr;
    if (user)
        stats.startMs = number(object(*user, "time"), "created");
    else if (!turn.steps.isEmpty())
        stats.startMs = number(object(entries[turn.steps.first()].info, "time"), "created");
    stats.endMs = qMax(stats.startMs, stats.endMs);
    stats.elapsedMs = stats.endMs - stats.startMs;
    // A step reports its tokens when it finishes, so the context is the last step that has some.
    for (auto it = turn.steps.crbegin(); it != turn.steps.crend(); ++it) {
        const Tokens tokens = messageTokens(entries[*it].info);
        if (tokens.input > 0) {
            stats.contextTokens = tokens.input + tokens.cacheRead;
            break;
        }
    }
    const QJsonObject userModel = user ? object(*user, "model") : QJsonObject();
    auto pick = [&](const char *stepKey, const char *userKey) {
        const QString fromStep = last ? last->value(QLatin1String(stepKey)).toString() : QString();
        return fromStep.isEmpty() ? userModel.value(QLatin1String(userKey)).toString() : fromStep;
    };
    stats.modelID = pick("modelID", "modelID");
    stats.providerID = pick("providerID", "providerID");
    stats.variant = pick("variant", "variant");
    return stats;
}

// Both round first and choose the unit then: 119.6 s is 2 min 0 s, not 1 min 60 s.
QString formatTokens(double value)
{
    if (value < 1000)
        return QString::number(qint64(value));
    if (value < 9950)
        return fixed(value / 1000, 1) + QLatin1Char('k');
    if (value < 999500)
        return QString::number(qint64(std::round(value / 1000))) + QLatin1Char('k');
    return fixed(value / 1000000, 1) + QLatin1Char('M');
}

QString formatDuration(double ms)
{
    if (ms < 999.5)
        return QStringLiteral("%1 ms").arg(qint64(std::round(ms)));
    if (ms < 59950)
        return QStringLiteral("%1 s").arg(fixed(ms / 1000, 1));
    const qint64 seconds = qint64(std::round(ms / 1000));
    const qint64 minutes = seconds / 60;
    if (minutes < 60)
        return QStringLiteral("%1 min %2 s").arg(minutes).arg(seconds % 60);
    return QStringLiteral("%1 h %2 min").arg(minutes / 60).arg(minutes % 60);
}

QString formatCost(double cost)
{
    return cost >= 0.01 ? QStringLiteral("$%1").arg(fixed(cost, 2)) : QStringLiteral("$%1").arg(fixed(cost, 4));
}
