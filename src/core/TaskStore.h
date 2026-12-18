#pragma once

#include "Task.h"

#include <QObject>
#include <QTimer>

#include <functional>
#include <map>

// Owns all tasks, persists them to a JSON file and notifies listeners (GUI) of changes.
// Everything runs on the main thread; no locking needed.
class TaskStore : public QObject
{
    Q_OBJECT
public:
    explicit TaskStore(QString filePath, QObject *parent = nullptr);
    ~TaskStore() override;

    bool load(QString *error);
    bool saveNow(QString *error = nullptr);
    QString filePath() const { return m_path; }

    const Task *find(qint64 id) const;
    QList<qint64> ids() const; // ascending
    QList<qint64> childrenOf(qint64 id) const;
    // True if `ancestor` is a (transitive) parent of `id`.
    bool isAncestor(qint64 ancestor, qint64 id) const;
    QStringList agents() const;
    int count() const { return int(m_tasks.size()); }

    // Progress shown for a task: its own value, or the average of its subtasks when it has none.
    double effectiveProgress(const Task &t, bool *derived = nullptr, int depth = 0) const;

    qint64 create(Task t);
    // Applies `fn` to the task. `touch` updates updated_at.
    bool update(qint64 id, const std::function<void(Task &)> &fn, bool touch = true);
    // Removes the task and its whole subtree; returns removed ids (children first).
    QList<qint64> remove(qint64 id);

signals:
    void taskAdded(qint64 id);
    void taskUpdated(qint64 id);
    void taskRemoved(qint64 id);

private:
    void scheduleSave();
    void collectSubtree(qint64 id, QList<qint64> *out) const;

    std::map<qint64, Task> m_tasks;
    qint64 m_nextId = 1;
    QString m_path;
    QTimer *m_saveTimer;
};
