#include "MainWindow.h"

#include "ConnectDialog.h"
#include "Style.h"
#include "core/TaskStore.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QTextBrowser>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace {

enum Column { ColTitle, ColAgent, ColStatus, ColProgress, ColUpdated, ColCount };
constexpr int IdRole = Qt::UserRole;
constexpr int ProgressRole = Qt::UserRole + 1;
constexpr int ProgressTextRole = Qt::UserRole + 2;
constexpr int ProgressColorRole = Qt::UserRole + 3;
constexpr int SubtitleRole = Qt::UserRole + 4;
constexpr int StaleMinutes = 10;

// Paints a compact progress bar inside the tree's progress column.
class ProgressDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        opt.text.clear();
        const QWidget *w = opt.widget;
        QStyle *st = w ? w->style() : QApplication::style();
        st->drawControl(QStyle::CE_ItemViewItem, &opt, p, w);

        const double v = index.data(ProgressRole).toDouble();
        const QString text = index.data(ProgressTextRole).toString();
        const QRect r = option.rect.adjusted(6, 4, -6, -4);
        if (v < 0) {
            p->save();
            p->setPen(option.palette.color(QPalette::Disabled, QPalette::Text));
            p->drawText(r, Qt::AlignCenter, text.isEmpty() ? QStringLiteral("—") : text);
            p->restore();
            return;
        }
        // Flat rounded bar: consistent across styles and readable in light and dark themes.
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const int textW = option.fontMetrics.horizontalAdvance(text) + 8;
        const qreal barW = qBound(24.0, qreal(r.width() - textW), 90.0);
        const QRectF bar(r.left(), r.center().y() - 3.5, barW, 7);
        QColor track = option.palette.color(QPalette::Text);
        track.setAlpha(40);
        p->setPen(Qt::NoPen);
        p->setBrush(track);
        p->drawRoundedRect(bar, 3.5, 3.5);
        QRectF fill = bar;
        fill.setWidth(qMax(bar.height(), bar.width() * v / 100.0));
        if (v > 0) {
            p->setBrush(index.data(ProgressColorRole).value<QColor>());
            p->drawRoundedRect(fill, 3.5, 3.5);
        }
        p->setPen(option.state & QStyle::State_Selected ? option.palette.color(QPalette::HighlightedText)
                                                         : option.palette.color(QPalette::Text));
        const QRectF textRect(bar.right() + 6, r.top(), r.right() - bar.right() - 6, r.height());
        p->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, text);
        p->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize s = QStyledItemDelegate::sizeHint(option, index);
        s.setWidth(qMax(s.width(), 170));
        return s;
    }
};

// Draws the task title, then what the agent is doing right now in a dimmer color.
class TitleDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(p, option, index);
        const QString sub = index.data(SubtitleRole).toString();
        if (sub.isEmpty())
            return;
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QWidget *w = opt.widget;
        QStyle *st = w ? w->style() : QApplication::style();
        const QRect textRect = st->subElementRect(QStyle::SE_ItemViewItemText, &opt, w);
        const int titleW = QFontMetrics(opt.font).horizontalAdvance(opt.text) + 10;
        const QRect subRect = textRect.adjusted(titleW, 0, -2, 0);
        if (subRect.width() < 40)
            return;
        QColor c = option.state & QStyle::State_Selected ? option.palette.color(QPalette::HighlightedText)
                                                         : option.palette.color(QPalette::Text);
        c.setAlpha(120);
        p->save();
        p->setPen(c);
        p->setFont(option.font);
        p->drawText(subRect, Qt::AlignVCenter | Qt::AlignLeft,
                    option.fontMetrics.elidedText(sub, Qt::ElideRight, subRect.width()));
        p->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize s = QStyledItemDelegate::sizeHint(option, index);
        s.setHeight(s.height() + 6); // a little air between rows
        return s;
    }
};

QString progressText(const Task &t, double p)
{
    if (p < 0)
        return QString();
    const QString pct = QString::number(int(p + 0.5)) + QLatin1Char('%');
    if (t.stepsTotal > 0)
        return QStringLiteral("%1/%2 · %3").arg(t.stepsDone).arg(t.stepsTotal).arg(pct);
    return pct;
}

QString escapeMultiline(const QString &s)
{
    QString e = s.toHtmlEscaped();
    e.replace(QLatin1Char('\n'), QLatin1String("<br>"));
    return e;
}

QString shortTime(const QDateTime &utc)
{
    const QDateTime l = utc.toLocalTime();
    if (l.date() == QDate::currentDate())
        return l.toString(QStringLiteral("HH:mm:ss"));
    return l.toString(QStringLiteral("MM-dd HH:mm"));
}

QString fullTime(const QDateTime &utc)
{
    return utc.isValid() ? utc.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QString();
}

bool isStale(const Task &t)
{
    return t.status == TaskStatus::Running && t.updatedAt.isValid()
           && t.updatedAt.secsTo(QDateTime::currentDateTimeUtc()) > StaleMinutes * 60;
}

} // namespace

