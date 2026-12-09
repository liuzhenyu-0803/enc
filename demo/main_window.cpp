// 目录扫描在工作线程串行执行；用户点选与绘图只接触已发布的覆盖摘要。
#include "main_window.h"
#include "feature_inspector.h"
#include "overlay_scene.h"
#include "senc_build_settings.h"
#include <enc/gl/chart_quilt_layer.h>
#include <enc/qt/chart_quilt.h>
#include <enc/qt/map_view.h>

#include <QAction>
#include <QApplication>
#include <QComboBox>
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
#include <QStandardPaths>
#include <QStyle>
#include <QTabWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>
#include <tuple>

using enc::qt::MapView;

// INTU 为单元的航海用途，供侧栏解释当前图幅的选用级别。
static QString usageName(int usage)
{
    static const QStringList purposes = {QString(), QObject::tr("总览"), QObject::tr("一般航行"),
        QObject::tr("沿岸"), QObject::tr("进港"), QObject::tr("港口"), QObject::tr("靠泊")};
    return purposes.value(usage, QObject::tr("未知"));
}

// 构建浏览工具栏、单元列表和地图视口，绑定双向点选。
MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent)
{
    setWindowTitle(tr("海图单元浏览器"));
    resize(1100, 720);
    workers_.setMaxThreadCount(1);
    // 拼图参考窗口与主地图有独立的串行队列；换场景时旧任务仍可安全收尾。
    overlayWorkers_.setMaxThreadCount(1);
    auto* bar = addToolBar(tr("海图"));
    bar->setMovable(false);
    auto* open = bar->addAction(style()->standardIcon(QStyle::SP_DirOpenIcon), tr("打开海图目录"));
    open->setShortcut(QKeySequence::Open);
    refreshAction_ = bar->addAction(tr("刷新目录"));
    refreshAction_->setObjectName("refreshDirectoryAction");
    refreshAction_->setShortcut(Qt::Key_F5);
    refreshAction_->setEnabled(false);
    auto* fit = bar->addAction(tr("显示全部"));
    dayAction_ = bar->addAction(tr("显示海图"));
    dayAction_->setObjectName("dayChartAction");
    dayAction_->setCheckable(true);
    dayAction_->setChecked(true);
    dayAction_->setToolTip(tr("随视口和比例尺自动选图，显示海图并支持要素点选"));
    auto* schemeLabel = new QLabel(tr("配色"), bar);
    schemes_ = new QComboBox(bar);
    schemes_->setObjectName("chartColorScheme");
    schemes_->setAccessibleName(schemeLabel->text());
    schemes_->addItem(tr("日间"), static_cast<int>(enc::ColorScheme::Day));
    schemes_->addItem(tr("黄昏"), static_cast<int>(enc::ColorScheme::Dusk));
    schemes_->addItem(tr("夜间"), static_cast<int>(enc::ColorScheme::Night));
    schemeLabel->setBuddy(schemes_);
    bar->addWidget(schemeLabel);
    bar->addWidget(schemes_);
    addReferenceScenes(bar);
    errorsAction_ = bar->addAction(tr("查看读取问题"));
    errorsAction_->setObjectName("catalogErrorsAction");
    errorsAction_->setEnabled(false);

    auto* splitter = new QSplitter(this);
    sidebar_ = new QTabWidget(splitter);
    auto* side = new QWidget(sidebar_);
    auto* panel = new QVBoxLayout(side);
    panel->setContentsMargins(10, 10, 10, 10);
    list_ = new QTreeWidget(side);
    list_->setHeaderLabels({tr("海图单元"), tr("编图比例尺")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    panel->addWidget(list_, 1);
    details_ = new QLabel(tr("点选覆盖区域或列表中的单元，查看属性。"), side);
    details_->setObjectName("cellDetails");
    details_->setTextFormat(Qt::PlainText);
    details_->setWordWrap(true);
    details_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    panel->addWidget(details_);
    map_ = new MapView(splitter);
    map_->enableNativeRendering();
    // 普通浏览先显示标准图示，并避让互相重叠的海图文字。
    auto display = map_->depthDisplaySettings();
    display.displayCategory = 1;
    display.declutterText = true;
    map_->setDepthDisplaySettings(display);
    addDisplayControls(bar);
    connect(schemes_, qOverload<int>(&QComboBox::currentIndexChanged), map_, [this](int index) {
        map_->setColorScheme(static_cast<enc::ColorScheme>(schemes_->itemData(index).toInt()));
    });
    addDepthControls(panel);
    dayStatus_ = new QLabel(side);
    dayStatus_->setObjectName("dayChartStatus");
    dayStatus_->setTextFormat(Qt::PlainText);
    dayStatus_->setWordWrap(true);
    panel->addWidget(dayStatus_);
    viewportStats_ = new QLabel(side);
    viewportStats_->setObjectName("viewportStats");
    viewportStats_->setWordWrap(true);
    panel->addWidget(viewportStats_);
    sidebar_->addTab(side, tr("海图单元"));
    inspector_ = new FeatureInspector(sidebar_);
    sidebar_->addTab(inspector_, tr("要素属性"));
    splitter->addWidget(sidebar_);
    splitter->addWidget(map_);
    splitter->setSizes({285, 815});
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
        pendingScene_.clear();
        selectCell(-1, false);
        details_->setText(tr("点选覆盖区域或列表中的单元，查看属性。"));
        map_->fitAll();
    });
    connect(dayAction_, &QAction::toggled, this, &MainWindow::requestViewport);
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
    connect(map_, &MapView::mapClicked, this, [this](QPointF screen) {
        if (!dayAction_->isChecked()) {
            sidebar_->setCurrentIndex(0);
            return;
        }
        pickedPosition_ = screen;
        inspector_->showHits(map_->featuresAt(screen), false);
        sidebar_->setCurrentWidget(inspector_);
    });
    connect(map_, &MapView::depthDisplayChanged, this, [this] {
        if (pickedPosition_)
            inspector_->showHits(map_->featuresAt(*pickedPosition_), true);
    });
    connect(map_, &MapView::chartFramePainted, this, [this] {
        if (!preparedStatus_.isEmpty() && map_->gpuRenderingEnabled())
            dayStatus_->setText(std::exchange(preparedStatus_,QString()));
        showSafetyContours();
        if (pickedPosition_) inspector_->showHits(map_->featuresAt(*pickedPosition_),true);
    });
    auto* renderer=new QLabel(statusBar());
    renderer->setObjectName("nativeRenderer");
    statusBar()->addPermanentWidget(renderer);
    connect(map_, &MapView::gpuRenderingChanged, this, [this,renderer](bool ready,const QString& detail) {
        if (ready) renderer->setText(tr("原生 OpenGL：%1").arg(detail));
        else if (!detail.isEmpty()) {
            renderer->clear();
            dayStatus_->setText(tr("原生 OpenGL 无法绘制海图：%1").arg(detail));
        }
    });
    connect(map_, &MapView::coverageFramePainted, this, &MainWindow::recordFirstFrame);
    connect(map_, &MapView::viewportChanged, this, &MainWindow::clearFeaturePick);
    connect(map_, &MapView::viewportChanged, this, &MainWindow::requestViewport);
}

