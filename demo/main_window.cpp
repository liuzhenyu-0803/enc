// 目录扫描在工作线程串行执行；用户点选与绘图只接触已发布的覆盖摘要。
#include "main_window.h"
#include "feature_inspector.h"
#include "overlay_scene.h"
#include "senc_build_settings.h"
#include <enc/gl/chart_quilt_layer.h>
#include <enc/qt/chart_quilt.h>
#include <enc/qt/map_view.h>

#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFutureWatcher>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStandardPaths>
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
    setWindowTitle(tr("海图"));
    resize(1220,800);
    setMinimumSize(460,380);
    workers_.setMaxThreadCount(1);
    // 参考场景的读取与普通窗口的视口队列相互独立。
    overlayWorkers_.setMaxThreadCount(1);
    buildInterface();
    installReferenceActions();

    connect(refreshAction_,&QAction::triggered,this,[this]{openDirectory(currentDirectory_);});
    connect(dayAction_,&QAction::toggled,this,&MainWindow::requestViewport);
    connect(errorsAction_,&QAction::triggered,this,&MainWindow::showErrors);
    connect(list_,&QTreeWidget::currentItemChanged,this,[this](QTreeWidgetItem* item) {
        if (item) selectCell(list_->indexOfTopLevelItem(item),false);
    });
    const auto locate=[this](QTreeWidgetItem* item) {
        if (item) selectCell(list_->indexOfTopLevelItem(item),true);
    };
    connect(list_,&QTreeWidget::itemClicked,this,locate);
    connect(list_,&QTreeWidget::itemActivated,this,locate);
    connect(map_,&MapView::cellPicked,this,[this](int index){selectCell(index,false);});
    connect(map_,&MapView::mapClicked,this,[this](QPointF screen) {
        if (!dayAction_->isChecked() || !catalog_ || catalog_->cells.empty()) return;
        pickedPosition_=screen;
        inspector_->showHits(map_->featuresAt(screen),false);
        showPosition(screen);
        showPanel(inspectionPanel_);
    });
    connect(map_,&MapView::depthDisplayChanged,this,[this] {
        if (pickedPosition_) inspector_->showHits(map_->featuresAt(*pickedPosition_),true);
    });
    connect(map_,&MapView::chartFramePainted,this,[this] {
        if (!preparedStatus_.isEmpty() && map_->gpuRenderingEnabled()) {
            dayStatus_->setText(std::exchange(preparedStatus_,QString()));
            if (dayStatus_->text().contains(tr("海图未显示：")))
                showMapNotice(tr("部分海图读取失败。可刷新海图目录重试。"));
        }
        showSafetyContours();
        if (pickedPosition_) inspector_->showHits(map_->featuresAt(*pickedPosition_),true);
    });
    connect(map_,&MapView::gpuRenderingChanged,this,[this](bool ready,const QString& detail) {
        if (ready) showMapNotice({});
        else if (!detail.isEmpty()) {
            dayStatus_->setText(tr("原生 OpenGL 无法绘制海图：%1").arg(detail));
            showMapNotice(tr("海图暂时无法显示。%1").arg(detail));
        }
    });
    connect(map_,&MapView::coverageFramePainted,this,&MainWindow::recordFirstFrame);
    connect(map_,&MapView::viewportChanged,this,&MainWindow::clearFeaturePick);
    connect(map_,&MapView::viewportChanged,this,&MainWindow::updateScale);
    connect(map_,&MapView::viewportChanged,this,&MainWindow::requestViewport);
}

void MainWindow::clearFeaturePick()
{
    pickedPosition_.reset();
    inspector_->clear();
    if (inspectionPanel_->isVisible()) showPanel(nullptr);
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
    showPanel(nullptr);
    showMapNotice({});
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
    catalogTitle_->setText(requested.dirName());
    emptyChartMessage_->setText(tr("正在读取海图…"));
    emptyChartPanel_->show();
    updateScale();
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
    emptyChartPanel_->setVisible(!awaitingFrame_);
    if (awaitingFrame_)
        catalogTitle_->setText(tr("%1 幅海图").arg(catalog_->cells.size()));
    else {
        catalogTitle_->setText(tr("未加载海图"));
        emptyChartMessage_->setText(errorCount ? tr("此目录的海图无法打开。") : tr("此目录中没有 S-57 海图。"));
    }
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
    updateScale();
    // 同一目录扫描期间可以再选别的场景；只处理最后一次选择，新目录已清除旧请求。
    if (!pendingScene_.isEmpty()) {
        const auto scene = pendingScene_;
        pendingScene_.clear();
        if (replayReferenceScene(scene, pendingSceneFromMenu_) && !overlayScene_)
            return;
    }
    if (!catalog_->cells.empty())
        requestViewport();
    if (!nativeQuilt_ && !catalog_->cells.empty() && errorCount) {
        dayStatus_->setText(tr("无法准备原生海图：%1").arg(QString::fromStdString(catalog_->errors.back())));
        showMapNotice(tr("无法显示海图。请在海图目录中查看读取问题。"));
    } else if (errorCount == 1 && !list_->currentItem())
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