MainWindow::MainWindow(TaskStore *store, ServerInfo info, QWidget *parent)
    : QMainWindow(parent), m_store(store), m_info(std::move(info))
{
    setWindowTitle(QStringLiteral("Agent Logboard"));
    setWindowIcon(style::appIcon());
    buildUi();
    populate();

    connect(m_store, &TaskStore::taskAdded, this, &MainWindow::onTaskAdded);
    connect(m_store, &TaskStore::taskUpdated, this, &MainWindow::onTaskUpdated);
    connect(m_store, &TaskStore::taskRemoved, this, &MainWindow::onTaskRemoved);

    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &MainWindow::refreshRelativeTimes);
    timer->start(15000);

    QSettings s;
    if (!restoreGeometry(s.value(QStringLiteral("window/geometry")).toByteArray()))
        resize(1240, 760);
    m_splitter->restoreState(s.value(QStringLiteral("window/splitter")).toByteArray());
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    QSettings s;
    s.setValue(QStringLiteral("window/geometry"), saveGeometry());
    s.setValue(QStringLiteral("window/splitter"), m_splitter->saveState());
    s.setValue(QStringLiteral("filter/hideFinished"), m_hideFinished->isChecked());
    QMainWindow::closeEvent(e);
}

// ------------------------------------------------------------------ UI construction

void MainWindow::buildUi()
{
    // Menu
    QMenu *board = menuBar()->addMenu(tr("&Board"));
    QAction *connectAct = board->addAction(tr("&Connect agents…"), this, &MainWindow::showConnectDialog);
    connectAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
    board->addAction(tr("Open agent &guide in browser"), this, [this] {
        QDesktopServices::openUrl(QUrl(m_info.baseUrl + QStringLiteral("/")));
    });
    board->addAction(tr("Copy agent &instructions"), this, [this] {
        QApplication::clipboard()->setText(ConnectDialog::agentInstructions(m_info));
        statusBar()->showMessage(tr("Agent instructions copied. Paste them into AGENTS.md / CLAUDE.md / GEMINI.md."), 6000);
    });
    board->addSeparator();
    board->addAction(tr("Clear &finished tasks…"), this, &MainWindow::clearFinished);
    board->addSeparator();
    QAction *quit = board->addAction(tr("&Quit"), qApp, &QApplication::quit);
    quit->setShortcut(QKeySequence::Quit);
    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About Agent Logboard"), this, &MainWindow::showAbout);

    // Toolbar with filters
    QToolBar *tb = addToolBar(tr("Filters"));
    tb->setObjectName(QStringLiteral("filters"));
    tb->setMovable(false);
    tb->setStyleSheet(QStringLiteral("QToolBar { spacing: 6px; padding: 4px; }"));
    m_search = new QLineEdit(tb);
    m_search->setPlaceholderText(tr("Search tasks…"));
    m_search->setClearButtonEnabled(true);
    m_search->setMaximumWidth(280);
    m_search->setMinimumWidth(180);
    tb->addWidget(m_search);
    m_agentFilter = new QComboBox(tb);
    m_agentFilter->setMinimumContentsLength(12);
    m_agentFilter->addItem(tr("All agents"));
    tb->addWidget(m_agentFilter);
    m_statusFilter = new QComboBox(tb);
    m_statusFilter->addItem(tr("All statuses"));
    m_statusFilter->addItem(tr("Active"));
    m_statusFilter->addItem(tr("Needs attention"));
    for (int i = 0; i <= int(TaskStatus::Cancelled); ++i)
        m_statusFilter->addItem(style::statusIcon(TaskStatus(i)), style::statusLabel(TaskStatus(i)));
    tb->addWidget(m_statusFilter);
    m_hideFinished = new QCheckBox(tr("Hide finished"), tb);
    m_hideFinished->setChecked(QSettings().value(QStringLiteral("filter/hideFinished"), false).toBool());
    tb->addWidget(m_hideFinished);
    auto *spacer = new QWidget(tb);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);
    auto *connectBtn = new QToolButton(tb);
    connectBtn->setDefaultAction(connectAct);
    connectBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    tb->addWidget(connectBtn);

    connect(m_search, &QLineEdit::textChanged, this, &MainWindow::applyFilters);
    connect(m_agentFilter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::applyFilters);
    connect(m_statusFilter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &MainWindow::applyFilters);
    connect(m_hideFinished, &QCheckBox::toggled, this, &MainWindow::applyFilters);

    // Task tree
    m_tree = new QTreeWidget(this);
    m_tree->setColumnCount(ColCount);
    m_tree->setHeaderLabels({tr("Task"), tr("Agent"), tr("Status"), tr("Progress"), tr("Updated")});
    m_tree->setUniformRowHeights(true);
    m_tree->setAlternatingRowColors(true);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setItemDelegateForColumn(ColTitle, new TitleDelegate(m_tree));
    m_tree->setItemDelegateForColumn(ColProgress, new ProgressDelegate(m_tree));
    m_tree->setIconSize(QSize(14, 14));
    QHeaderView *hv = m_tree->header();
    hv->setStretchLastSection(false);
    hv->setSectionResizeMode(ColTitle, QHeaderView::Stretch);
    hv->setSectionResizeMode(ColAgent, QHeaderView::Interactive);
    hv->setSectionResizeMode(ColStatus, QHeaderView::Interactive);
    hv->setSectionResizeMode(ColProgress, QHeaderView::Interactive);
    hv->setSectionResizeMode(ColUpdated, QHeaderView::Interactive);
    m_tree->setColumnWidth(ColAgent, 100);
    m_tree->setColumnWidth(ColStatus, 80);
    m_tree->setColumnWidth(ColProgress, 160);
    m_tree->setColumnWidth(ColUpdated, 72);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] { refreshDetails(); });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, &MainWindow::showContextMenu);

    auto *detail = new QWidget(this);
    buildDetailPanel(detail);

    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->addWidget(m_tree);
    m_splitter->addWidget(detail);
    m_splitter->setStretchFactor(0, 3);
    m_splitter->setStretchFactor(1, 2);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setSizes({800, 440});
    setCentralWidget(m_splitter);

    // Status bar
    m_serverLabel = new QLabel(this);
    m_serverLabel->setTextFormat(Qt::RichText);
    m_serverLabel->setText(tr("<span style='color:%1'>●</span> Listening on <b>%2</b> &nbsp;·&nbsp; MCP <b>%3</b>%4")
                               .arg(style::statusColor(TaskStatus::Done).name(), m_info.baseUrl, m_info.mcpUrl,
                                    m_info.token.isEmpty() ? QString() : tr(" &nbsp;·&nbsp; token required")));
    m_countLabel = new QLabel(this);
    statusBar()->addWidget(m_serverLabel);
    statusBar()->addPermanentWidget(m_countLabel);
}

