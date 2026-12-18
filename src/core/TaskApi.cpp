#include "TaskApi.h"

#include <QtMath>

#include <algorithm>
#include <cmath>

namespace {

const QString kId = QStringLiteral("id");

const QSet<QString> kCreateFields = {
    QStringLiteral("title"),       QStringLiteral("description"), QStringLiteral("agent"),
    QStringLiteral("status"),      QStringLiteral("parent_id"),   QStringLiteral("progress"),
    QStringLiteral("current_step"), QStringLiteral("steps_done"), QStringLiteral("steps_total"),
    QStringLiteral("tags"),        QStringLiteral("metadata"),    QStringLiteral("result"),
    QStringLiteral("subtasks"),    QStringLiteral("message"),     QStringLiteral("level"),
};

const QSet<QString> kUpdateFields = {
    QStringLiteral("id"),          QStringLiteral("task_id"),     QStringLiteral("title"),
    QStringLiteral("description"), QStringLiteral("agent"),       QStringLiteral("status"),
    QStringLiteral("parent_id"),   QStringLiteral("progress"),    QStringLiteral("current_step"),
    QStringLiteral("steps_done"),  QStringLiteral("steps_total"), QStringLiteral("tags"),
    QStringLiteral("metadata"),    QStringLiteral("result"),      QStringLiteral("message"),
    QStringLiteral("level"),
};

const QSet<QString> kLogFields = {
    QStringLiteral("id"), QStringLiteral("task_id"), QStringLiteral("message"), QStringLiteral("level"),
};

bool toNumber(const QJsonValue &v, double *out)
{
    if (v.isDouble()) {
        *out = v.toDouble();
        return std::isfinite(*out);
    }
    if (v.isString()) {
        QString s = v.toString().trimmed();
        if (s.endsWith(QLatin1Char('%')))
            s.chop(1);
        bool ok = false;
        const double d = s.toDouble(&ok);
        if (ok && std::isfinite(d)) {
            *out = d;
            return true;
        }
    }
    return false;
}

bool toInt(const QJsonValue &v, qint64 *out)
{
    double d = 0;
    if (!toNumber(v, &d) || d != std::floor(d) || std::fabs(d) > 9.0e15)
        return false;
    *out = qint64(d);
    return true;
}

bool toBool(const QJsonValue &v, bool *out)
{
    if (v.isBool()) {
        *out = v.toBool();
        return true;
    }
    if (v.isDouble()) {
        *out = v.toDouble() != 0;
        return true;
    }
    if (v.isString()) {
        const QString s = v.toString().trimmed().toLower();
        if (s == QLatin1String("true") || s == QLatin1String("1") || s == QLatin1String("yes") || s == QLatin1String("on")) {
            *out = true;
            return true;
        }
        if (s == QLatin1String("false") || s == QLatin1String("0") || s == QLatin1String("no") || s == QLatin1String("off") || s.isEmpty()) {
            *out = false;
            return true;
        }
    }
    return false;
}

QString str(const QJsonValue &v)
{
    if (v.isString())
        return v.toString();
    if (v.isDouble())
        return QString::number(v.toDouble());
    if (v.isBool())
        return v.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    return QString();
}

bool toStringList(const QJsonValue &v, QStringList *out)
{
    QStringList raw;
    if (v.isArray()) {
        for (const QJsonValue &x : v.toArray())
            raw << str(x);
    } else if (v.isString()) {
        raw = v.toString().split(QLatin1Char(','));
    } else if (v.isNull()) {
        // clears
    } else {
        return false;
    }
    QStringList clean;
    for (QString s : raw) {
        s = s.trimmed();
        if (!s.isEmpty() && !clean.contains(s))
            clean << s.left(64);
    }
    *out = clean.mid(0, 50);
    return true;
}

QString normalizeLevel(const QJsonValue &v)
{
    const QString s = str(v).trimmed().toLower();
    if (s == QLatin1String("debug") || s == QLatin1String("trace") || s == QLatin1String("verbose"))
        return QStringLiteral("debug");
    if (s == QLatin1String("warn") || s == QLatin1String("warning"))
        return QStringLiteral("warn");
    if (s == QLatin1String("error") || s == QLatin1String("err") || s == QLatin1String("fatal") || s == QLatin1String("critical"))
        return QStringLiteral("error");
    if (s == QLatin1String("success") || s == QLatin1String("ok") || s == QLatin1String("done"))
        return QStringLiteral("success");
    return QStringLiteral("info");
}

QString invalidStatus(const QJsonValue &v)
{
    return QStringLiteral("invalid status '%1'; use one of: %2")
        .arg(str(v), taskstatus::names().join(QStringLiteral(", ")));
}

QJsonArray ignoredFields(const QJsonObject &args, const QSet<QString> &known)
{
    QJsonArray out;
    for (auto it = args.begin(); it != args.end(); ++it)
        if (!known.contains(it.key()))
            out.append(it.key());
    return out;
}

double round1(double v)
{
    return std::round(v * 10.0) / 10.0;
}

} // namespace

