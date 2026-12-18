#pragma once

#include "core/Task.h"

#include <QColor>
#include <QDateTime>
#include <QIcon>
#include <QString>

namespace style {
QColor statusColor(TaskStatus s);
QIcon statusIcon(TaskStatus s);
QString statusLabel(TaskStatus s);
QColor levelColor(const QString &level);
QString relativeTime(const QDateTime &dt);
QIcon appIcon();
} // namespace style