void MainWindow::buildDetailPanel(QWidget *panel)
{
    auto *outer = new QVBoxLayout(panel);
    outer->setContentsMargins(0, 0, 0, 0);
    m_detailStack = new QStackedWidget(panel);
    outer->addWidget(m_detailStack);

    // Page 0: nothing selected / empty board.
    m_emptyHint = new QLabel(m_detailStack);
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setWordWrap(true);
    m_emptyHint->setTextFormat(Qt::RichText);
    m_emptyHint->setTextInteractionFlags(Qt::TextBrowserInteraction);
    m_emptyHint->setOpenExternalLinks(true);
    m_emptyHint->setContentsMargins(24, 24, 24, 24);
    m_detailStack->addWidget(m_emptyHint);

    // Page 1: task details.
    auto *page = new QWidget(m_detailStack);
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(14, 12, 14, 10);
    lay->setSpacing(8);

    m_title = new QLabel(page);
    QFont tf = m_title->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.35);
    tf.setBold(true);
    m_title->setFont(tf);
    m_title->setWordWrap(true);
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lay->addWidget(m_title);

    auto *metaRow = new QHBoxLayout;
    metaRow->setSpacing(8);
    m_statusBadge = new QLabel(page);
    m_statusBadge->setAlignment(Qt::AlignCenter);
    metaRow->addWidget(m_statusBadge);
    m_meta = new QLabel(page);
    m_meta->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_meta->setWordWrap(true);
    metaRow->addWidget(m_meta, 1);
    lay->addLayout(metaRow);

    m_progress = new QProgressBar(page);
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(true);
    m_progress->setFixedHeight(18);
    lay->addWidget(m_progress);

    m_step = new QLabel(page);
    m_step->setWordWrap(true);
    m_step->setTextFormat(Qt::RichText);
    m_step->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lay->addWidget(m_step);

    m_resultLabel = new QLabel(page);
    m_resultLabel->setWordWrap(true);
    m_resultLabel->setTextFormat(Qt::RichText);
    m_resultLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_resultLabel->setFrameShape(QFrame::StyledPanel);
    m_resultLabel->setContentsMargins(8, 6, 8, 6);
    lay->addWidget(m_resultLabel);

    m_extra = new QLabel(page);
    m_extra->setWordWrap(true);
    m_extra->setTextFormat(Qt::RichText);
    m_extra->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lay->addWidget(m_extra);

    auto *vsplit = new QSplitter(Qt::Vertical, page);
    m_desc = new QTextBrowser(vsplit);
    m_desc->setOpenExternalLinks(true);
    m_desc->setPlaceholderText(tr("No description"));
    auto *logBox = new QWidget(vsplit);
    auto *logLay = new QVBoxLayout(logBox);
    logLay->setContentsMargins(0, 4, 0, 0);
    logLay->setSpacing(4);
    auto *logTitle = new QLabel(tr("<b>Activity</b>"), logBox);
    logLay->addWidget(logTitle);
    m_logView = new QTextBrowser(logBox);
    m_logView->setOpenExternalLinks(true);
    logLay->addWidget(m_logView, 1);
    vsplit->addWidget(m_desc);
    vsplit->addWidget(logBox);
    vsplit->setStretchFactor(0, 1);
    vsplit->setStretchFactor(1, 3);
    vsplit->setChildrenCollapsible(false);
    lay->addWidget(vsplit, 1);

    auto *noteRow = new QHBoxLayout;
    m_noteEdit = new QLineEdit(page);
    m_noteEdit->setPlaceholderText(tr("Note for the agent — delivered with its next update…"));
    m_noteButton = new QPushButton(tr("Send note"), page);
    noteRow->addWidget(m_noteEdit, 1);
    noteRow->addWidget(m_noteButton);
    lay->addLayout(noteRow);
    connect(m_noteEdit, &QLineEdit::returnPressed, this, &MainWindow::sendNote);
    connect(m_noteButton, &QPushButton::clicked, this, &MainWindow::sendNote);

    auto *actions = new QHBoxLayout;
    m_statusButton = new QToolButton(page);
    m_statusButton->setText(tr("Set status"));
    m_statusButton->setPopupMode(QToolButton::InstantPopup);
    m_statusButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto *statusMenu = new QMenu(m_statusButton);
    for (int i = 0; i <= int(TaskStatus::Cancelled); ++i) {
        const TaskStatus s = TaskStatus(i);
        statusMenu->addAction(style::statusIcon(s), style::statusLabel(s), this, [this, s] {
            setStatusOf(selectedId(), s);
        });
    }
    m_statusButton->setMenu(statusMenu);
    m_deleteButton = new QPushButton(tr("Delete"), page);
    connect(m_deleteButton, &QPushButton::clicked, this, [this] { deleteTask(selectedId()); });
    actions->addWidget(m_statusButton);
    actions->addStretch(1);
    actions->addWidget(m_deleteButton);
    lay->addLayout(actions);

    m_detailStack->addWidget(page);
}