ApiResult ApiResult::ok(const QJsonObject &body, int status)
{
    ApiResult r;
    r.status = status;
    r.body = body;
    return r;
}

ApiResult ApiResult::error(int status, const QString &message)
{
    ApiResult r;
    r.status = status;
    r.body[QStringLiteral("error")] = message;
    return r;
}

TaskApi::TaskApi(TaskStore *store) : m_store(store) {}

bool TaskApi::resolveId(const QJsonObject &a, qint64 *id, ApiResult *err) const
{
    QJsonValue v = a.value(kId);
    if (v.isUndefined())
        v = a.value(QStringLiteral("task_id"));
    if (v.isString()) {
        QString s = v.toString().trimmed();
        if (s.startsWith(QLatin1Char('#')))
            s.remove(0, 1);
        v = QJsonValue(s);
    }
    qint64 n = 0;
    if (v.isUndefined() || v.isNull()) {
        *err = ApiResult::error(400, QStringLiteral("'id' is required"));
        return false;
    }
    if (!toInt(v, &n) || n <= 0) {
        *err = ApiResult::error(400, QStringLiteral("'id' must be a positive integer task id"));
        return false;
    }
    if (!m_store->find(n)) {
        *err = ApiResult::error(404, QStringLiteral("task %1 not found").arg(n));
        return false;
    }
    *id = n;
    return true;
}

QString TaskApi::applyFields(Task &t, const QJsonObject &a, bool isCreate) const
{
    if (a.contains(QStringLiteral("title"))) {
        const QString s = str(a.value(QStringLiteral("title"))).trimmed();
        if (s.isEmpty())
            return QStringLiteral("'title' must be a non-empty string");
        t.title = s.left(500);
    }
    if (a.contains(QStringLiteral("description")))
        t.description = str(a.value(QStringLiteral("description"))).left(100000);
    if (a.contains(QStringLiteral("agent"))) {
        const QString s = str(a.value(QStringLiteral("agent"))).trimmed();
        if (!s.isEmpty())
            t.agent = s.left(100);
    }
    if (a.contains(QStringLiteral("current_step")))
        t.currentStep = str(a.value(QStringLiteral("current_step"))).trimmed().left(1000);
    if (a.contains(QStringLiteral("result")))
        t.result = str(a.value(QStringLiteral("result"))).left(100000);

    if (a.contains(QStringLiteral("progress"))) {
        const QJsonValue v = a.value(QStringLiteral("progress"));
        if (v.isNull()) {
            t.progress = -1.0;
        } else {
            double d = 0;
            if (!toNumber(v, &d))
                return QStringLiteral("'progress' must be a number from 0 to 100 (percent)");
            t.progress = qBound(0.0, d, 100.0);
        }
    }
    if (a.contains(QStringLiteral("steps_total"))) {
        qint64 n = 0;
        if (!toInt(a.value(QStringLiteral("steps_total")), &n) || n < 0)
            return QStringLiteral("'steps_total' must be a non-negative integer");
        t.stepsTotal = int(qMin<qint64>(n, 1000000));
    }
    if (a.contains(QStringLiteral("steps_done"))) {
        qint64 n = 0;
        if (!toInt(a.value(QStringLiteral("steps_done")), &n) || n < 0)
            return QStringLiteral("'steps_done' must be a non-negative integer");
        t.stepsDone = int(qMin<qint64>(n, 1000000));
    }
    if (a.contains(QStringLiteral("tags"))) {
        QStringList l;
        if (!toStringList(a.value(QStringLiteral("tags")), &l))
            return QStringLiteral("'tags' must be an array of strings");
        t.tags = l;
    }
    if (a.contains(QStringLiteral("metadata"))) {
        const QJsonValue v = a.value(QStringLiteral("metadata"));
        if (v.isNull()) {
            t.metadata = QJsonObject();
        } else if (!v.isObject()) {
            return QStringLiteral("'metadata' must be a JSON object");
        } else if (isCreate) {
            t.metadata = v.toObject();
        } else {
            // Merge; a null value removes the key.
            const QJsonObject patch = v.toObject();
            for (auto it = patch.begin(); it != patch.end(); ++it) {
                if (it.value().isNull())
                    t.metadata.remove(it.key());
                else
                    t.metadata[it.key()] = it.value();
            }
        }
    }
    if (a.contains(QStringLiteral("parent_id"))) {
        const QJsonValue v = a.value(QStringLiteral("parent_id"));
        qint64 p = 0;
        if (!v.isNull() && !(v.isString() && v.toString().trimmed().isEmpty())) {
            if (!toInt(v, &p) || p < 0)
                return QStringLiteral("'parent_id' must be a task id (or null for top level)");
        }
        if (p != 0) {
            if (!m_store->find(p))
                return QStringLiteral("parent task %1 does not exist").arg(p);
            if (!isCreate && (p == t.id || m_store->isAncestor(t.id, p)))
                return QStringLiteral("'parent_id' %1 would create a cycle").arg(p);
        }
        t.parentId = p;
    }
    return QString();
}