void MainWindow::clearFeaturePick()
{
    pickedPosition_.reset();
    inspector_->clear();
}

// 关闭时让扫描尽快退出，等待工作线程释放 GDAL 资源。
MainWindow::~MainWindow()
{
    delete overlayScene_.data();
    if (cancellation_)
        cancellation_->store(true);
    if (dayCancellation_)
        dayCancellation_->store(true);
    workers_.waitForDone();
    overlayWorkers_.waitForDone();
}

// 同目录刷新按单元标识恢复选择。扫描期间移除旧版图层、摘要和错误。
void MainWindow::openDirectory(const QString& path, const QString& scene)
{
    delete overlayScene_.data();
    pendingScene_ = scene;
    pendingSceneFromMenu_ = false;
    statusBar()->clearMessage();
    clearFeaturePick();
    sidebar_->setCurrentIndex(0);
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
    const auto previousCatalog=sameDirectory ? catalog_ : nullptr;
    const auto previousLayer=sameDirectory ? nativeQuilt_ : nullptr;
    const double previousDensity=nativeBuildDensity_;
    quilt_.reset();
    nativeQuilt_.reset();
    map_->setNativeFrame({},{});
    catalog_.reset();
    clearDayChart();
    map_->setCatalog(nullptr, sameDirectory);
    list_->clear();
    details_->clear();
    directory_->setText(QDir::toNativeSeparators(currentDirectory_));
    directory_->setToolTip(directory_->text());
    summary_->setText(tr("正在读取覆盖边界…"));
    errorsAction_->setEnabled(false);
    errorsAction_->setText(tr("查看读取问题"));
    const auto dir = std::filesystem::u8path(currentDirectory_.toUtf8().toStdString());
    // 测试可指定独立索引目录；桌面程序默认使用当前用户的应用缓存目录。
    const auto indexPath = qEnvironmentVariable("ENC_CATALOG_CACHE_DIRECTORY",
        QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath("catalog"));
    const auto cacheDir = std::filesystem::u8path(indexPath.toUtf8().toStdString());
    using Result=std::tuple<std::shared_ptr<enc::Catalog>,std::shared_ptr<const enc::qt::ChartQuilt>,
                            std::shared_ptr<enc::gl::ChartQuiltLayer>>;
    const auto build=sencBuildSettings(*map_);
    nativeBuildDensity_=build.pixelsPerMm;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, token, sameDirectory, watcher] {
        watcher->deleteLater();
        if (token == cancellation_) {
            auto [catalog,quilt,native]=watcher->result();
            showCatalog(std::move(catalog),std::move(quilt),std::move(native),sameDirectory);
        }
    });
    watcher->setFuture(QtConcurrent::run(&workers_, [dir,cacheDir,token,build,previousCatalog,previousLayer,previousDensity] () -> Result {
        const auto cancelled = [token] { return token->load(); };
        auto catalog = std::make_shared<enc::Catalog>(enc::readIndexedCatalog(dir, cacheDir, cancelled));
        if (cancelled())
            return {};
        auto outline=std::make_shared<enc::qt::ChartQuilt>(*catalog,enc::qt::OverlayProjection::WebMercator);
        std::shared_ptr<enc::gl::ChartQuiltLayer> native;
        // 同目录无源数据变化时沿用已解码单元。任何版次、更新或内容变化都使用新快照。
        if (previousLayer && previousCatalog && previousDensity==build.pixelsPerMm &&
            previousCatalog->cells.size()==catalog->cells.size() &&
            std::equal(catalog->cells.begin(),catalog->cells.end(),previousCatalog->cells.begin(),
                [](const auto& a,const auto& b) {
                    return a.id==b.id && a.sourcePath==b.sourcePath && a.edition==b.edition &&
                           a.update==b.update && a.sourceFingerprints==b.sourceFingerprints;
                }))
            native=previousLayer;
        if (!native && !catalog->cells.empty()) {
            try {
                native=std::make_shared<enc::gl::ChartQuiltLayer>(*catalog,64u*1024u*1024u,build);
            } catch (const std::exception& error) {
                catalog->errors.push_back(error.what());
            }
        }
        return {std::move(catalog),std::move(outline),std::move(native)};
    }));
}

