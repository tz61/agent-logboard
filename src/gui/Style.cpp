#include "Style.h"

#include <QHash>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace style {

QColor statusColor(TaskStatus s)
{
    switch (s) {
    case TaskStatus::Pending: return QColor(0x8a, 0x91, 0x99);
    case TaskStatus::Running: return QColor(0x25, 0x74, 0xe0);
    case TaskStatus::Blocked: return QColor(0xe0, 0x8a, 0x00);
    case TaskStatus::Done: return QColor(0x1e, 0x9a, 0x4b);
    case TaskStatus::Failed: return QColor(0xd9, 0x36, 0x2b);
    case TaskStatus::Cancelled: return QColor(0x7a, 0x7f, 0x87);
    }
    return Qt::gray;
}

QString statusLabel(TaskStatus s)
{
    switch (s) {
    case TaskStatus::Pending: return QStringLiteral("Pending");
    case TaskStatus::Running: return QStringLiteral("Running");
    case TaskStatus::Blocked: return QStringLiteral("Blocked");
    case TaskStatus::Done: return QStringLiteral("Done");
    case TaskStatus::Failed: return QStringLiteral("Failed");
    case TaskStatus::Cancelled: return QStringLiteral("Cancelled");
    }
    return QString();
}

QIcon statusIcon(TaskStatus s)
{
    static QHash<int, QIcon> cache;
    auto it = cache.constFind(int(s));
    if (it != cache.constEnd())
        return it.value();

    const int size = 32; // drawn large, scaled down crisply
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor c = statusColor(s);
    const QRectF r(4, 4, size - 8, size - 8);
    QPen pen(c, 3.5);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    switch (s) {
    case TaskStatus::Pending:
        p.setPen(pen);
        p.drawEllipse(r);
        break;
    case TaskStatus::Running:
        p.setPen(pen);
        p.drawEllipse(r);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPie(r, 90 * 16, -200 * 16);
        break;
    case TaskStatus::Blocked:
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(r);
        p.setPen(QPen(Qt::white, 3.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(12.5, 11), QPointF(12.5, 21));
        p.drawLine(QPointF(19.5, 11), QPointF(19.5, 21));
        break;
    case TaskStatus::Done: {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(r);
        QPainterPath tick;
        tick.moveTo(10, 16.5);
        tick.lineTo(14.5, 21);
        tick.lineTo(22, 11.5);
        p.setPen(QPen(Qt::white, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(tick);
        break;
    }
    case TaskStatus::Failed:
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(r);
        p.setPen(QPen(Qt::white, 3.5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(11.5, 11.5), QPointF(20.5, 20.5));
        p.drawLine(QPointF(20.5, 11.5), QPointF(11.5, 20.5));
        break;
    case TaskStatus::Cancelled:
        p.setPen(pen);
        p.drawEllipse(r);
        p.drawLine(QPointF(10.5, 21.5), QPointF(21.5, 10.5));
        break;
    }
    p.end();
    QIcon icon(pm);
    cache.insert(int(s), icon);
    return icon;
}

QColor levelColor(const QString &level)
{
    if (level == QLatin1String("error"))
        return statusColor(TaskStatus::Failed);
    if (level == QLatin1String("warn"))
        return statusColor(TaskStatus::Blocked);
    if (level == QLatin1String("success"))
        return statusColor(TaskStatus::Done);
    if (level == QLatin1String("debug"))
        return QColor(0x8a, 0x91, 0x99);
    return statusColor(TaskStatus::Running);
}

QString relativeTime(const QDateTime &dt)
{
    if (!dt.isValid())
        return QString();
    const qint64 secs = dt.secsTo(QDateTime::currentDateTimeUtc());
    if (secs < 5)
        return QStringLiteral("just now");
    if (secs < 60)
        return QStringLiteral("%1s ago").arg(secs);
    if (secs < 3600)
        return QStringLiteral("%1m ago").arg(secs / 60);
    if (secs < 86400)
        return QStringLiteral("%1h ago").arg(secs / 3600);
    if (secs < 7 * 86400)
        return QStringLiteral("%1d ago").arg(secs / 86400);
    return dt.toLocalTime().toString(QStringLiteral("yyyy-MM-dd"));
}

QIcon appIcon()
{
    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256, 512}) {
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal s = size;
        QLinearGradient g(0, 0, 0, s);
        g.setColorAt(0, QColor(0x2b, 0x3a, 0x55));
        g.setColorAt(1, QColor(0x16, 0x1f, 0x30));
        p.setPen(Qt::NoPen);
        p.setBrush(g);
        p.drawRoundedRect(QRectF(0, 0, s, s), s * 0.2, s * 0.2);
        // Three progress bars of different lengths and colors.
        const qreal left = s * 0.18, width = s * 0.64, h = s * 0.12;
        const qreal ys[] = {s * 0.24, s * 0.44, s * 0.64};
        const qreal fill[] = {1.0, 0.68, 0.38};
        const QColor colors[] = {statusColor(TaskStatus::Done), statusColor(TaskStatus::Running),
                                 statusColor(TaskStatus::Blocked)};
        for (int i = 0; i < 3; ++i) {
            p.setBrush(QColor(255, 255, 255, 40));
            p.drawRoundedRect(QRectF(left, ys[i], width, h), h / 2, h / 2);
            p.setBrush(colors[i]);
            p.drawRoundedRect(QRectF(left, ys[i], width * fill[i], h), h / 2, h / 2);
        }
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

} // namespace style