// ------------------------------------------------------------------ tree maintenance

void MainWindow::populate()
{
    m_tree->setUpdatesEnabled(false);
    for (qint64 id : m_store->ids()) {
        ensureItem(id);
        if (const Task *t = m_store->find(id))
            m_lastStatus.insert(id, t->status);
    }
    m_tree->setUpdatesEnabled(true);
    refreshAgentFilter();
    applyFilters();
    updateStatusBar();
    refreshDetails();
}

QTreeWidgetItem *MainWindow::ensureItem(qint64 id)
{
    const Task *t = m_store->find(id);
    if (!t)
        return nullptr;
    QTreeWidgetItem *item = m_items.value(id);
    QTreeWidgetItem *wantParent = t->parentId ? ensureItem(t->parentId) : nullptr;
    if (!item) {
        item = new QTreeWidgetItem;
        item->setData(ColTitle, IdRole, id);
        m_items.insert(id, item);
        if (wantParent)
            wantParent->addChild(item);
        else
            m_tree->insertTopLevelItem(0, item); // newest first
        item->setExpanded(true);
        if (wantParent)
            wantParent->setExpanded(true);
    } else if (item->parent() != wantParent) {
        // Re-parented by an update.
        const bool wasCurrent = m_tree->currentItem() == item;
        if (QTreeWidgetItem *old = item->parent())
            old->removeChild(item);
        else
            m_tree->takeTopLevelItem(m_tree->indexOfTopLevelItem(item));
        if (wantParent)
            wantParent->addChild(item);
        else
            m_tree->insertTopLevelItem(0, item);
        item->setExpanded(true);
        if (wasCurrent)
            m_tree->setCurrentItem(item);
    }
    updateItem(item, *t);
    return item;
}

void MainWindow::updateItem(QTreeWidgetItem *it, const Task &t)
{
    const QColor sc = style::statusColor(t.status);
    it->setText(ColTitle, t.title);
    it->setIcon(ColTitle, style::statusIcon(t.status));
    QString tip = QStringLiteral("#%1 %2").arg(t.id).arg(t.title.toHtmlEscaped());
    if (!t.currentStep.isEmpty())
        tip += QStringLiteral("<br><i>%1</i>").arg(t.currentStep.toHtmlEscaped());
    it->setToolTip(ColTitle, tip);
    // Secondary text: what is happening now, or why it failed.
    QString sub;
    if (!taskstatus::isFinished(t.status))
        sub = t.currentStep;
    else if (t.status == TaskStatus::Failed)
        sub = t.result;
    it->setData(ColTitle, SubtitleRole, sub.section(QLatin1Char('\n'), 0, 0));
    QFont f = m_tree->font();
    f.setStrikeOut(t.status == TaskStatus::Cancelled);
    f.setBold(t.status == TaskStatus::Blocked || t.pendingUserNotes() > 0);
    it->setFont(ColTitle, f);
    const QBrush dim = m_tree->palette().brush(QPalette::Disabled, QPalette::Text);
    it->setForeground(ColTitle, t.status == TaskStatus::Cancelled ? dim : m_tree->palette().brush(QPalette::Text));

    it->setText(ColAgent, t.agent);
    it->setText(ColStatus, style::statusLabel(t.status));
    it->setForeground(ColStatus, sc);

    bool derived = false;
    const double p = m_store->effectiveProgress(t, &derived);
    it->setData(ColProgress, ProgressRole, p);
    it->setData(ColProgress, ProgressTextRole, progressText(t, p));
    it->setData(ColProgress, ProgressColorRole, sc);
    it->setToolTip(ColProgress, derived ? tr("Average of subtasks") : QString());

    it->setText(ColUpdated, style::relativeTime(t.updatedAt));
    const bool stale = isStale(t);
    it->setForeground(ColUpdated, stale ? QBrush(style::statusColor(TaskStatus::Blocked)) : m_tree->palette().brush(QPalette::Text));
    it->setToolTip(ColUpdated, stale ? tr("Running, but no update for over %1 minutes").arg(StaleMinutes)
                                     : fullTime(t.updatedAt));
}