// 一次发布已完成的边界与摘要，空目录及失败单元的原因可直接查看。
void MainWindow::showCatalog(std::shared_ptr<enc::Catalog> catalog,
                             std::shared_ptr<const enc::qt::ChartQuilt> quilt,
                             std::shared_ptr<enc::gl::ChartQuiltLayer> native,bool keepManualView)
{
    residentAfterScan_ = enc::residentDatasetCount();
    catalog_ = std::move(catalog);
    quilt_ = std::move(quilt);
    nativeQuilt_=std::move(native);
    const QSignalBlocker blocker(list_);
    for (const auto& cell : catalog_->cells)
        new QTreeWidgetItem(list_, {QString::fromStdString(cell.id), tr("1:%1").arg(cell.scale)});
    const auto errorCount = static_cast<int>(catalog_->errors.size());
    errorsAction_->setEnabled(errorCount > 0);
    errorsAction_->setText(errorCount ? tr("读取问题（%1）").arg(errorCount) : tr("查看读取问题"));
    awaitingFrame_ = !catalog_->cells.empty();
    if (awaitingFrame_)
        summary_->setText(tr("%1 个单元已就绪   索引复用 %2 / 重建 %3")
                          .arg(catalog_->cells.size()).arg(catalog_->reusedCells).arg(catalog_->rebuiltCells));
    else
        summary_->setText(errorCount ? tr("海图读取失败，请查看读取问题") : tr("目录中没有 S-57 基础单元（.000）"));
    details_->setText(tr("点选覆盖区域或列表中的单元，查看属性。"));
    // 列表和相机恢复后再请求详图，避免为过渡视口启动一次解码。
    QSignalBlocker cameraSignals(map_);
    map_->setQuiltCatalog(quilt_, keepManualView);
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
    cameraSignals.unblock();
    // 同一目录扫描期间可以再选别的场景；只处理最后一次选择，新目录已清除旧请求。
    if (!pendingScene_.isEmpty()) {
        const auto scene = pendingScene_;
        pendingScene_.clear();
        if (replayReferenceScene(scene, pendingSceneFromMenu_) && !overlayScene_)
            return;
    }
    if (!catalog_->cells.empty())
        requestViewport();
    if (!nativeQuilt_ && !catalog_->cells.empty() && errorCount)
        dayStatus_->setText(tr("无法准备原生海图：%1").arg(QString::fromStdString(catalog_->errors.back())));
    else if (errorCount == 1 && !list_->currentItem())
        dayStatus_->setText(QString::fromStdString(catalog_->errors.front()));
}

