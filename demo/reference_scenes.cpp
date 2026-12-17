// 在 NOAA 交换集和 IHO S-64 测试单元中重放参考场景，菜单和命令行共用定位与绘制路径。
#include "main_window.h"
#include "overlay_scene.h"
#include "simulation_panel.h"
#include <enc/qt/map_view.h>

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStatusBar>
#include <algorithm>
#include <iterator>

namespace {
// 参考输入的身份和构建目录下的常用位置。程序不会下载或替换任何海图。
struct ReferenceCell {
    const char* id;
    int edition, update;
    const char* directory;
};

constexpr ReferenceCell harbor{"US5BALBA", 6, 3, "fixtures/ENC_ROOT/US5BALBA"};
constexpr ReferenceCell eastHarbor{"US5BALBB", 15, 12, "fixtures/US5BALBB/ENC_ROOT/US5BALBB"};
constexpr ReferenceCell coast{"US3MD1AA", 1, 0, "fixtures/US3MD1AA/ENC_ROOT/US3MD1AA"};
constexpr ReferenceCell quiltSamples[]{harbor, eastHarbor, coast};
constexpr ReferenceCell base{"AA5DBASE", 1, 0, "iho-s64/Base/ENC_ROOT"};
constexpr ReferenceCell standard{"AA5STNDR", 1, 0, "iho-s64/Standard/ENC_ROOT"};
constexpr ReferenceCell other{"AA5OTHER", 1, 0, "iho-s64/Other/ENC_ROOT"};
constexpr enc::GeoPoint wreck352{-76.5779364, 39.2159234};

// 真实海图以源要素坐标为中心；IHO 测试页定位至各自的参考视口。
struct ReferenceScene {
    const char* id;
    const char* title;
    const ReferenceCell& cell;
    enc::GeoPoint center;
    int scale;
    bool showSoundings;
};

constexpr ReferenceScene scenes[] = {
    {"simulation", "航线规划 · 巴尔的摩港", harbor, {-76.5739, 39.2153}, 12000, false},
    {"auto-route", "自动规划 · Ferry Point 绕行", harbor, {-76.5772,39.21585}, 5000, false},
    {"native-gl-chart", "原生 OpenGL · 巴尔的摩港完整海图", harbor, wreck352, 6093, false},
    {"native-gl-s64-hazards", "原生 OpenGL · 安全设置与水下危险物", base, {9.84318, 10.00525}, 12000, false},
    {"native-gl-harbor", "原生 OpenGL · 港图水深、陆地与岸线", harbor, wreck352, 6093, false},
    {"native-gl-wreck352", "原生 OpenGL · 水深区与沉船", harbor, wreck352, 12000, false},
    {"mercator-quilt", "Web Mercator · 多图幅海图叠加", harbor, {-76.575, 39.222}, 120000, false},
    {"mercator-wreck352", "Web Mercator · 港图三点对照", harbor, wreck352, 12000, false},
    {"overlay-wreck352", "底图叠加 · 沉船 #352", harbor, wreck352, 12000, false},
    {"buoy12", "12 号红色灯浮标", harbor, {-76.5773056, 39.2145106}, 12000, false},
    {"safety-contour", "15.2 米安全等深线", harbor, {-76.5757471, 39.2224300}, 12000, true},
    {"wreck352", "3.1 米沉船（WRECKS #352）", harbor, wreck352, 12000, true},
    {"wreck112", "上露沉船（S-64 #112）", base, {9.8542193, 10.0117818}, 12000, false},
    {"wreck113", "10 米水下沉船（S-64 #113）", base, {9.8469977, 10.0054839}, 12000, false},
    {"wreck77", "面状沉船（S-64 #77）", base, {9.8662, 10.0132}, 18000, false},
    {"obstruction89", "点状碍航物（S-64 #89）", base, {9.8392347, 10.0120608}, 12000, false},
    {"obstruction96", "浮动碍航物线（S-64 #96）", base, {9.879939, 10.0102573}, 18000, false},
    {"obstruction74", "面状碍航物（S-64 #74）", base, {9.8690743, 10.0057593}, 18000, false},
    {"rock88", "出水岩礁（S-64 #88）", base, {9.8466215, 10.0120608}, 12000, false},
    {"rock114", "10 米水下岩礁（S-64 #114）", base, {9.8393611, 10.0050249}, 12000, false},
    {"s64-base", "S-64 基本显示测试页（AA5DBASE）", base, {9.91666665, 10.08333335}, 60000, false},
    {"landmark2", "显著地标（标准显示 #2）", standard, {10.15545,10.10963}, 12000, false},
    {"fairway43", "航道（标准显示 #43）", standard, {10.121545,10.153585}, 16000, false},
    {"anchorage197", "锚地（标准显示 #197）", standard, {10.011455,10.15770502}, 16000, false},
    {"restricted161", "限制区（标准显示 #161）", standard, {10.1314835,10.07057837}, 16000, false},
    {"dredged57", "疏浚区（基本显示 #57）", base, {9.913,10.074}, 22000, false},
    {"kelp64", "海藻点（其他显示 #64）", other, {10.3113588,10.0229631}, 12000, true},
    {"kelp70", "海藻面（其他显示 #70）", other, {10.30009,10.021985}, 12000, true},
    {"s64-standard", "S-64 标准显示测试页（AA5STNDR）", standard, {10.083335, 10.083335}, 70000, false},
    {"s64-other", "S-64 其他显示测试页（AA5OTHER）", other, {10.25, 10.08333335}, 60000, true},
};

// 同时支持单配置和多配置构建。只有在已备好相应单元时，菜单才可直接打开该样本。
QString exampleDirectory(const ReferenceCell& cell, bool quilt)
{
    const QDir executable(QCoreApplication::applicationDirPath());
    for (const auto& build : {executable, QDir(executable.filePath(".."))}) {
        const auto hasBase = [&build](const ReferenceCell& sample) {
            const QDir dir(build.filePath(QString::fromLatin1(sample.directory)));
            return QFileInfo(dir.filePath(QString::fromLatin1(sample.id) + ".000")).isFile();
        };
        if (hasBase(cell) && (!quilt || (hasBase(eastHarbor) && hasBase(coast))))
            return QDir(build.filePath(quilt ? QStringLiteral("fixtures") : QString::fromLatin1(cell.directory))).absolutePath();
    }
    return {};
}

// 目录可同时包含港图和测试图，按单元标识恢复已有列表里的实际下标。
int referenceCellIndex(const enc::Catalog* catalog, const char* id)
{
    if (catalog) {
        const auto& cells = catalog->cells;
        const auto found = std::find_if(cells.begin(), cells.end(), [id](const auto& cell) { return cell.id == id; });
        if (found != cells.end())
            return static_cast<int>(found - cells.begin());
    }
    return -1;
}
}