void MainWindow::updateAncestors(qint64 id)
{
    const Task *t = m_store->find(id);
    int guard = 0;
    while (t && t->parentId && guard++ < 1000) {
        const Task *p = m_store->find(t->parentId);
        if (!p)
            break;
        if (QTreeWidgetItem *it = m_items.value(p->id))
            updateItem(it, *p);
        t = p;
    }
}

void MainWindow::onTaskAdded(qint64 id)
{
    ensureItem(id);
    updateAncestors(id);
    if (const Task *t = m_store->find(id))
        m_lastStatus.insert(id, t->status);
    refreshAgentFilter();
    applyFilters();
    updateStatusBar();
    if (!m_tree->currentItem())
        m_tree->setCurrentItem(m_items.value(id));
    else
        refreshDetails();
}

void MainWindow::onTaskUpdated(qint64 id)
{
    const Task *t = m_store->find(id);
    if (!t)
        return;
    ensureItem(id);
    updateAncestors(id);

    const TaskStatus before = m_lastStatus.value(id, t->status);
    m_lastStatus.insert(id, t->status);
    if (before != t->status && (t->status == TaskStatus::Blocked || t->status == TaskStatus::Failed)) {
        QApplication::alert(this);
        statusBar()->showMessage(tr("Task #%1 is %2: %3").arg(t->id).arg(style::statusLabel(t->status).toLower(), t->title), 10000);
    }
    refreshAgentFilter();
    applyFilters();
    updateStatusBar();
    if (selectedId() == id || (t->parentId && selectedId() == t->parentId))
        refreshDetails();
}

void MainWindow::onTaskRemoved(qint64 id)
{
    QTreeWidgetItem *item = m_items.take(id);
    m_lastStatus.remove(id);
    if (item) {
        // Children are removed first by the store, but be defensive about stale pointers.
        QList<QTreeWidgetItem *> stack{item};
        while (!stack.isEmpty()) {
            QTreeWidgetItem *x = stack.takeLast();
            for (int i = 0; i < x->childCount(); ++i) {
                QTreeWidgetItem *c = x->child(i);
                m_items.remove(c->data(ColTitle, IdRole).toLongLong());
                stack.append(c);
            }
        }
        delete item;
    }
    scheduleFullRefresh();
}

void MainWindow::scheduleFullRefresh()
{
    // Deleting a subtree emits one signal per task; coalesce the expensive refresh.
    if (m_refreshPending)
        return;
    m_refreshPending = true;
    QTimer::singleShot(0, this, [this] {
        m_refreshPending = false;
        for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it)
            if (const Task *t = m_store->find(it.key()))
                updateItem(it.value(), *t); // parents' derived progress may have changed
        refreshAgentFilter();
        applyFilters();
        updateStatusBar();
        refreshDetails();
    });
}

// ------------------------------------------------------------------ filtering

bool MainWindow::matchesFilter(const Task &t) const
{
    const QString q = m_search->text().trimmed();
    if (!q.isEmpty()) {
        const bool idMatch = q.startsWith(QLatin1Char('#')) && q.mid(1) == QString::number(t.id);
        if (!idMatch && !t.title.contains(q, Qt::CaseInsensitive) && !t.agent.contains(q, Qt::CaseInsensitive)
            && !t.currentStep.contains(q, Qt::CaseInsensitive) && !t.description.contains(q, Qt::CaseInsensitive)
            && !t.tags.contains(q, Qt::CaseInsensitive))
            return false;
    }
    if (m_agentFilter->currentIndex() > 0 && t.agent != m_agentFilter->currentText())
        return false;
    const int sf = m_statusFilter->currentIndex();
    if (sf == 1 && taskstatus::isFinished(t.status))
        return false;
    if (sf == 2 && t.status != TaskStatus::Blocked && t.status != TaskStatus::Failed)
        return false;
    if (sf >= 3 && int(t.status) != sf - 3)
        return false;
    if (m_hideFinished->isChecked() && taskstatus::isFinished(t.status))
        return false;
    return true;
}

