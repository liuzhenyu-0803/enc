// 目录扫描在工作线程串行执行；用户点选与绘图只接触已发布的覆盖摘要。
#include "main_window.h"
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

using enc::qt::MapView;

// 构建浏览工具栏、单元列表和地图视口，绑定双向点选。
MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent)
{
    setWindowTitle(tr("海图单元浏览器"));
    resize(1100, 720);
    workers_.setMaxThreadCount(1);

    auto* bar = addToolBar(tr("海图"));
    bar->setMovable(false);
    auto* open = bar->addAction(style()->standardIcon(QStyle::SP_DirOpenIcon), tr("打开海图目录"));
    open->setShortcut(QKeySequence::Open);
    refreshAction_ = bar->addAction(tr("刷新目录"));
    refreshAction_->setObjectName("refreshDirectoryAction");
    refreshAction_->setShortcut(Qt::Key_F5);
    refreshAction_->setEnabled(false);
    auto* fit = bar->addAction(tr("显示全部"));
    dayAction_ = bar->addAction(tr("日间海图"));
    dayAction_->setObjectName("dayChartAction");
    dayAction_->setCheckable(true);
    dayAction_->setChecked(true);
    dayAction_->setToolTip(tr("显示所选单元的日间岸线、陆地和水深区"));
    errorsAction_ = bar->addAction(tr("查看读取问题"));
    errorsAction_->setObjectName("catalogErrorsAction");
    errorsAction_->setEnabled(false);

    auto* splitter = new QSplitter(this);
    auto* side = new QWidget(splitter);
    auto* panel = new QVBoxLayout(side);
    panel->setContentsMargins(10, 10, 10, 10);
    list_ = new QTreeWidget(side);
    list_->setHeaderLabels({tr("海图单元"), tr("编图比例尺")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    panel->addWidget(list_);
    details_ = new QLabel(tr("点选覆盖区域或列表中的单元，查看属性。"), side);
    details_->setObjectName("cellDetails");
    details_->setTextFormat(Qt::PlainText);
    details_->setWordWrap(true);
    details_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    panel->addWidget(details_);
    dayStatus_ = new QLabel(side);
    dayStatus_->setObjectName("dayChartStatus");
    dayStatus_->setTextFormat(Qt::PlainText);
    dayStatus_->setWordWrap(true);
    panel->addWidget(dayStatus_);
    map_ = new MapView(splitter);
    splitter->addWidget(side);
    splitter->addWidget(map_);
    splitter->setSizes({240, 860});
    splitter->setStretchFactor(1, 1);
    setCentralWidget(splitter);

    directory_ = new QLabel(this);
    directory_->setTextFormat(Qt::PlainText);
    directory_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    summary_ = new QLabel(tr("请选择海图目录"), this);
    statusBar()->addWidget(directory_, 1);
    statusBar()->addPermanentWidget(summary_);
    connect(open, &QAction::triggered, this, [this] {
        const auto path = QFileDialog::getExistingDirectory(this, tr("打开 S-57 海图目录"));
        if (!path.isEmpty())
            openDirectory(path);
    });
    connect(refreshAction_, &QAction::triggered, this, [this] { openDirectory(currentDirectory_); });
    connect(fit, &QAction::triggered, this, [this] {
        selectCell(-1, false);
        details_->setText(tr("点选覆盖区域或列表中的单元，查看属性。"));
        map_->fitAll();
    });
    connect(dayAction_, &QAction::toggled, this, [this] {
        requestDayChart(list_->indexOfTopLevelItem(list_->currentItem()));
    });
    connect(errorsAction_, &QAction::triggered, this, &MainWindow::showErrors);
    connect(list_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item)
            selectCell(list_->indexOfTopLevelItem(item), false);
    });
    // 已选行在手动拖动地图后仍可通过再次单击或按回车定位。
    const auto locate = [this](QTreeWidgetItem* item) {
        if (item)
            selectCell(list_->indexOfTopLevelItem(item), true);
    };
    connect(list_, &QTreeWidget::itemClicked, this, locate);
    connect(list_, &QTreeWidget::itemActivated, this, locate);
    connect(map_, &MapView::cellPicked, this, [this](int index) { selectCell(index, false); });
    connect(map_, &MapView::coverageFramePainted, this, &MainWindow::recordFirstFrame);
}

