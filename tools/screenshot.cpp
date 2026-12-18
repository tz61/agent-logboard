// Developer tool: renders the Agent Logboard window for a data file into a PNG, without a display.
//
//   QT_QPA_PLATFORM=offscreen logboard-screenshot <tasks.json> <out.png> [task-id] [WxH] [connect]
//   QT_QPA_PLATFORM=offscreen logboard-screenshot --icons <dir>     (writes <dir>/hicolor/NxN/apps/*.png)
//
// Pass "connect" as the last argument to capture the Connect agents dialog instead.

#include "AppInfo.h"
#include "core/TaskStore.h"
#include "gui/ConnectDialog.h"
#include "gui/MainWindow.h"
#include "gui/Style.h"

#include <QApplication>
#include <QDir>
#include <QTimer>
#include <QTreeWidget>

#include <cstdio>

static int exportIcons(const QString &root)
{
    const QIcon icon = style::appIcon();
    for (const QSize &s : icon.availableSizes()) {
        const QString dir = QStringLiteral("%1/hicolor/%2x%2/apps").arg(root).arg(s.width());
        QDir().mkpath(dir);
        const QString file = dir + QStringLiteral("/agent-logboard.png");
        if (!icon.pixmap(s).save(file)) {
            std::fprintf(stderr, "FAILED %s\n", qPrintable(file));
            return 1;
        }
        std::fprintf(stderr, "saved %s\n", qPrintable(file));
    }
    return 0;
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("agent-logboard-screenshot"));
    QCoreApplication::setApplicationName(QStringLiteral("agent-logboard-screenshot"));
    const QStringList args = app.arguments();
    if (args.size() == 3 && args.at(1) == QLatin1String("--icons"))
        return exportIcons(args.at(2));
    if (args.size() < 3) {
        std::fprintf(stderr, "usage: logboard-screenshot <tasks.json> <out.png> [task-id] [WxH] [connect]\n");
        return 2;
    }
    TaskStore store(args.at(1));
    QString err;
    if (!store.load(&err)) {
        std::fprintf(stderr, "%s\n", qPrintable(err));
        return 1;
    }
    const qint64 select = args.size() > 3 ? args.at(3).toLongLong() : 0;
    QSize size(1240, 760);
    if (args.size() > 4) {
        const QStringList wh = args.at(4).split(QLatin1Char('x'));
        if (wh.size() == 2)
            size = QSize(wh.at(0).toInt(), wh.at(1).toInt());
    }
    const bool connectDlg = args.size() > 5 && args.at(5) == QLatin1String("connect");

    ServerInfo info;
    info.port = 8765;
    info.baseUrl = QStringLiteral("http://127.0.0.1:8765");
    info.mcpUrl = info.baseUrl + QStringLiteral("/mcp");
    info.bridgePath = QStringLiteral("/usr/local/bin/agent-logboard-mcp");
    info.dataFile = args.at(1);

    MainWindow w(&store, info);
    w.resize(size);
    w.show();
    if (select) {
        auto *tree = w.findChild<QTreeWidget *>();
        for (QTreeWidgetItemIterator it(tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toLongLong() == select)
                tree->setCurrentItem(*it);
    }
    ConnectDialog dlg(info, &w);
    if (connectDlg)
        dlg.show();
    QTimer::singleShot(400, &app, [&] {
        const QPixmap pm = connectDlg ? dlg.grab() : w.grab();
        const bool ok = pm.save(args.at(2));
        std::fprintf(stderr, "%s %s\n", ok ? "saved" : "FAILED to save", qPrintable(args.at(2)));
        app.exit(ok ? 0 : 1);
    });
    return app.exec();
}
