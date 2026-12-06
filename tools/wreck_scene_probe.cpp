// 在固定的真实港图视口中测量冷准备、热帧和点选，并同原版栅格图比较。
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>
#ifdef ENC_GPU_PROBE
#include <enc/hazard_portrayal.h>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLWidget>
#else
#include "../sdk/qt/hazard_portrayal.h"
#endif
#include "wreck_frame_check.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QEvent>
#include <QFileInfo>
#include <QThread>
#include <chrono>
#include <iomanip>
#include <vector>

namespace {
using enc::qt::MapView;
using wreck_probe::require;
using Clock = std::chrono::steady_clock;
constexpr enc::GeoPoint wreck{-76.5779364, 39.2159234};
constexpr enc::GeoPoint contour{-76.5753935, 39.2203875}; // DEPCNT #583 的 15.2 米顶点
constexpr int routeLength = 32;

// 两个后端使用相同的窗口绘制次数；防止计到了被隐藏、合并或漏掉的绘制事件。
class PaintCounter final : public QObject {
public:
    int count = 0;
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Paint) ++count;
        return false;
    }
};

// 毫秒值均来自单调时钟，比较时不混入查询、读回图片或 PNG 编码。
double elapsedMs(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// 地理锚点使用当前 MapView 的实际投影，同时检查始终在视口内。
QPoint project(const MapView& map, const enc::GeoPoint& at)
{
    const auto view = map.viewport();
    const QPoint result(qRound((at.lon - view.bounds.left()) * view.pixelsPerDegree),
                        qRound((-at.lat - view.bounds.top()) * view.pixelsPerDegree));
    require(map.rect().contains(result), "control not in viewport");
    return result;
}

// 32 个视口在港内平移、从 1:12000 放大分母至 1:18000 再返回。
void setPose(MapView& map, int index)
{
    constexpr double pi = 3.14159265358979323846;
    const double angle = (index % routeLength) * 2 * pi / routeLength;
    const double blend = (1.0 - std::cos(angle)) * .5;
    map.setView({wreck.lon + .0022 * std::sin(angle), wreck.lat + .0015 + .0011 * blend},
                12000.0 * std::pow(1.5, blend));
}

// 所有身份从已绘视口的 SDK 拾取接口得到；深度面必须在沉船下方。
int hitOrder(const std::vector<enc::qt::FeatureHit>& hits, const char* kind, int rcid)
{
    const auto item = std::find_if(hits.begin(), hits.end(), [&](const auto& hit) {
        return hit.cellId == "US5BALBA" && hit.feature.objectClass == kind && hit.feature.recordId == rcid;
    });
    return item == hits.end() ? -1 : int(item - hits.begin());
}

// 同时核对 #352 沉船、#373 深度面、#583 安全等深线在原始地理位置。
void checkPicks(const MapView& map)
{
    const auto hits = map.featuresAt(project(map, wreck));
    const auto index = hitOrder(hits,"WRECKS",352);
    require(index >= 0 && hitOrder(hits,"DEPARE",373) > index, "wreck/depth area hit or draw order differs");
    require(hits[index].feature.attribute("VALSOU") == "3.1", "wreck source identity differs");
    const auto level = map.frameSafetyContours();
    require(level.size() == 1 && level[0].second && std::abs(*level[0].second - 15.2) < 1e-4,
            "incorrect effective safety contour");
    require(hitOrder(map.featuresAt(project(map, contour)), "DEPCNT", 583) >= 0, "safety contour not selectable");
}

// 单独测真实沉船的水域归纳及随设置改变的选符，输出可观察结果避免优化消去。
void timeRules(const enc::DayChart& chart)
{
#ifdef ENC_GPU_PROBE
    using enc::prepareHazard;
    using enc::hazardStyle;
#else
    using enc::qt::prepareHazard;
    using enc::qt::hazardStyle;
#endif
    require(!chart.wrecks.empty(), "fixture lacks source wrecks");
    enc::DepthDisplaySettings settings;
    std::vector<decltype(prepareHazard(chart.wrecks.front()))> compiled;
    const int rounds = std::max(1, 200000 / int(chart.wrecks.size()));
    const double calls = rounds * double(chart.wrecks.size());
    double check = 0;
    auto start = Clock::now();
    for (int i = 0; i < rounds; ++i)
        for (const auto& source : chart.wrecks)
            check += prepareHazard(source).dangerDepth;
    const double prepareNs = elapsedMs(start) * 1e6 / calls;
    for (const auto& source : chart.wrecks) compiled.push_back(prepareHazard(source));
    start = Clock::now();
    for (int i = 0; i < rounds; ++i) {
        settings.safetyContour = (i % 2 == 0) ? 5.0 : 10.0;
        for (const auto& item : compiled)
            check += static_cast<int>(hazardStyle(item, settings).glyph);
    }
    std::cout << "rule_samples=" << qRound64(calls) << " prepare_wreck_ns=" << prepareNs
              << " choose_wreck_ns=" << elapsedMs(start) * 1e6 / calls << " rule_checksum=" << check << '\n';
}

// 两套后端都从真实可见控件同步请求一帧，计入 GPU 完成等待、排除屏幕读回。
class Surface {
public:
    explicit Surface(MapView& map, bool gpu) : map_(map), target_(&map)
    {
#ifdef ENC_GPU_PROBE
        QObject::connect(&map, &MapView::chartFramePainted, &counter_, [this] { ++chartFrames_; });
        if (gpu) {
            map.setGpuRenderingEnabled(true);
            QElapsedTimer timer;
            timer.start();
            while (!map.gpuRenderingEnabled() && timer.elapsed() < 5000) {
                QApplication::processEvents();
                QThread::msleep(2);
            }
            gl_ = map.findChild<QOpenGLWidget*>(QStringLiteral("gpuMapCanvas"));
            require(map.gpuRenderingEnabled() && gl_ && gl_->isValid(), "hardware GPU backend unavailable");
            std::cout << "renderer=" << map.gpuRenderer().toStdString() << '\n';
            target_ = gl_;
        }
#else
        require(!gpu, "this baseline binary has no GPU backend");
#endif
        target_->installEventFilter(&counter_);
    }

    void paint()
    {
        const int oldCount = counter_.count;
#ifdef ENC_GPU_PROBE
        const int oldFrames = chartFrames_;
#endif
        target_->repaint();
        if (counter_.count == oldCount) QApplication::processEvents();
        require(counter_.count > oldCount, "expected an actual window paint");
#ifdef ENC_GPU_PROBE
        require(chartFrames_ == oldFrames + 1, "expected exactly one completed map frame");
        if (gl_) {
            gl_->makeCurrent();
            require(QOpenGLContext::currentContext() == gl_->context(), "lost GPU context");
            gl_->context()->functions()->glFinish();
            gl_->doneCurrent();
        }
#endif
    }

    QImage capture()
    {
#ifdef ENC_GPU_PROBE
        if (gl_) {
            auto frame = gl_->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
            require(frame.size() == map_.size(), "expected one physical pixel per logical pixel");
            return frame;
        }
#endif
        QImage frame(map_.size(), QImage::Format_RGB32);
        map_.render(&frame);
        return frame;
    }
private:
    MapView& map_;
    QWidget* target_;
    PaintCounter counter_;
#ifdef ENC_GPU_PROBE
    int chartFrames_ = 0;
    QOpenGLWidget* gl_ = nullptr;
#endif
};

// 排除首帧初始化，按同一视口路线重复三圈，四个固定视口另作图像核验。
void measure(MapView& map, Surface& surface)
{
    for (int i = 0; i < routeLength; ++i) { setPose(map,i); surface.paint(); }
    std::vector<double> samples;
    for (int i = 0; i < routeLength * 3; ++i) {
        const auto start = Clock::now();
        setPose(map,i);
        surface.paint();
        samples.push_back(elapsedMs(start));
    }
    std::sort(samples.begin(), samples.end());
    const auto percentile = [&](double p) { return samples[size_t(std::ceil(samples.size()*p))-1]; };
    std::cout << "frames=" << samples.size() << " frame_p50_ms=" << percentile(.50)
              << " frame_p95_ms=" << percentile(.95) << " frame_max_ms=" << samples.back() << '\n';
}

// 用原始记录单独绘制面积与等深线，剔除上方航标和文字后定点核对填色及线色。
void verifyDepthObjects(MapView& map, Surface& surface, const enc::DayChart& source)
{
    enc::DayChart controls;
    controls.objects = source.objects;
    for (const auto& feature : source.features) {
        const auto& object = source.objects.at(feature.objectIndex);
        if ((object.objectClass == "DEPARE" && object.recordId == 373) ||
            (object.objectClass == "DEPCNT" && object.recordId == 583))
            controls.features.push_back(feature);
    }
    map.setDayChart(0, &controls);
    for (int index : {0, 8, 16, 24}) {
        setPose(map,index);
        const auto image = surface.capture();
        const auto water = project(map,wreck), line = project(map,contour);
        require(hitOrder(map.featuresAt(water), "DEPARE", 373) >= 0, "control depth area missing");
        require(hitOrder(map.featuresAt(line), "DEPCNT", 583) >= 0, "control safety contour missing");
        require(wreck_probe::colorDelta(image.pixel(water), qRgb(115,182,239)) <= 3, "DEPVS fill differs");
        int ink = 0;
        for (int y = line.y()-6; y <= line.y()+6; ++y)
            for (int x = line.x()-6; x <= line.x()+6; ++x)
                ink += wreck_probe::colorDelta(image.pixel(x,y), qRgb(82,90,92)) <= 20;
        require(ink >= 5, "DEPSC line ink missing at surveyed vertex");
    }
}
// 移除单个源沉船作为负对照，确认图标来自该对象，其他海图内容保持原样。
void verify(MapView& map, Surface& surface, const enc::DayChart& chart, bool gpu,
            const QString& reference, bool write)
{
    auto noWreck = chart;
    const auto removed = std::remove_if(noWreck.wrecks.begin(), noWreck.wrecks.end(), [&](const auto& value) {
        return noWreck.objects.at(value.objectIndex).recordId == 352;
    });
    require(removed != noWreck.wrecks.end(), "missing source wreck");
    noWreck.wrecks.erase(removed, noWreck.wrecks.end());
    for (int index : {0, 8, 16, 24}) {
        setPose(map,index);
        checkPicks(map);
        const auto image = surface.capture();
        const auto center = project(map,wreck);
        map.setDayChart(0, &noWreck);
        require(hitOrder(map.featuresAt(center), "WRECKS", 352) == -1, "removed wreck remains selectable");
        const auto mask = wreck_probe::wreckInk(image, surface.capture(), center);
        wreck_probe::checkFrame(reference, write, gpu, index, image, mask);
        map.setDayChart(0, &chart);
    }
    verifyDepthObjects(map, surface, chart);
    std::cout << "verified_poses=4 wreck=352 depth_area=373 safety_contour=583\n";
}
} // namespace