// 关闭时让扫描尽快退出，等待工作线程释放 GDAL 资源。
MainWindow::~MainWindow()
{
    if (cancellation_)
        cancellation_->store(true);
    if (dayCancellation_)
        dayCancellation_->store(true);
    workers_.waitForDone();
}

// 同目录刷新按单元标识恢复选择。扫描期间移除旧版图层、摘要和错误。
void MainWindow::openDirectory(const QString& path)
{
    const QDir requested(path);
    const bool sameDirectory = !currentDirectory_.isEmpty() && requested == QDir(currentDirectory_);
    if (!sameDirectory)
        selectedCellId_.clear();
    currentDirectory_ = requested.absolutePath();
    refreshAction_->setEnabled(true);
    if (cancellation_)
        cancellation_->store(true);
    const auto token = std::make_shared<std::atomic_bool>(false);
    cancellation_ = token;
    elapsed_.start();
    awaitingFrame_ = false;
    clearDayChart();
    map_->setCatalog(nullptr, sameDirectory);
    catalog_.reset();
    list_->clear();
    details_->clear();
    directory_->setText(QDir::toNativeSeparators(currentDirectory_));
    directory_->setToolTip(directory_->text());
    summary_->setText(tr("正在读取覆盖边界…"));
    errorsAction_->setEnabled(false);
    errorsAction_->setText(tr("查看读取问题"));
    const auto dir = std::filesystem::u8path(currentDirectory_.toUtf8().toStdString());
    using Result = std::shared_ptr<enc::Catalog>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, token, sameDirectory, watcher] {
        watcher->deleteLater();
        if (token == cancellation_)
            showCatalog(watcher->result(), sameDirectory);
    });
    watcher->setFuture(QtConcurrent::run(&workers_, [dir, token] {
        return std::make_shared<enc::Catalog>(enc::readCatalog(dir, [token] { return token->load(); }));
    }));
}

// 一次发布已完成的边界与摘要，空目录及失败单元的原因可直接查看。
void MainWindow::showCatalog(std::shared_ptr<enc::Catalog> catalog, bool keepManualView)
{
    residentAfterScan_ = enc::residentDatasetCount();
    catalog_ = std::move(catalog);
    const QSignalBlocker blocker(list_);
    for (const auto& cell : catalog_->cells)
        new QTreeWidgetItem(list_, {QString::fromStdString(cell.id), tr("1:%1").arg(cell.scale)});
    const auto errorCount = static_cast<int>(catalog_->errors.size());
    errorsAction_->setEnabled(errorCount > 0);
    errorsAction_->setText(errorCount ? tr("读取问题（%1）").arg(errorCount) : tr("查看读取问题"));
    awaitingFrame_ = !catalog_->cells.empty();
    if (awaitingFrame_)
        summary_->setText(tr("%1 个单元已就绪").arg(catalog_->cells.size()));
    else
        summary_->setText(errorCount ? tr("海图读取失败，请查看读取问题") : tr("目录中没有 S-57 基础单元（.000）"));
    details_->setText(tr("点选覆盖区域或列表中的单元，查看属性。"));
    map_->setCatalog(catalog_.get(), keepManualView);
    if (!selectedCellId_.isEmpty()) {
        const auto matches = list_->findItems(selectedCellId_, Qt::MatchExactly);
        if (!matches.isEmpty()) {
            selectCell(list_->indexOfTopLevelItem(matches.front()), true, keepManualView);
        } else {
            details_->setText(tr("%1 本次未加载，当前未显示该单元。").arg(selectedCellId_));
        }
    } else if (catalog_->cells.size() == 1) {
        selectCell(0, true, keepManualView);
    } else if (catalog_->cells.empty()) {
        details_->setText(tr("当前没有显示海图单元。"));
    }
    if (errorCount == 1 && !list_->currentItem())
        dayStatus_->setText(QString::fromStdString(catalog_->errors.front()));
}

