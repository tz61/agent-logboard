#include "TaskStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>

TaskStore::TaskStore(QString filePath, QObject *parent)
    : QObject(parent), m_path(std::move(filePath)), m_saveTimer(new QTimer(this))
{
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(400);
    connect(m_saveTimer, &QTimer::timeout, this, [this] { saveNow(); });
}

TaskStore::~TaskStore()
{
    if (m_saveTimer->isActive())
        saveNow();
}

bool TaskStore::load(QString *error)
{
    QFile f(m_path);
    if (!f.exists())
        return true;
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("Cannot open %1: %2").arg(m_path, f.errorString());
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    f.close();
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        // Keep the broken file around instead of silently overwriting it.
        const QString backup = m_path + QStringLiteral(".corrupt-")
                               + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        QFile::rename(m_path, backup);
        if (error)
            *error = QStringLiteral("Data file was corrupt (%1); moved to %2").arg(pe.errorString(), backup);
        return false;
    }
    const QJsonObject root = doc.object();
    qint64 maxId = 0;
    for (const QJsonValue &v : root.value(QStringLiteral("tasks")).toArray()) {
        Task t = Task::fromStorageJson(v.toObject());
        if (t.id <= 0)
            continue;
        maxId = qMax(maxId, t.id);
        m_tasks[t.id] = std::move(t);
    }
    m_nextId = qMax(qint64(root.value(QStringLiteral("next_id")).toDouble()), maxId + 1);

    // Repair dangling parents and cycles so the tree is always well-formed.
    for (auto &kv : m_tasks) {
        Task &t = kv.second;
        if (t.parentId != 0 && (t.parentId == t.id || m_tasks.find(t.parentId) == m_tasks.end()))
            t.parentId = 0;
    }
    for (auto &kv : m_tasks) {
        QSet<qint64> seen{kv.first};
        qint64 p = kv.second.parentId;
        while (p != 0) {
            if (seen.contains(p)) {
                kv.second.parentId = 0;
                break;
            }
            seen.insert(p);
            auto it = m_tasks.find(p);
            p = it == m_tasks.end() ? 0 : it->second.parentId;
        }
    }
    return true;
}

bool TaskStore::saveNow(QString *error)
{
    m_saveTimer->stop();
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QJsonArray arr;
    for (const auto &kv : m_tasks)
        arr.append(kv.second.toStorageJson());
    QJsonObject root;
    root[QStringLiteral("format")] = QStringLiteral("agent-logboard");
    root[QStringLiteral("version")] = 1;
    root[QStringLiteral("next_id")] = m_nextId;
    root[QStringLiteral("tasks")] = arr;

    QSaveFile f(m_path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        qWarning("agent-logboard: cannot write %s: %s", qPrintable(m_path), qPrintable(f.errorString()));
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        qWarning("agent-logboard: cannot commit %s: %s", qPrintable(m_path), qPrintable(f.errorString()));
        return false;
    }
    return true;
}

void TaskStore::scheduleSave()
{
    if (!m_saveTimer->isActive())
        m_saveTimer->start();
}

const Task *TaskStore::find(qint64 id) const
{
    auto it = m_tasks.find(id);
    return it == m_tasks.end() ? nullptr : &it->second;
}

QList<qint64> TaskStore::ids() const
{
    QList<qint64> out;
    out.reserve(int(m_tasks.size()));
    for (const auto &kv : m_tasks)
        out.append(kv.first);
    return out;
}

QList<qint64> TaskStore::childrenOf(qint64 id) const
{
    QList<qint64> out;
    for (const auto &kv : m_tasks)
        if (kv.second.parentId == id)
            out.append(kv.first);
    return out;
}

bool TaskStore::isAncestor(qint64 ancestor, qint64 id) const
{
    const Task *t = find(id);
    int guard = 0;
    while (t && t->parentId != 0 && guard++ < 10000) {
        if (t->parentId == ancestor)
            return true;
        t = find(t->parentId);
    }
    return false;
}

QStringList TaskStore::agents() const
{
    QStringList out;
    for (const auto &kv : m_tasks)
        if (!kv.second.agent.isEmpty() && !out.contains(kv.second.agent))
            out.append(kv.second.agent);
    out.sort(Qt::CaseInsensitive);
    return out;
}

double TaskStore::effectiveProgress(const Task &t, bool *derived, int depth) const
{
    if (derived)
        *derived = false;
    if (t.status == TaskStatus::Done)
        return 100.0;
    if (t.progress >= 0)
        return t.progress;
    if (depth > 32)
        return -1.0;
    const QList<qint64> kids = childrenOf(t.id);
    if (kids.isEmpty())
        return -1.0;
    double sum = 0;
    for (qint64 k : kids) {
        const Task *c = find(k);
        if (!c)
            continue;
        if (taskstatus::isFinished(c->status))
            sum += 100.0;
        else
            sum += qMax(0.0, effectiveProgress(*c, nullptr, depth + 1));
    }
    if (derived)
        *derived = true;
    return sum / kids.size();
}

qint64 TaskStore::create(Task t)
{
    t.id = m_nextId++;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    t.createdAt = now;
    t.updatedAt = now;
    const qint64 id = t.id;
    m_tasks[id] = std::move(t);
    scheduleSave();
    emit taskAdded(id);
    return id;
}

bool TaskStore::update(qint64 id, const std::function<void(Task &)> &fn, bool touch)
{
    auto it = m_tasks.find(id);
    if (it == m_tasks.end())
        return false;
    fn(it->second);
    it->second.id = id; // never let a mutation change the key
    if (touch)
        it->second.updatedAt = QDateTime::currentDateTimeUtc();
    scheduleSave();
    emit taskUpdated(id);
    return true;
}

void TaskStore::collectSubtree(qint64 id, QList<qint64> *out) const
{
    for (qint64 c : childrenOf(id))
        collectSubtree(c, out);
    out->append(id);
}

QList<qint64> TaskStore::remove(qint64 id)
{
    QList<qint64> removed;
    if (!find(id))
        return removed;
    collectSubtree(id, &removed);
    for (qint64 r : removed)
        m_tasks.erase(r);
    scheduleSave();
    for (qint64 r : removed)
        emit taskRemoved(r);
    return removed;
}
