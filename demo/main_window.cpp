// 目录扫描在工作线程串行执行；用户点选与绘图只接触已发布的覆盖摘要。
#include "main_window.h"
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
    auto* fit = bar->addAction(tr("显示全部"));
    errorsAction_ = bar->addAction(tr("查看读取问题"));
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
    details_->setTextFormat(Qt::PlainText);
    details_->setWordWrap(true);
    details_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    panel->addWidget(details_);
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
    connect(fit, &QAction::triggered, map_, &MapView::fitAll);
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
    workers_.waitForDone();
}

// 清除上一目录的选择，在后台扫描，旧目录迟到的结果不会回写界面。
void MainWindow::openDirectory(const QString& path)
{
    if (cancellation_)
        cancellation_->store(true);
    const auto token = std::make_shared<std::atomic_bool>(false);
    cancellation_ = token;
    elapsed_.start();
    awaitingFrame_ = false;
    map_->setCatalog(nullptr);
    catalog_.reset();
    list_->clear();
    details_->clear();
    directory_->setText(QDir::toNativeSeparators(path));
    directory_->setToolTip(directory_->text());
    summary_->setText(tr("正在读取覆盖边界…"));
    errorsAction_->setEnabled(false);
    const auto dir = std::filesystem::u8path(path.toUtf8().toStdString());
    using Result = std::shared_ptr<enc::Catalog>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, token, watcher] {
        watcher->deleteLater();
        if (token == cancellation_)
            showCatalog(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(&workers_, [dir, token] {
        return std::make_shared<enc::Catalog>(enc::readCatalog(dir, [token] { return token->load(); }));
    }));
}

// 一次发布已完成的边界与摘要，空目录及失败单元的原因可直接查看。
void MainWindow::showCatalog(std::shared_ptr<enc::Catalog> catalog)
{
    catalog_ = std::move(catalog);
    const QSignalBlocker blocker(list_);
    for (const auto& cell : catalog_->cells)
        new QTreeWidgetItem(list_, {QString::fromStdString(cell.id), tr("1:%1").arg(cell.scale)});
    const auto errorCount = static_cast<int>(catalog_->errors.size());
    errorsAction_->setEnabled(errorCount > 0);
    errorsAction_->setText(errorCount ? tr("读取问题（%1）").arg(errorCount) : tr("查看读取问题"));
    awaitingFrame_ = !catalog_->cells.empty();
    if (!awaitingFrame_)
        summary_->setText(errorCount ? tr("海图读取失败，请查看读取问题") : tr("目录中没有 S-57 基础单元（.000）"));
    details_->setText(tr("点选覆盖区域或列表中的单元，查看属性。"));
    map_->setCatalog(catalog_.get());
}

// 用实际首个覆盖帧的完成时间和 SDK 的活动数据集计数记录目录加载结果。
void MainWindow::recordFirstFrame()
{
    if (!awaitingFrame_ || !catalog_)
        return;
    awaitingFrame_ = false;
    summary_->setText(tr("%1 个单元   首次出图 %2 ms   驻留详细单元 %3")
                      .arg(catalog_->cells.size()).arg(elapsed_.elapsed()).arg(enc::residentDatasetCount()));
}

// 在同一份目录摘要上联动列表与视口，地图点击只改变选中状态。
void MainWindow::selectCell(int index, bool locate)
{
    const QSignalBlocker blocker(list_);
    if (!catalog_ || index < 0 || static_cast<std::size_t>(index) >= catalog_->cells.size()) {
        list_->setCurrentItem(nullptr);
        details_->setText(tr("此处没有可选的海图单元。"));
        return;
    }
    const auto& cell = catalog_->cells[static_cast<std::size_t>(index)];
    list_->setCurrentItem(list_->topLevelItem(index));
    details_->setText(tr("单元  %1\n编图比例尺  1:%2\n已应用更新号  %3")
                      .arg(QString::fromStdString(cell.id)).arg(cell.scale).arg(cell.update));
    if (locate)
        map_->focusCell(index);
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
