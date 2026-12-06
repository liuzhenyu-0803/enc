// 驱动正式 Demo 从沿岸总览进入巴尔的摩港，记录异步接边、返回缓存与真窗口帧时间。
#include "main_window.h"
#include "viewport_route_timing.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <iostream>
#ifdef Q_OS_WIN
#include <windows.h>
#include <psapi.h>
#endif

namespace {
using route_probe::FrameClock;
using route_probe::require;

// 各段的地理锚点取自两幅港图的实测共边及其北侧沿岸图。
struct Pose { double lon, lat, scale; };
constexpr Pose west{-76.605,39.207,12000}, seam{-76.575,39.224,12000},
               east{-76.55,39.20,12000}, coast{-76.575,39.224,180000};
const QString westId = QStringLiteral("US5BALBA"), eastId = QStringLiteral("US5BALBB"),
              coastId = QStringLiteral("US3MD1AA");

// 在后台图层发布后核对实际帧包含的单元，保持与点选和渲染所用下标一致。
QStringList ids(const FrameClock& trace, const QTreeWidget& list)
{
    QStringList result;
    for (const auto& entry : trace.map.frameSafetyContours()) {
        const auto* item = list.topLevelItem(entry.first);
        require(item != nullptr, "unknown chart index in frame");
        result.append(item->text(0));
    }
    result.sort();
    return result;
}

// 按主窗口对用户发布的统计读取编译缓存与索引数据；字段缺失即判验收失败。
QRegularExpressionMatch match(const QString& text, const QString& pattern)
{
    const auto value = QRegularExpression(pattern).match(text);
    require(value.hasMatch(), "unexpected Demo statistics");
    return value;
}

// 缓存字节是侧栏的已编译数据估算，和操作系统报告的物理内存分开记录。
QJsonObject cacheStats(const QLabel& stats)
{
    const auto counts = match(stats.text(), QStringLiteral("解码 (\\d+) 次（含预读 (\\d+)）.命中 (\\d+) 次"));
    const auto cache = match(stats.text(), QStringLiteral("缓存 (\\d+) 幅.([0-9.]+) / ([0-9.]+) MiB"));
    return {{"decodes", counts.captured(1).toInt()}, {"prefetch",counts.captured(2).toInt()},
            {"hits",counts.captured(3).toInt()}, {"entries",cache.captured(1).toInt()},
            {"cache_mib",cache.captured(2).toDouble()}, {"budget_mib",cache.captured(3).toDouble()}};
}

// 在固定相机的三幅接缝上用相同地理坐标验证双方港图和北侧沿岸图的实际拾取归属。
void checkSeam(const enc::qt::MapView& map)
{
    const auto view = map.viewport();
    const auto check = [&](double lon, double lat, const QString& cell) {
        const double worldX = lon + 360 * std::round((view.bounds.center().x() - lon) / 360);
        const QPointF pos((worldX-view.bounds.left()) * view.pixelsPerDegree,
                          (-lat-view.bounds.top()) * view.pixelsPerDegree);
        require(map.rect().contains(pos.toPoint()), "seam control outside viewport");
        const auto hits = map.featuresAt(pos);
        require(!hits.empty() && std::all_of(hits.begin(), hits.end(), [&](const auto& hit) {
            return QString::fromStdString(hit.cellId) == cell;
        }), "seam feature belongs to wrong chart");
    };
    check(-76.576, 39.222, westId);
    check(-76.574, 39.222, eastId);
    check(-76.575, 39.227, coastId);
}

// 在路径拐点等待完整详图出现，分开输出相机首帧和同一相机的详图完成延迟。
QJsonObject settle(FrameClock& trace, const QTreeWidget& list, const QLabel& stats,
                   const char* name, Pose pose, QStringList expected)
{
    const auto start = trace.begin();
    trace.map.setView({pose.lon,pose.lat}, pose.scale);
    trace.wait([&] { return trace.detailAt >= 0; });
    expected.sort();
    require(ids(trace,list) == expected, "checkpoint chart selection differs");
    if (expected.size() == 3) checkSeam(trace.map);
    return {{"name",name}, {"ids",QJsonArray::fromStringList(expected)}, {"camera_ms",trace.firstAt-start},
            {"detail_ms",trace.detailAt-start}, {"cache",cacheStats(stats)}};
}

// 六段连续输入，每次提交后只等实际首帧，到段末才等完整详图，保留后台过时请求合并行为。
void panAndZoom(FrameClock& trace, QJsonObject& output)
{
    const Pose turns[] = {west,seam,east,seam,coast,seam,west};
    const char* destinations[] = {"seam_from_west", "east", "seam_from_east", "coast", "seam_from_coast", "west"};
    QJsonArray stops;
    std::vector<double> camera,settled;
    int matched = 0;
    for (std::size_t leg = 1; leg < std::size(turns); ++leg) {
        const auto a = turns[leg-1], b = turns[leg];
        for (int step = 1; step <= 12; ++step) {
            const double t = step/12.;
            const auto start = trace.begin(step == 12);
            trace.map.setView({a.lon+(b.lon-a.lon)*t, a.lat+(b.lat-a.lat)*t},
                              a.scale * std::pow(b.scale/a.scale,t));
            trace.wait([&] { return trace.firstAt >= 0; });
            camera.push_back(trace.firstAt-start);
            matched += trace.firstAt == trace.detailAt;
            if (step == 12) {
                trace.wait([&] { return trace.detailAt >= 0; });
                settled.push_back(trace.detailAt-start);
                // 保留每段实际完整绘制时间，复验时可定位慢帧发生在进港、接缝还是缩回沿岸。
                QJsonObject stop{{"to", destinations[leg-1]}, {"detail_ms", settled.back()}};
                const auto frames = trace.frameProfile();
                if (!frames.isEmpty()) stop["frames"] = frames;
                stops.append(stop);
            }
        }
    }
    output["camera_ms"] = route_probe::distribution(camera);
    output["settled_ms"] = route_probe::distribution(settled);
    output["settled_stops"] = stops;
    output["camera_frames_with_latest_detail"] = matched;
}

// 由内核统计整个进程（含后台 GDAL 及图形驱动）的工作集峰值，不覆盖其他进程或专用显存。
void reportMemory(QJsonObject& output)
{
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS counters{};
    require(GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0,
            "cannot read Windows process working set");
    output["peak_working_set_mib"] = double(counters.PeakWorkingSetSize) / (1024*1024);
    output["final_working_set_mib"] = double(counters.WorkingSetSize) / (1024*1024);
#else
    output["peak_working_set_mib"] = QJsonValue::Null;
#endif
}

// 每个进程只启动一个正式窗口，冷/热索引对照使用其他条件相同的新进程。
QJsonObject run(const QString& directory, const QString& index, bool gpu, bool profile)
{
    require(QDir().mkpath(index), "cannot create catalog index directory");
    qputenv("ENC_CATALOG_CACHE_DIRECTORY", QDir(index).absolutePath().toUtf8());
    MainWindow window;
    auto* map = window.findChild<enc::qt::MapView*>();
    const auto* list = window.findChild<QTreeWidget*>();
    const auto* stats = window.findChild<QLabel*>("viewportStats");
    require(map && list && stats, "Demo controls not found");
    FrameClock trace(*map,profile);
    map->setFixedSize(800,600);
    window.show();
    QApplication::processEvents();
    if (gpu) {
        map->setGpuRenderingEnabled(true);
        trace.wait([&] { return map->gpuRenderingEnabled(); });
    }
    const auto start = trace.begin();
    window.openDirectory(directory);
    trace.wait([&] { return trace.detailAt >= 0; });
    require(list->topLevelItemCount() == 3 && ids(trace,*list) == QStringList{coastId},
            "expected Baltimore fixture directory with three charts");
    require(trace.coverageAt >= start, "missing first coverage frame");
    QJsonObject result{{"backend", gpu ? "gpu" : "raster"}, {"renderer",map->gpuRenderer()},
                       {"width",map->width()}, {"height",map->height()}, {"dpi",map->logicalDpiX()},
                       {"dpr",map->devicePixelRatioF()}, {"coverage_ms",trace.coverageAt-start},
                       {"first_detail_ms",trace.detailAt-start}, {"first_cache",cacheStats(*stats)}};
    for (const auto* label : window.findChildren<QLabel*>()) {
        if (!label->text().contains(QStringLiteral("索引后驻留详细数据集"))) continue;
        const auto indexCounts = match(label->text(), QStringLiteral("索引复用 (\\d+) / 重建 (\\d+)"));
        result["index_reused"] = indexCounts.captured(1).toInt();
        result["index_rebuilt"] = indexCounts.captured(2).toInt();
        const auto resident = match(label->text(), QStringLiteral("索引后驻留详细数据集 (\\d+)"));
        require(resident.captured(1).toInt() == 0, "index retained open GDAL datasets");
        result["datasets_after_index"] = 0;
    }
    require(result.contains("index_reused"), "index summary unavailable");
    require(cacheStats(*stats).value("decodes").toInt() == 1, "initial overview decoded nonvisible charts");
    const QStringList three{westId,eastId,coastId};
    QJsonArray steps;
    steps.append(settle(trace,*list,*stats,"west",west,{westId}));
    steps.append(settle(trace,*list,*stats,"seam",seam,three));
    const int warmDecodes = cacheStats(*stats).value("decodes").toInt();
    steps.append(settle(trace,*list,*stats,"east",east,{eastId}));
    steps.append(settle(trace,*list,*stats,"coast",coast,{coastId}));
    steps.append(settle(trace,*list,*stats,"return_seam",seam,three));
    steps.append(settle(trace,*list,*stats,"return_west",west,{westId}));
    result["steps"] = steps;
    panAndZoom(trace,result);
    require(ids(trace,*list) == QStringList{westId}, "return path did not settle in west harbor");
    const auto final = cacheStats(*stats);
    require(final.value("decodes").toInt() == warmDecodes && final.value("hits").toInt() > 0,
            "return route decoded already cached charts");
    require(map->gpuRenderingEnabled() == gpu, "rendering backend changed during measurement");
    result["final_cache"] = final;
    reportMemory(result);
    return result;
}
} // namespace

// 命令行只输出一行 JSON；传入同一索引目录可在后续独立进程中复测缓存命中。
int main(int argc, char** argv)
{
    QApplication::setAttribute(Qt::AA_DisableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_Use96Dpi);
    QApplication app(argc,argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"gpu","Measure hardware OpenGL"});
    parser.addOption({"profile","Profile selection, preparation, drawing and GPU completion at each route stop"});
    parser.addOption({"index","Persist or reuse the catalog index","directory"});
    parser.addPositionalArgument("fixtures","Directory containing three Baltimore charts");
    parser.process(app);
    try {
        require(parser.positionalArguments().size() == 1,"expected Baltimore fixtures directory");
        QTemporaryDir scratch;
        require(scratch.isValid(), "cannot allocate temporary index directory");
        const auto index = parser.isSet("index") ? parser.value("index") : scratch.path();
        const auto report = run(parser.positionalArguments().front(),index,parser.isSet("gpu"),parser.isSet("profile"));
        std::cout << QJsonDocument(report).toJson(QJsonDocument::Compact).constData() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
