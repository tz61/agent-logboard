#include "Task.h"

#include <QHash>
#include <QJsonArray>

namespace taskstatus {

static const char *const kNames[] = {"pending", "running", "blocked", "done", "failed", "cancelled"};

QString toString(TaskStatus s)
{
    return QString::fromLatin1(kNames[int(s)]);
}

bool fromString(const QString &in, TaskStatus *out)
{
    const QString s = in.trimmed().toLower();
    for (int i = 0; i < 6; ++i) {
        if (s == QLatin1String(kNames[i])) {
            *out = TaskStatus(i);
            return true;
        }
    }
    // Different agent vendors use different words for the same thing; accept them.
    static const QHash<QString, TaskStatus> aliases = {
        {QStringLiteral("todo"), TaskStatus::Pending},
        {QStringLiteral("queued"), TaskStatus::Pending},
        {QStringLiteral("planned"), TaskStatus::Pending},
        {QStringLiteral("not_started"), TaskStatus::Pending},
        {QStringLiteral("in_progress"), TaskStatus::Running},
        {QStringLiteral("in-progress"), TaskStatus::Running},
        {QStringLiteral("inprogress"), TaskStatus::Running},
        {QStringLiteral("active"), TaskStatus::Running},
        {QStringLiteral("working"), TaskStatus::Running},
        {QStringLiteral("started"), TaskStatus::Running},
        {QStringLiteral("waiting"), TaskStatus::Blocked},
        {QStringLiteral("paused"), TaskStatus::Blocked},
        {QStringLiteral("needs_input"), TaskStatus::Blocked},
        {QStringLiteral("completed"), TaskStatus::Done},
        {QStringLiteral("complete"), TaskStatus::Done},
        {QStringLiteral("success"), TaskStatus::Done},
        {QStringLiteral("succeeded"), TaskStatus::Done},
        {QStringLiteral("finished"), TaskStatus::Done},
        {QStringLiteral("error"), TaskStatus::Failed},
        {QStringLiteral("errored"), TaskStatus::Failed},
        {QStringLiteral("failure"), TaskStatus::Failed},
        {QStringLiteral("canceled"), TaskStatus::Cancelled},
        {QStringLiteral("aborted"), TaskStatus::Cancelled},
        {QStringLiteral("skipped"), TaskStatus::Cancelled},
    };
    auto it = aliases.constFind(s);
    if (it == aliases.constEnd())
        return false;
    *out = it.value();
    return true;
}

bool isFinished(TaskStatus s)
{
    return s == TaskStatus::Done || s == TaskStatus::Failed || s == TaskStatus::Cancelled;
}

QStringList names()
{
    QStringList l;
    for (const char *n : kNames)
        l << QString::fromLatin1(n);
    return l;
}

} // namespace taskstatus

QString isoUtc(const QDateTime &dt)
{
    return dt.toUTC().toString(Qt::ISODateWithMs);
}

QJsonValue isoOrNull(const QDateTime &dt)
{
    return dt.isValid() ? QJsonValue(isoUtc(dt)) : QJsonValue(QJsonValue::Null);
}

QDateTime parseIso(const QString &s)
{
    if (s.isEmpty())
        return {};
    QDateTime dt = QDateTime::fromString(s, Qt::ISODateWithMs);
    if (!dt.isValid())
        dt = QDateTime::fromString(s, Qt::ISODate);
    return dt.isValid() ? dt.toUTC() : QDateTime();
}

// ---------------------------------------------------------------- LogEntry

QJsonObject LogEntry::toJson() const
{
    QJsonObject o;
    o[QStringLiteral("ts")] = isoUtc(ts);
    o[QStringLiteral("level")] = level;
    o[QStringLiteral("source")] = source;
    o[QStringLiteral("message")] = message;
    if (source == QLatin1String("user"))
        o[QStringLiteral("delivered")] = delivered;
    return o;
}

LogEntry LogEntry::fromJson(const QJsonObject &o)
{
    LogEntry e;
    e.ts = parseIso(o.value(QStringLiteral("ts")).toString());
    if (!e.ts.isValid())
        e.ts = QDateTime::currentDateTimeUtc();
    e.level = o.value(QStringLiteral("level")).toString(QStringLiteral("info"));
    e.source = o.value(QStringLiteral("source")).toString(QStringLiteral("agent"));
    e.message = o.value(QStringLiteral("message")).toString();
    e.delivered = o.value(QStringLiteral("delivered")).toBool(true);
    return e;
}

// ---------------------------------------------------------------- Task

void Task::addLog(const LogEntry &e)
{
    logs.append(e);
    if (logs.size() > kMaxLogsPerTask)
        logs.erase(logs.begin(), logs.begin() + (logs.size() - kMaxLogsPerTask));
}

void Task::addSystemLog(const QString &message, const QString &level)
{
    LogEntry e;
    e.ts = QDateTime::currentDateTimeUtc();
    e.level = level;
    e.source = QStringLiteral("system");
    e.message = message;
    addLog(e);
}