QJsonArray TaskApi::deliverUserNotes(qint64 id)
{
    QJsonArray notes;
    const Task *t = m_store->find(id);
    if (!t || t->pendingUserNotes() == 0)
        return notes;
    m_store->update(id, [&notes](Task &task) {
        for (LogEntry &e : task.logs) {
            if (e.source == QLatin1String("user") && !e.delivered) {
                e.delivered = true;
                QJsonObject n;
                n[QStringLiteral("ts")] = isoUtc(e.ts);
                n[QStringLiteral("message")] = e.message;
                notes.append(n);
            }
        }
    }, /*touch=*/false);
    return notes;
}

ApiResult TaskApi::mutationResponse(qint64 id, const QJsonObject &args, const QSet<QString> &known, int status)
{
    const QJsonArray notes = deliverUserNotes(id);
    const Task *t = m_store->find(id);
    QJsonObject body;
    body[QStringLiteral("task")] = taskJson(*t, 0);
    if (!notes.isEmpty())
        body[QStringLiteral("user_notes")] = notes;
    if (t->cancelledByUser())
        body[QStringLiteral("notice")] = QStringLiteral(
            "The user cancelled this task from the Agent Logboard window. Stop working on it "
            "and do not set it back to running unless the user asks you to.");
    const QJsonArray ignored = ignoredFields(args, known);
    if (!ignored.isEmpty())
        body[QStringLiteral("ignored_fields")] = ignored;
    return ApiResult::ok(body, status);
}

QJsonObject TaskApi::taskJson(const Task &t, int logLimit) const
{
    QJsonObject o;
    o[QStringLiteral("id")] = t.id;
    o[QStringLiteral("parent_id")] = t.parentId ? QJsonValue(t.parentId) : QJsonValue(QJsonValue::Null);
    o[QStringLiteral("title")] = t.title;
    o[QStringLiteral("description")] = t.description;
    o[QStringLiteral("agent")] = t.agent;
    o[QStringLiteral("status")] = taskstatus::toString(t.status);
    o[QStringLiteral("status_set_by")] = t.statusSetBy;
    bool derived = false;
    const double p = m_store->effectiveProgress(t, &derived);
    o[QStringLiteral("progress")] = p < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(round1(p));
    if (derived)
        o[QStringLiteral("progress_derived")] = true;
    o[QStringLiteral("current_step")] = t.currentStep;
    o[QStringLiteral("steps_done")] = t.stepsDone;
    o[QStringLiteral("steps_total")] = t.stepsTotal;
    o[QStringLiteral("result")] = t.result;
    o[QStringLiteral("tags")] = QJsonArray::fromStringList(t.tags);
    o[QStringLiteral("metadata")] = t.metadata;
    o[QStringLiteral("created_at")] = isoOrNull(t.createdAt);
    o[QStringLiteral("updated_at")] = isoOrNull(t.updatedAt);
    o[QStringLiteral("started_at")] = isoOrNull(t.startedAt);
    o[QStringLiteral("finished_at")] = isoOrNull(t.finishedAt);
    QJsonArray kids;
    for (qint64 c : m_store->childrenOf(t.id))
        kids.append(c);
    o[QStringLiteral("children")] = kids;
    o[QStringLiteral("log_count")] = t.logs.size();
    if (logLimit != 0) {
        const int n = t.logs.size();
        const int from = logLimit < 0 ? 0 : qMax(0, n - logLimit);
        QJsonArray logs;
        for (int i = from; i < n; ++i)
            logs.append(t.logs.at(i).toJson());
        o[QStringLiteral("logs")] = logs;
    }
    return o;
}