// 用实际首个覆盖帧的完成时间和 SDK 的活动数据集计数记录目录加载结果。
void MainWindow::recordFirstFrame()
{
    if (!awaitingFrame_ || !catalog_)
        return;
    awaitingFrame_ = false;
    summary_->setText(tr("%1 个单元   覆盖首帧 %2 ms   索引复用 %3 / 重建 %4   索引后驻留详细数据集 %5")
                      .arg(catalog_->cells.size()).arg(elapsed_.elapsed()).arg(catalog_->reusedCells)
                      .arg(catalog_->rebuiltCells).arg(residentAfterScan_));
}

// 在同一份目录摘要上联动列表与视口，地图点击只改变选中状态。
void MainWindow::selectCell(int index, bool locate, bool keepManualView)
{
    const QSignalBlocker blocker(list_);
    if (!catalog_ || index < 0 || static_cast<std::size_t>(index) >= catalog_->cells.size()) {
        selectedCellId_.clear();
        list_->setCurrentItem(nullptr);
        map_->focusCell(-1);
        details_->setText(tr("此处没有可选的海图单元。"));
        return;
    }
    const auto& cell = catalog_->cells[static_cast<std::size_t>(index)];
    selectedCellId_ = QString::fromStdString(cell.id);
    list_->setCurrentItem(list_->topLevelItem(index));
    details_->setText(tr("单元  %1\n编图比例尺  1:%2\n航海用途  %3\n版次  %4\n已应用更新号  %5")
                      .arg(selectedCellId_).arg(cell.scale).arg(usageName(cell.usage)).arg(cell.edition).arg(cell.update));
    if (locate)
        map_->focusCell(index, keepManualView);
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