bool MainWindow::applyFilterRec(QTreeWidgetItem *item)
{
    bool anyChild = false;
    for (int i = 0; i < item->childCount(); ++i)
        anyChild = applyFilterRec(item->child(i)) || anyChild;
    const Task *t = m_store->find(item->data(ColTitle, IdRole).toLongLong());
    const bool visible = anyChild || (t && matchesFilter(*t));
    item->setHidden(!visible);
    return visible;
}

void MainWindow::applyFilters()
{
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        applyFilterRec(m_tree->topLevelItem(i));
}

void MainWindow::refreshAgentFilter()
{
    const QStringList agents = m_store->agents();
    QStringList current;
    for (int i = 1; i < m_agentFilter->count(); ++i)
        current << m_agentFilter->itemText(i);
    if (current == agents)
        return;
    const QString selected = m_agentFilter->currentIndex() > 0 ? m_agentFilter->currentText() : QString();
    QSignalBlocker block(m_agentFilter);
    while (m_agentFilter->count() > 1)
        m_agentFilter->removeItem(1);
    m_agentFilter->addItems(agents);
    const int idx = selected.isEmpty() ? 0 : m_agentFilter->findText(selected);
    m_agentFilter->setCurrentIndex(qMax(0, idx));
}

// ------------------------------------------------------------------ details

qint64 MainWindow::selectedId() const
{
    QTreeWidgetItem *it = m_tree->currentItem();
    return it ? it->data(ColTitle, IdRole).toLongLong() : 0;
}

void MainWindow::refreshDetails()
{
    const Task *t = m_store->find(selectedId());
    if (!t) {
        m_shownId = 0;
        if (m_store->count() == 0) {
            m_emptyHint->setText(tr(
                "<h2>No tasks yet</h2>"
                "<p>Agents report their work here through MCP or a simple REST API.</p>"
                "<p>MCP endpoint: <code>%1</code><br>REST API: <code>%2/api/tasks</code><br>"
                "Guide for agents: <a href=\"%2/\">%2/</a></p>"
                "<p>Use <b>Board › Connect agents…</b> (Ctrl+K) for ready-made setup snippets "
                "for Claude Code, Codex, Gemini CLI, Cursor and others.</p>")
                                     .arg(m_info.mcpUrl, m_info.baseUrl));
        } else {
            m_emptyHint->setText(tr("<p style='color:gray'>Select a task to see its details and activity.</p>"));
        }
        m_detailStack->setCurrentIndex(0);
        return;
    }
    m_detailStack->setCurrentIndex(1);
    const bool newTask = m_shownId != t->id;
    m_shownId = t->id;

    m_title->setText(t->title);
    const QColor sc = style::statusColor(t->status);
    m_statusBadge->setText(style::statusLabel(t->status));
    m_statusBadge->setStyleSheet(QStringLiteral("QLabel { background:%1; color:white; border-radius:9px; "
                                                "padding:2px 10px; font-weight:600; }").arg(sc.name()));

    QStringList meta;
    meta << QStringLiteral("#%1").arg(t->id) << t->agent;
    if (t->parentId)
        if (const Task *p = m_store->find(t->parentId))
            meta << tr("subtask of #%1").arg(p->id);
    if (t->startedAt.isValid())
        meta << tr("started %1").arg(shortTime(t->startedAt));
    if (t->finishedAt.isValid())
        meta << tr("finished %1").arg(shortTime(t->finishedAt));
    meta << tr("updated %1").arg(style::relativeTime(t->updatedAt));
    m_meta->setText(meta.join(QStringLiteral("  ·  ")));
    m_meta->setToolTip(tr("Created %1\nUpdated %2").arg(fullTime(t->createdAt), fullTime(t->updatedAt)));

    bool derived = false;
    const double p = m_store->effectiveProgress(*t, &derived);
    if (p < 0 && t->status == TaskStatus::Running) {
        m_progress->setRange(0, 0); // busy indicator
    } else {
        m_progress->setRange(0, 1000);
        m_progress->setValue(int(qMax(0.0, p) * 10));
        QString fmt = p < 0 ? tr("no progress reported") : progressText(*t, p);
        if (derived)
            fmt += tr(" (from subtasks)");
        m_progress->setFormat(fmt);
    }
    QPalette pal = m_progress->palette();
    pal.setColor(QPalette::Highlight, sc);
    m_progress->setPalette(pal);

    if (!t->currentStep.isEmpty() && !taskstatus::isFinished(t->status)) {
        m_step->setText(tr("<span style='color:gray'>Now:</span> %1").arg(t->currentStep.toHtmlEscaped()));
        m_step->show();
    } else {
        m_step->hide();
    }
    if (!t->result.isEmpty()) {
        m_resultLabel->setText(tr("<b style='color:%1'>%2</b><br>%3")
                                   .arg(sc.name(), t->status == TaskStatus::Failed ? tr("Error") : tr("Result"),
                                        escapeMultiline(t->result)));
        m_resultLabel->show();
    } else {
        m_resultLabel->hide();
    }

    QStringList extra;
    if (!t->tags.isEmpty())
        extra << tr("<span style='color:gray'>Tags:</span> %1").arg(t->tags.join(QStringLiteral(", ")).toHtmlEscaped());
    if (!t->metadata.isEmpty()) {
        QStringList kv;
        for (auto i = t->metadata.begin(); i != t->metadata.end(); ++i) {
            const QJsonValue jv = i.value();
            QString v;
            if (jv.isObject())
                v = QString::fromUtf8(QJsonDocument(jv.toObject()).toJson(QJsonDocument::Compact));
            else if (jv.isArray())
                v = QString::fromUtf8(QJsonDocument(jv.toArray()).toJson(QJsonDocument::Compact));
            else
                v = jv.toVariant().toString();
            kv << QStringLiteral("%1=<code>%2</code>").arg(i.key().toHtmlEscaped(), v.left(200).toHtmlEscaped());
        }
        extra << tr("<span style='color:gray'>Metadata:</span> %1").arg(kv.join(QStringLiteral(", ")));
    }
    const QList<qint64> kids = m_store->childrenOf(t->id);
    if (!kids.isEmpty()) {
        int done = 0;
        for (qint64 k : kids)
            if (const Task *c = m_store->find(k))
                done += taskstatus::isFinished(c->status) ? 1 : 0;
        extra << tr("<span style='color:gray'>Subtasks:</span> %1 of %2 finished").arg(done).arg(kids.size());
    }
    m_extra->setText(extra.join(QStringLiteral("<br>")));
    m_extra->setVisible(!extra.isEmpty());

    if (newTask || m_desc->property("src").toString() != t->description) {
        m_desc->setProperty("src", t->description);
        m_desc->setMarkdown(t->description);
    }
    m_desc->setVisible(!t->description.isEmpty());

    // Activity log
    QScrollBar *sb = m_logView->verticalScrollBar();
    const bool atBottom = newTask || sb->value() >= sb->maximum() - 4;
    const QString gray = QStringLiteral("#8a9199");
    QString html = QStringLiteral("<table width='100%' cellspacing='0' cellpadding='3'>");
    const int n = t->logs.size();
    const int from = qMax(0, n - 500);
    if (from > 0)
        html += tr("<tr><td colspan='3' style='color:%1'>… %2 earlier entries not shown</td></tr>").arg(gray).arg(from);
    for (int i = from; i < n; ++i) {
        const LogEntry &e = t->logs.at(i);
        QString badge;
        QString msg = escapeMultiline(e.message);
        if (e.source == QLatin1String("user")) {
            badge = QStringLiteral("<span style='color:#8e44ad;font-weight:600'>YOU</span>");
            msg += e.delivered ? tr(" <span style='color:%1'>✓ delivered</span>").arg(gray)
                               : tr(" <span style='color:%1'><i>waiting for the agent…</i></span>").arg(gray);
        } else if (e.source == QLatin1String("system")) {
            badge = QStringLiteral("<span style='color:%1'>•</span>").arg(style::levelColor(e.level).name());
            msg = QStringLiteral("<span style='color:%1'>%2</span>").arg(gray, msg);
        } else {
            badge = QStringLiteral("<span style='color:%1;font-weight:600'>%2</span>")
                        .arg(style::levelColor(e.level).name(), e.level.toUpper());
        }
        html += QStringLiteral("<tr><td width='1%' style='color:%1;white-space:nowrap'>%2</td>"
                               "<td width='1%' style='white-space:nowrap'>%3</td><td>%4</td></tr>")
                    .arg(gray, shortTime(e.ts), badge, msg);
    }
    html += QStringLiteral("</table>");
    m_logView->setHtml(html);
    if (atBottom)
        sb->setValue(sb->maximum());
    m_shownLogCount = n;
}