// ------------------------------------------------------------------ operations

ApiResult TaskApi::createTask(const QJsonObject &a, const QString &defaultAgent)
{
    if (str(a.value(QStringLiteral("title"))).trimmed().isEmpty())
        return ApiResult::error(400, QStringLiteral("'title' is required"));

    Task t;
    t.agent = defaultAgent.trimmed().isEmpty() ? QStringLiteral("unknown") : defaultAgent.trimmed().left(100);
    const QString err = applyFields(t, a, true);
    if (!err.isEmpty())
        return ApiResult::error(400, err);

    TaskStatus st = TaskStatus::Pending;
    if (a.contains(QStringLiteral("status"))) {
        if (!taskstatus::fromString(str(a.value(QStringLiteral("status"))), &st))
            return ApiResult::error(400, invalidStatus(a.value(QStringLiteral("status"))));
    } else if (t.progress > 0 || t.stepsDone > 0) {
        st = TaskStatus::Running;
    }
    if (t.stepsTotal > 0 && !a.contains(QStringLiteral("progress")) && t.stepsDone > 0)
        t.progress = qBound(0.0, t.stepsDone * 100.0 / t.stepsTotal, 100.0);

    // Validate the optional plan before creating anything, so a bad request creates nothing.
    QVector<Task> subtasks;
    if (a.contains(QStringLiteral("subtasks"))) {
        const QJsonValue sv = a.value(QStringLiteral("subtasks"));
        if (!sv.isArray())
            return ApiResult::error(400, QStringLiteral("'subtasks' must be an array of titles or {title, ...} objects"));
        const QJsonArray arr = sv.toArray();
        if (arr.size() > 200)
            return ApiResult::error(400, QStringLiteral("at most 200 subtasks per call"));
        for (int i = 0; i < arr.size(); ++i) {
            QJsonObject so;
            if (arr.at(i).isObject())
                so = arr.at(i).toObject();
            else
                so[QStringLiteral("title")] = str(arr.at(i));
            so.remove(QStringLiteral("parent_id"));
            so.remove(QStringLiteral("subtasks"));
            if (str(so.value(QStringLiteral("title"))).trimmed().isEmpty())
                return ApiResult::error(400, QStringLiteral("subtasks[%1] needs a non-empty title").arg(i));
            Task c;
            c.agent = t.agent;
            const QString cerr = applyFields(c, so, true);
            if (!cerr.isEmpty())
                return ApiResult::error(400, QStringLiteral("subtasks[%1]: %2").arg(i).arg(cerr));
            TaskStatus cst = TaskStatus::Pending;
            if (so.contains(QStringLiteral("status"))
                && !taskstatus::fromString(str(so.value(QStringLiteral("status"))), &cst))
                return ApiResult::error(400, QStringLiteral("subtasks[%1]: %2").arg(i).arg(invalidStatus(so.value(QStringLiteral("status")))));
            c.initStatus(cst);
            c.addSystemLog(QStringLiteral("Created by %1").arg(c.agent));
            subtasks.append(c);
        }
    }

    t.initStatus(st);
    t.addSystemLog(QStringLiteral("Created by %1").arg(t.agent));
    const QString msg = str(a.value(QStringLiteral("message"))).trimmed();
    if (!msg.isEmpty()) {
        LogEntry e;
        e.ts = QDateTime::currentDateTimeUtc();
        e.level = normalizeLevel(a.value(QStringLiteral("level")));
        e.message = msg.left(20000);
        t.addLog(e);
    }
    const qint64 id = m_store->create(t);

    QJsonArray created;
    for (Task &c : subtasks) {
        c.parentId = id;
        const qint64 cid = m_store->create(c);
        QJsonObject s;
        s[QStringLiteral("id")] = cid;
        s[QStringLiteral("title")] = c.title;
        created.append(s);
    }

    ApiResult r = mutationResponse(id, a, kCreateFields, 201);
    if (!created.isEmpty())
        r.body[QStringLiteral("subtasks")] = created;
    return r;
}