// 读入仓库自带的 NOAA 单元，按要求复验软件画面或桌面 GPU 画面。
int main(int argc, char** argv)
{
    QApplication::setAttribute(Qt::AA_DisableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_Use96Dpi);
    QApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({QStringLiteral("gpu"), QStringLiteral("Use the GPU backend")});
    parser.addOption({QStringLiteral("reference"), QStringLiteral("Compare reference PNGs"), QStringLiteral("dir")});
    parser.addOption({QStringLiteral("save-reference"), QStringLiteral("Write new raster reference PNGs"), QStringLiteral("dir")});
    parser.addPositionalArgument(QStringLiteral("cell-directory"), QStringLiteral("US5BALBA edition 6, update 3"));
    parser.process(app);
    try {
        require(parser.positionalArguments().size() == 1, "expected directory containing US5BALBA.000");
        const bool gpu = parser.isSet("gpu"), write = parser.isSet("save-reference");
        require(!write || (!gpu && !parser.isSet("reference")), "save-reference requires the raster backend alone");
        const auto reference = parser.value(write ? "save-reference" : "reference");
        if (write) require(QDir().mkpath(reference), "cannot create reference directory");
        const auto start = Clock::now();
        const auto path = std::filesystem::u8path(parser.positionalArguments()[0].toUtf8().toStdString());
        const auto catalog = enc::readCatalog(path);
        require(catalog.cells.size() == 1 && catalog.cells.front().id == "US5BALBA" &&
                catalog.cells.front().edition == 6 && catalog.cells.front().update == 3, "wrong fixture/version");
        const double catalogMs = elapsedMs(start);
        const auto decode = Clock::now();
        const auto chart = enc::readDayChart(catalog.cells.front());
        require(chart.error.empty(), chart.error.c_str());
        const double decodeMs = elapsedMs(decode);
        MapView map;
        map.resize(640,480);
        map.setCatalog(&catalog);
        const auto compile = Clock::now();
        map.setDayChart(0,&chart);
        const double compileMs = elapsedMs(compile);
        map.setDepthDisplaySettings({10,10,false});
        setPose(map,0);
        map.show();
        QApplication::processEvents();
        require(map.devicePixelRatioF() == 1.0, "unexpected device pixel ratio");
        Surface surface(map,gpu);
        std::cout << std::fixed << std::setprecision(4) << "backend=" << (gpu ? "gpu" : "raster")
                  << " width=" << map.width() << " height=" << map.height() << " dpi=" << map.logicalDpiX()
                  << " catalog_ms=" << catalogMs << " decode_ms=" << decodeMs
                  << " build_portrayal_and_index_ms=" << compileMs << '\n';
        timeRules(chart);
        measure(map,surface);
        verify(map,surface,chart,gpu,reference,write);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}