void MainWindow::refreshRelativeTimes()
{
    for (auto it = m_items.constBegin(); it != m_items.constEnd(); ++it) {
        if (const Task *t = m_store->find(it.key())) {
            it.value()->setText(ColUpdated, style::relativeTime(t->updatedAt));
            const bool stale = isStale(*t);
            it.value()->setForeground(ColUpdated, stale ? QBrush(style::statusColor(TaskStatus::Blocked))
                                                        : m_tree->palette().brush(QPalette::Text));
        }
    }
    if (const Task *t = m_store->find(selectedId())) {
        Q_UNUSED(t)
        // Only the "updated ..." text changes; avoid rebuilding the log view.
        const int keep = m_shownLogCount;
        QScrollBar *sb = m_logView->verticalScrollBar();
        const int pos = sb->value();
        refreshDetails();
        if (keep == m_shownLogCount)
            sb->setValue(pos);
    }
}

void MainWindow::updateStatusBar()
{
    int active = 0, running = 0, attention = 0;
    for (qint64 id : m_store->ids()) {
        const Task *t = m_store->find(id);
        if (!taskstatus::isFinished(t->status))
            ++active;
        if (t->status == TaskStatus::Running)
            ++running;
        if (t->status == TaskStatus::Blocked || t->status == TaskStatus::Failed)
            ++attention;
    }
    QString text = tr("%1 tasks · %2 active").arg(m_store->count()).arg(active);
    if (attention)
        text += tr(" · <span style='color:%1;font-weight:600'>%2 need attention</span>")
                    .arg(style::statusColor(TaskStatus::Blocked).name())
                    .arg(attention);
    m_countLabel->setText(text);
    setWindowTitle(running ? tr("Agent Logboard — %1 running").arg(running) : QStringLiteral("Agent Logboard"));
}