ApiResult TaskApi::updateTask(const QJsonObject &a)
{
    qint64 id = 0;
    ApiResult err;
    if (!resolveId(a, &id, &err))
        return err;

    Task t = *m_store->find(id);
    const QString e = applyFields(t, a, false);
    if (!e.isEmpty())
        return ApiResult::error(400, e);

    bool hasStatus = a.contains(QStringLiteral("status"));
    TaskStatus st = t.status;
    if (hasStatus && !taskstatus::fromString(str(a.value(QStringLiteral("status"))), &st))
        return ApiResult::error(400, invalidStatus(a.value(QStringLiteral("status"))));

    // Reporting progress on a pending task implicitly starts it.
    if (!hasStatus && t.status == TaskStatus::Pending
        && ((a.contains(QStringLiteral("progress")) && t.progress > 0)
            || (a.contains(QStringLiteral("current_step")) && !t.currentStep.isEmpty())
            || (a.contains(QStringLiteral("steps_done")) && t.stepsDone > 0))) {
        hasStatus = true;
        st = TaskStatus::Running;
    }
    if ((a.contains(QStringLiteral("steps_done")) || a.contains(QStringLiteral("steps_total")))
        && !a.contains(QStringLiteral("progress")) && t.stepsTotal > 0)
        t.progress = qBound(0.0, t.stepsDone * 100.0 / t.stepsTotal, 100.0);
    if (hasStatus)
        t.setStatus(st, QStringLiteral("agent"));

    const QString msg = str(a.value(QStringLiteral("message"))).trimmed();
    if (!msg.isEmpty()) {
        LogEntry le;
        le.ts = QDateTime::currentDateTimeUtc();
        le.level = normalizeLevel(a.value(QStringLiteral("level")));
        le.message = msg.left(20000);
        t.addLog(le);
    }
    m_store->update(id, [&t](Task &real) { real = t; });
    return mutationResponse(id, a, kUpdateFields);
}

ApiResult TaskApi::addLog(const QJsonObject &a)
{
    qint64 id = 0;
    ApiResult err;
    if (!resolveId(a, &id, &err))
        return err;
    const QString msg = str(a.value(QStringLiteral("message"))).trimmed();
    if (msg.isEmpty())
        return ApiResult::error(400, QStringLiteral("'message' is required"));
    LogEntry e;
    e.ts = QDateTime::currentDateTimeUtc();
    e.level = normalizeLevel(a.value(QStringLiteral("level")));
    e.message = msg.left(20000);
    m_store->update(id, [&e](Task &t) { t.addLog(e); });
    return mutationResponse(id, a, kLogFields);
}

ApiResult TaskApi::getTask(const QJsonObject &a)
{
    qint64 id = 0;
    ApiResult err;
    if (!resolveId(a, &id, &err))
        return err;
    qint64 limit = 50;
    const QJsonValue lv = a.value(QStringLiteral("log_limit"));
    if (lv.isString() && lv.toString().trimmed().toLower() == QLatin1String("all"))
        limit = -1;
    else if (!lv.isUndefined() && !lv.isNull() && !toInt(lv, &limit))
        return ApiResult::error(400, QStringLiteral("'log_limit' must be an integer (-1 = all)"));
    const QJsonArray notes = deliverUserNotes(id);
    QJsonObject body;
    body[QStringLiteral("task")] = taskJson(*m_store->find(id), int(qBound(qint64(-1), limit, qint64(100000))));
    if (!notes.isEmpty())
        body[QStringLiteral("user_notes")] = notes;
    if (m_store->find(id)->cancelledByUser())
        body[QStringLiteral("notice")] = QStringLiteral("The user cancelled this task. Stop working on it.");
    return ApiResult::ok(body);
}