void Task::initStatus(TaskStatus s)
{
    status = s;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (s != TaskStatus::Pending && !startedAt.isValid())
        startedAt = now;
    if (taskstatus::isFinished(s)) {
        finishedAt = now;
        if (s == TaskStatus::Done)
            progress = 100.0;
    }
}

void Task::setStatus(TaskStatus s, const QString &by)
{
    if (s == status)
        return;
    const QString from = taskstatus::toString(status);
    status = s;
    statusSetBy = by;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (s == TaskStatus::Running && !startedAt.isValid())
        startedAt = now;
    if (taskstatus::isFinished(s)) {
        finishedAt = now;
        if (s == TaskStatus::Done) {
            progress = 100.0;
            if (stepsTotal > 0)
                stepsDone = stepsTotal;
        }
    } else {
        finishedAt = QDateTime();
    }
    QString level = QStringLiteral("info");
    if (s == TaskStatus::Failed)
        level = QStringLiteral("error");
    else if (s == TaskStatus::Blocked)
        level = QStringLiteral("warn");
    else if (s == TaskStatus::Done)
        level = QStringLiteral("success");
    addSystemLog(QStringLiteral("Status %1 → %2%3")
                     .arg(from, taskstatus::toString(s),
                          by == QLatin1String("user") ? QStringLiteral(" (by user)") : QString()),
                 level);
}

int Task::pendingUserNotes() const
{
    int n = 0;
    for (const LogEntry &e : logs)
        if (e.source == QLatin1String("user") && !e.delivered)
            ++n;
    return n;
}

bool Task::cancelledByUser() const
{
    return status == TaskStatus::Cancelled && statusSetBy == QLatin1String("user");
}

QJsonObject Task::toStorageJson() const
{
    QJsonObject o;
    o[QStringLiteral("id")] = id;
    o[QStringLiteral("parent_id")] = parentId;
    o[QStringLiteral("title")] = title;
    o[QStringLiteral("description")] = description;
    o[QStringLiteral("agent")] = agent;
    o[QStringLiteral("status")] = taskstatus::toString(status);
    o[QStringLiteral("status_set_by")] = statusSetBy;
    o[QStringLiteral("progress")] = progress;
    o[QStringLiteral("current_step")] = currentStep;
    o[QStringLiteral("steps_done")] = stepsDone;
    o[QStringLiteral("steps_total")] = stepsTotal;
    o[QStringLiteral("result")] = result;
    o[QStringLiteral("tags")] = QJsonArray::fromStringList(tags);
    o[QStringLiteral("metadata")] = metadata;
    o[QStringLiteral("created_at")] = isoOrNull(createdAt);
    o[QStringLiteral("updated_at")] = isoOrNull(updatedAt);
    o[QStringLiteral("started_at")] = isoOrNull(startedAt);
    o[QStringLiteral("finished_at")] = isoOrNull(finishedAt);
    QJsonArray arr;
    for (const LogEntry &e : logs)
        arr.append(e.toJson());
    o[QStringLiteral("logs")] = arr;
    return o;
}

Task Task::fromStorageJson(const QJsonObject &o)
{
    Task t;
    t.id = qint64(o.value(QStringLiteral("id")).toDouble());
    t.parentId = qint64(o.value(QStringLiteral("parent_id")).toDouble());
    t.title = o.value(QStringLiteral("title")).toString();
    t.description = o.value(QStringLiteral("description")).toString();
    t.agent = o.value(QStringLiteral("agent")).toString();
    if (!taskstatus::fromString(o.value(QStringLiteral("status")).toString(), &t.status))
        t.status = TaskStatus::Pending;
    t.statusSetBy = o.value(QStringLiteral("status_set_by")).toString(QStringLiteral("agent"));
    t.progress = o.value(QStringLiteral("progress")).toDouble(-1.0);
    t.currentStep = o.value(QStringLiteral("current_step")).toString();
    t.stepsDone = o.value(QStringLiteral("steps_done")).toInt();
    t.stepsTotal = o.value(QStringLiteral("steps_total")).toInt();
    t.result = o.value(QStringLiteral("result")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("tags")).toArray())
        t.tags << v.toString();
    t.metadata = o.value(QStringLiteral("metadata")).toObject();
    t.createdAt = parseIso(o.value(QStringLiteral("created_at")).toString());
    t.updatedAt = parseIso(o.value(QStringLiteral("updated_at")).toString());
    t.startedAt = parseIso(o.value(QStringLiteral("started_at")).toString());
    t.finishedAt = parseIso(o.value(QStringLiteral("finished_at")).toString());
    if (!t.createdAt.isValid())
        t.createdAt = QDateTime::currentDateTimeUtc();
    if (!t.updatedAt.isValid())
        t.updatedAt = t.createdAt;
    for (const QJsonValue &v : o.value(QStringLiteral("logs")).toArray())
        t.logs.append(LogEntry::fromJson(v.toObject()));
    return t;
}