// ------------------------------------------------------------------ user actions

void MainWindow::setStatusOf(qint64 id, TaskStatus s)
{
    if (!m_store->find(id))
        return;
    m_store->update(id, [s](Task &t) { t.setStatus(s, QStringLiteral("user")); });
}

void MainWindow::deleteTask(qint64 id)
{
    const Task *t = m_store->find(id);
    if (!t)
        return;
    int descendants = 0;
    QList<qint64> stack = m_store->childrenOf(id);
    while (!stack.isEmpty()) {
        ++descendants;
        stack += m_store->childrenOf(stack.takeLast());
    }
    QString text = tr("Delete task #%1 “%2”?").arg(id).arg(t->title);
    if (descendants)
        text += tr("\n\nIts %n subtask(s) will be deleted too.", nullptr, descendants);
    if (QMessageBox::question(this, tr("Delete task"), text, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
        == QMessageBox::Yes)
        m_store->remove(id);
}

void MainWindow::clearFinished()
{
    // A subtree is removable when every task in it is finished.
    std::function<bool(qint64)> allFinished = [&](qint64 id) -> bool {
        const Task *t = m_store->find(id);
        if (!t || !taskstatus::isFinished(t->status))
            return false;
        for (qint64 c : m_store->childrenOf(id))
            if (!allFinished(c))
                return false;
        return true;
    };
    QList<qint64> roots;
    int total = 0;
    for (qint64 id : m_store->ids()) {
        const Task *t = m_store->find(id);
        const Task *parent = t->parentId ? m_store->find(t->parentId) : nullptr;
        // Topmost finished subtree: its parent (if any) is not itself fully finished.
        if (allFinished(id) && (!parent || !allFinished(parent->id))) {
            roots << id;
            QList<qint64> stack{id};
            while (!stack.isEmpty()) {
                ++total;
                stack += m_store->childrenOf(stack.takeLast());
            }
        }
    }
    if (roots.isEmpty()) {
        statusBar()->showMessage(tr("No finished tasks to clear."), 4000);
        return;
    }
    if (QMessageBox::question(this, tr("Clear finished tasks"),
                              tr("Delete %n finished task(s) (done, failed or cancelled)?", nullptr, total),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
        != QMessageBox::Yes)
        return;
    for (qint64 id : roots)
        m_store->remove(id);
}

void MainWindow::sendNote()
{
    const qint64 id = selectedId();
    const QString text = m_noteEdit->text().trimmed();
    if (!id || text.isEmpty())
        return;
    m_store->update(id, [&text](Task &t) {
        LogEntry e;
        e.ts = QDateTime::currentDateTimeUtc();
        e.source = QStringLiteral("user");
        e.level = QStringLiteral("info");
        e.message = text;
        e.delivered = false;
        t.addLog(e);
    });
    m_noteEdit->clear();
    statusBar()->showMessage(tr("Note queued. The agent receives it with its next update on task #%1.").arg(id), 6000);
}

void MainWindow::showContextMenu(const QPoint &pos)
{
    QTreeWidgetItem *item = m_tree->itemAt(pos);
    if (!item)
        return;
    const qint64 id = item->data(ColTitle, IdRole).toLongLong();
    m_tree->setCurrentItem(item);
    QMenu menu(this);
    QMenu *sm = menu.addMenu(tr("Set status"));
    for (int i = 0; i <= int(TaskStatus::Cancelled); ++i) {
        const TaskStatus s = TaskStatus(i);
        sm->addAction(style::statusIcon(s), style::statusLabel(s), this, [this, id, s] { setStatusOf(id, s); });
    }
    menu.addAction(tr("Copy task id"), this, [id] { QApplication::clipboard()->setText(QString::number(id)); });
    menu.addAction(tr("Copy URL"), this, [this, id] {
        QApplication::clipboard()->setText(QStringLiteral("%1/api/tasks/%2").arg(m_info.baseUrl).arg(id));
    });
    menu.addSeparator();
    menu.addAction(tr("Delete…"), this, [this, id] { deleteTask(id); });
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

void MainWindow::showConnectDialog()
{
    ConnectDialog dlg(m_info, this);
    dlg.exec();
}

void MainWindow::showAbout()
{
    QMessageBox::about(this, tr("About Agent Logboard"),
                       tr("<h3>Agent Logboard %1</h3>"
                          "<p>A local task board that any AI agent can report to, over MCP or REST.</p>"
                          "<p>API: <code>%2</code><br>Data: <code>%3</code></p>")
                           .arg(QStringLiteral(LOGBOARD_VERSION), m_info.baseUrl, m_info.dataFile.toHtmlEscaped()));
}