ApiResult TaskApi::listTasks(const QJsonObject &a)
{
    const QString agent = str(a.value(QStringLiteral("agent"))).trimmed();
    const QString search = str(a.value(QStringLiteral("search"))).trimmed();

    QSet<int> statuses;
    const QJsonValue sv = a.value(QStringLiteral("status"));
    if (!sv.isUndefined() && !sv.isNull()) {
        QStringList parts;
        if (!toStringList(sv, &parts))
            return ApiResult::error(400, QStringLiteral("'status' must be a string or array of strings"));
        for (const QString &p : parts) {
            const QString s = p.toLower();
            if (s == QLatin1String("active") || s == QLatin1String("open")) {
                statuses << int(TaskStatus::Pending) << int(TaskStatus::Running) << int(TaskStatus::Blocked);
            } else if (s == QLatin1String("finished") || s == QLatin1String("closed")) {
                statuses << int(TaskStatus::Done) << int(TaskStatus::Failed) << int(TaskStatus::Cancelled);
            } else {
                TaskStatus st;
                if (!taskstatus::fromString(s, &st))
                    return ApiResult::error(400, invalidStatus(QJsonValue(p)));
                statuses << int(st);
            }
        }
    }
    bool activeOnly = false;
    if (a.contains(QStringLiteral("active_only")) && !toBool(a.value(QStringLiteral("active_only")), &activeOnly))
        return ApiResult::error(400, QStringLiteral("'active_only' must be a boolean"));

    bool filterParent = false;
    qint64 parent = 0;
    const QJsonValue pv = a.value(QStringLiteral("parent_id"));
    if (!pv.isUndefined()) {
        filterParent = true;
        const QString ps = str(pv).trimmed().toLower();
        if (pv.isNull() || ps == QLatin1String("root") || ps == QLatin1String("null") || ps == QLatin1String("none")) {
            parent = 0;
        } else if (!toInt(pv, &parent) || parent < 0) {
            return ApiResult::error(400, QStringLiteral("'parent_id' must be a task id, 0 or \"root\""));
        }
    }
    qint64 limit = 100;
    if (a.contains(QStringLiteral("limit")) && (!toInt(a.value(QStringLiteral("limit")), &limit) || limit <= 0))
        return ApiResult::error(400, QStringLiteral("'limit' must be a positive integer"));
    limit = qMin<qint64>(limit, 1000);

    QVector<const Task *> matches;
    for (qint64 id : m_store->ids()) {
        const Task *t = m_store->find(id);
        if (!agent.isEmpty() && t->agent.compare(agent, Qt::CaseInsensitive) != 0)
            continue;
        if (!statuses.isEmpty() && !statuses.contains(int(t->status)))
            continue;
        if (activeOnly && taskstatus::isFinished(t->status))
            continue;
        if (filterParent && t->parentId != parent)
            continue;
        if (!search.isEmpty() && !t->title.contains(search, Qt::CaseInsensitive)
            && !t->description.contains(search, Qt::CaseInsensitive))
            continue;
        matches.append(t);
    }
    std::sort(matches.begin(), matches.end(), [](const Task *x, const Task *y) {
        return x->updatedAt != y->updatedAt ? x->updatedAt > y->updatedAt : x->id > y->id;
    });
    QJsonArray arr;
    for (int i = 0; i < matches.size() && i < limit; ++i)
        arr.append(taskJson(*matches.at(i), 0));
    QJsonObject body;
    body[QStringLiteral("tasks")] = arr;
    body[QStringLiteral("count")] = arr.size();
    body[QStringLiteral("total")] = matches.size();
    return ApiResult::ok(body);
}

ApiResult TaskApi::deleteTask(const QJsonObject &a)
{
    qint64 id = 0;
    ApiResult err;
    if (!resolveId(a, &id, &err))
        return err;
    QJsonArray deleted;
    for (qint64 r : m_store->remove(id))
        deleted.append(r);
    QJsonObject body;
    body[QStringLiteral("deleted")] = deleted;
    return ApiResult::ok(body);
}
