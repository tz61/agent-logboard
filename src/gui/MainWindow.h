#pragma once

#include "AppInfo.h"
#include "core/Task.h"

#include <QHash>
#include <QMainWindow>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QTextBrowser;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class TaskStore;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    MainWindow(TaskStore *store, ServerInfo info, QWidget *parent = nullptr);

protected:
    void closeEvent(QCloseEvent *e) override;

private:
    void buildUi();
    void buildDetailPanel(QWidget *panel);
    void populate();

    void onTaskAdded(qint64 id);
    void onTaskUpdated(qint64 id);
    void onTaskRemoved(qint64 id);
    void scheduleFullRefresh();

    QTreeWidgetItem *ensureItem(qint64 id);
    void updateItem(QTreeWidgetItem *item, const Task &t);
    void updateAncestors(qint64 id);
    bool matchesFilter(const Task &t) const;
    bool applyFilterRec(QTreeWidgetItem *item);
    void applyFilters();
    void refreshAgentFilter();
    void refreshDetails();
    void refreshRelativeTimes();
    void updateStatusBar();

    qint64 selectedId() const;
    void setStatusOf(qint64 id, TaskStatus s);
    void deleteTask(qint64 id);
    void clearFinished();
    void sendNote();
    void showContextMenu(const QPoint &pos);
    void showConnectDialog();
    void showAbout();

    TaskStore *m_store;
    ServerInfo m_info;
    QHash<qint64, QTreeWidgetItem *> m_items;
    QHash<qint64, TaskStatus> m_lastStatus;

    QTreeWidget *m_tree = nullptr;
    QSplitter *m_splitter = nullptr;
    QLineEdit *m_search = nullptr;
    QComboBox *m_agentFilter = nullptr;
    QComboBox *m_statusFilter = nullptr;
    QCheckBox *m_hideFinished = nullptr;
    QLabel *m_serverLabel = nullptr;
    QLabel *m_countLabel = nullptr;

    QStackedWidget *m_detailStack = nullptr;
    QLabel *m_emptyHint = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_statusBadge = nullptr;
    QLabel *m_meta = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_step = nullptr;
    QLabel *m_resultLabel = nullptr;
    QTextBrowser *m_desc = nullptr;
    QLabel *m_extra = nullptr;
    QTextBrowser *m_logView = nullptr;
    QLineEdit *m_noteEdit = nullptr;
    QPushButton *m_noteButton = nullptr;
    QToolButton *m_statusButton = nullptr;
    QPushButton *m_deleteButton = nullptr;
    qint64 m_shownId = 0;
    int m_shownLogCount = -1;
    bool m_refreshPending = false;
};