// 返回可从命令行指定的标识，提示与菜单共用同一份定义。
QStringList MainWindow::referenceSceneIds()
{
    QStringList ids;
    for (const auto& scene : scenes)
        ids.append(QString::fromLatin1(scene.id));
    return ids;
}

// 自动验收可触发固定场景，普通窗口不安装场景菜单或测试按钮。
void MainWindow::installReferenceActions()
{
    for (const auto& scene:scenes) {
        auto* action=new QAction(QString::fromUtf8(scene.title),this);
        const auto id=QString::fromLatin1(scene.id);
        action->setObjectName(id);
        connect(action,&QAction::triggered,this,[this,id]{replayReferenceScene(id,true);});
    }
}

// 仅在样本版本吻合时恢复相机与设置，普通目录浏览继续使用原有的自动选图和加载路径。
bool MainWindow::replayReferenceScene(const QString& id, bool locateSample)
{
    const auto scene = std::find_if(std::begin(scenes), std::end(scenes),
                                    [&id](const auto& entry) { return id == QLatin1String(entry.id); });
    if (scene == std::end(scenes)) {
        statusBar()->showMessage(tr("未知参考场景 %1。").arg(id));
        return false;
    }
    if (!catalog_ && !currentDirectory_.isEmpty()) {
        pendingScene_ = id;
        pendingSceneFromMenu_ = locateSample;
        statusBar()->showMessage(tr("目录读取完成后定位到%1。").arg(QString::fromUtf8(scene->title)));
        return false;
    }
    const auto& expected = scene->cell;
    const bool quilt = id == QLatin1String("mercator-quilt");
    const bool example = id == QLatin1String("auto-route");
    const bool simulation = id == QLatin1String("simulation") || example;
    const bool multiple = quilt || simulation;
    const auto missing = multiple ? tr("请打开同时包含西港 US5BALBA、东港 US5BALBB 和沿岸 US3MD1AA 的目录（构建目录下 fixtures）。")
                         : tr("请打开 %1 第 %2 版、更新 %3 所在目录（构建目录下 %4）。")
                         .arg(QLatin1String(expected.id)).arg(expected.edition).arg(expected.update)
                         .arg(QLatin1String(expected.directory));
    const int index = referenceCellIndex(catalog_.get(), expected.id);
    const auto* samples = multiple ? quiltSamples : &expected;
    const auto count = multiple ? std::size(quiltSamples) : 1;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& sample = samples[i];
        const int cellIndex = i == 0 ? index : referenceCellIndex(catalog_.get(), sample.id);
        if (cellIndex < 0) {
            const auto directory = locateSample ? exampleDirectory(expected, multiple) : QString();
            if (!directory.isEmpty()) {
                openDirectory(directory, id);
                return true;
            }
            statusBar()->showMessage(missing);
            return false;
        }
        const auto& cell = catalog_->cells[cellIndex];
        if (cell.edition != sample.edition || cell.update != sample.update) {
            statusBar()->showMessage(tr("当前 %1 为第 %2 版、更新 %3；参考场景需要第 %4 版、更新 %5。")
                .arg(QLatin1String(sample.id)).arg(cell.edition).arg(cell.update).arg(sample.edition).arg(sample.update));
            return false;
        }
    }
    const bool harborBase = id == QLatin1String("native-gl-harbor");
    const bool hazards = id == QLatin1String("native-gl-s64-hazards");
    const bool fullChart = id == QLatin1String("native-gl-chart");
    const bool native = fullChart || hazards || harborBase || id == QLatin1String("native-gl-wreck352");
    if (native || quilt || id == QLatin1String("overlay-wreck352") || id == QLatin1String("mercator-wreck352")) {
        const auto kind = fullChart ? OverlayScene::Kind::NativeChart : hazards ? OverlayScene::Kind::NativeHazards :
                          harborBase ? OverlayScene::Kind::NativeBase : native ? OverlayScene::Kind::Native :
                          quilt ? OverlayScene::Kind::Quilt : id == "mercator-wreck352" ? OverlayScene::Kind::ThreeControls :
                          OverlayScene::Kind::Single;
        if (overlayScene_ && (!overlayScene_->isVisible() || overlayScene_->kind() != kind))
            delete overlayScene_.data();
        if (!overlayScene_) {
            if (quilt)
                overlayScene_ = new OverlayScene(catalog_, scene->center, scene->scale, overlayWorkers_, this);
            else
                overlayScene_ = new OverlayScene(catalog_->cells[index], scene->center, scene->scale, overlayWorkers_, this, kind);
        }
        overlayScene_->resetView();
        overlayScene_->show();
        overlayScene_->raise();
        overlayScene_->activateWindow();
        return true;
    }
    delete overlayScene_.data();
    showPanel(nullptr);
    simulationButton_->setChecked(false);
    selectCell(index);
    // 恢复详图时由最后的相机定位统一请求一帧，避免短暂提交旧相机的请求。
    const QSignalBlocker blockLayer(dayAction_);
    dayAction_->setChecked(true);
    schemes_->setCurrentIndex(schemes_->findData(static_cast<int>(enc::ColorScheme::Day)));
    auto settings = map_->depthDisplaySettings();
    // 参考画面使用固定的 10 米安全设置和 30 米深水分界。
    settings.safetyContour = 10.0;
    settings.safetyDepth = 10.0;
    settings.deepContour = 30.0;
    settings.showSoundings = scene->showSoundings;
    settings.displayCategory = id == "s64-base" ? 0 : (simulation || &expected == &standard ? 1 : 2);
    settings.simplifiedPoints = true;
    settings.symbolizedBoundaries = &expected != &harbor;
    settings.showQuality = false;
    settings.textGroups = id.startsWith("s64-") ? std::set<int>{} : std::set<int>{-1};
    map_->setDepthDisplaySettings(settings);
    map_->setView(scene->center, scene->scale);
    if (simulation) simulationButton_->setChecked(true);
    // 坐标和船况仅供复现这幅历史样本。没有预设航迹，路线由实际图幅求得。
    if (example) simulation_->loadExample({-76.58055,39.21520},{-76.57680,39.21730},{2,.5,15});
    statusBar()->showMessage(tr("已定位到%1。").arg(QString::fromUtf8(scene->title)), 8000);
    return true;
}