// 用实际首个覆盖帧的完成时间和 SDK 的活动数据集计数记录目录加载结果。
void MainWindow::recordFirstFrame()
{
    if (!awaitingFrame_ || !catalog_)
        return;
    awaitingFrame_ = false;
    summary_->setText(tr("%1 个单元   覆盖首帧 %2 ms   索引后驻留详细数据集 %3")
                      .arg(catalog_->cells.size()).arg(elapsed_.elapsed()).arg(residentAfterScan_));
}

// 在同一份目录摘要上联动列表与视口，地图点击只改变选中状态。
void MainWindow::selectCell(int index, bool locate, bool keepManualView)
{
    const QSignalBlocker blocker(list_);
    if (!catalog_ || index < 0 || static_cast<std::size_t>(index) >= catalog_->cells.size()) {
        selectedCellId_.clear();
        list_->setCurrentItem(nullptr);
        map_->focusCell(-1);
        clearDayChart();
        details_->setText(tr("此处没有可选的海图单元。"));
        return;
    }
    const auto& cell = catalog_->cells[static_cast<std::size_t>(index)];
    selectedCellId_ = QString::fromStdString(cell.id);
    list_->setCurrentItem(list_->topLevelItem(index));
    details_->setText(tr("单元  %1\n编图比例尺  1:%2\n版次  %3\n已应用更新号  %4")
                      .arg(selectedCellId_).arg(cell.scale).arg(cell.edition).arg(cell.update));
    if (locate)
        map_->focusCell(index, keepManualView);
    requestDayChart(index);
}

// 丢弃上一选区的异步读取和已绘制图层，防止目录切换后旧画面回写。
void MainWindow::clearDayChart()
{
    if (dayCancellation_)
        dayCancellation_->store(true);
    dayCancellation_.reset();
    dayIndex_ = -1;
    dayStatus_->clear();
    map_->setDayChart(-1, nullptr);
}

// 目录只持有覆盖摘要；在用户选择单元时解码该单元，平移与缩放复用绘制数据。
void MainWindow::requestDayChart(int index)
{
    if (!dayAction_->isChecked() || !catalog_ || index < 0 ||
        static_cast<std::size_t>(index) >= catalog_->cells.size()) {
        clearDayChart();
        return;
    }
    if (dayIndex_ == index)
        return;
    clearDayChart();
    dayIndex_ = index;
    const auto token = std::make_shared<std::atomic_bool>(false);
    dayCancellation_ = token;
    const auto catalog = catalog_;
    const auto id = QString::fromStdString(catalog->cells[static_cast<std::size_t>(index)].id);
    dayStatus_->setText(tr("正在读取 %1 的日间要素…").arg(id));
    using Result = std::shared_ptr<enc::DayChart>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, token, index, id, watcher] {
        watcher->deleteLater();
        if (token != dayCancellation_)
            return;
        const auto chart = watcher->result();
        if (!chart->error.empty()) {
            dayIndex_ = -1;
            dayStatus_->setText(tr("%1 日间海图未显示\n%2\n可按 F5 刷新目录重试。")
                                .arg(id, QString::fromStdString(chart->error)));
            return;
        }
        map_->setDayChart(index, chart.get());
        dayStatus_->setText(chart->features.empty()
            ? tr("%1 未包含可绘制的岸线、陆地面或水深面。").arg(id)
            : tr("正在显示 %1 的日间海图。").arg(id));
    });
    watcher->setFuture(QtConcurrent::run(&workers_, [catalog, index, token] {
        const auto& cell = catalog->cells[static_cast<std::size_t>(index)];
        return std::make_shared<enc::DayChart>(enc::readDayChart(cell, [token] { return token->load(); }));
    }));
}

// 按目录中出现问题的文件展示原始读取说明。
void MainWindow::showErrors()
{
    if (!catalog_ || catalog_->errors.empty())
        return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("海图读取问题"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QPlainTextEdit(&dialog);
    text->setReadOnly(true);
    for (const auto& error : catalog_->errors)
        text->appendPlainText(QString::fromStdString(error));
    layout->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(700, 340);
    dialog.exec();
}
