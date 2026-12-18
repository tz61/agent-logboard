#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <QVector>

enum class TaskStatus { Pending, Running, Blocked, Done, Failed, Cancelled };

namespace taskstatus {
QString toString(TaskStatus s);
// Accepts canonical names plus common aliases ("in_progress", "completed", ...).
bool fromString(const QString &s, TaskStatus *out);
bool isFinished(TaskStatus s);
QStringList names();
} // namespace taskstatus

struct LogEntry {
    QDateTime ts;
    QString level = QStringLiteral("info");    // debug | info | success | warn | error
    QString source = QStringLiteral("agent");  // agent | user | system
    QString message;
    bool delivered = true; // only meaningful for user notes: has an agent received it?

    QJsonObject toJson() const;
    static LogEntry fromJson(const QJsonObject &o);
};

struct Task {
    qint64 id = 0;
    qint64 parentId = 0; // 0 = top level
    QString title;
    QString description;
    QString agent;
    TaskStatus status = TaskStatus::Pending;
    QString statusSetBy = QStringLiteral("agent"); // agent | user
    double progress = -1.0;                         // percent 0..100, < 0 = unknown
    QString currentStep;
    int stepsDone = 0;
    int stepsTotal = 0;
    QString result;
    QStringList tags;
    QJsonObject metadata;
    QDateTime createdAt;
    QDateTime updatedAt;
    QDateTime startedAt;
    QDateTime finishedAt;
    QVector<LogEntry> logs;

    void addLog(const LogEntry &e);
    void addSystemLog(const QString &message, const QString &level = QStringLiteral("info"));
    // Sets the initial status without writing a transition log entry.
    void initStatus(TaskStatus s);
    // Changes status, maintains timestamps and writes a transition log entry.
    void setStatus(TaskStatus s, const QString &by);
    int pendingUserNotes() const;
    bool cancelledByUser() const;

    QJsonObject toStorageJson() const;
    static Task fromStorageJson(const QJsonObject &o);
};

QString isoUtc(const QDateTime &dt);
QJsonValue isoOrNull(const QDateTime &dt);
QDateTime parseIso(const QString &s);

constexpr int kMaxLogsPerTask = 2000;
