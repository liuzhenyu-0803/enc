// 在真实窗口保存固定沿岸和接缝视口的像素与拾取结果，用于同一后端前后对照。
#include "main_window.h"
#include "viewport_route_timing.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QOpenGLWidget>
#include <QTemporaryDir>
#include <iostream>

namespace {
using route_probe::require;
using enc::qt::MapView;

// 用同一经纬度定位地理控制点，坐标单位为地图控件的逻辑像素。
QPointF screenPoint(const MapView& map, double lon, double lat)
{
    const auto view = map.viewport();
    return {(lon-view.bounds.left())*view.pixelsPerDegree, (-lat-view.bounds.top())*view.pixelsPerDegree};
}

// 保留重叠要素的命中顺序、源图和记录号；固定地理控制点还必须命中指定图幅。
QJsonArray picks(const MapView& map, QPointF point, const QString& expectedCell = {})
{
    require(map.rect().contains(point.toPoint()), "control outside map");
    QJsonArray rows;
    for (const auto& hit : map.featuresAt(point)) {
        const auto cell = QString::fromStdString(hit.cellId);
        require(expectedCell.isEmpty() || cell == expectedCell, "unexpected cell at control");
        rows.append(cell + "/" + QString::fromStdString(hit.feature.objectClass) + "/" +
                    QString::number(hit.feature.recordId));
    }
    require(expectedCell.isEmpty() || !rows.isEmpty(), "empty control");
    return rows;
}

// 读取已发布帧，完整像素逐行散列；保留 PNG 供像素变化时定位原因。
QJsonObject capture(route_probe::FrameClock& trace, const QDir& output, bool gpu, bool coast)
{
    auto& map = trace.map;
    trace.begin();
    map.setView({-76.575,39.224}, coast ? 180000 : 12000);
    trace.wait([&] { return trace.detailAt >= 0; });
    require(map.frameSafetyContours().size() == (coast ? 1U : 3U), "unexpected frame composition");
    require(map.gpuRenderingEnabled() == gpu, "unexpected backend");
    auto* canvas = map.findChild<QOpenGLWidget*>("gpuMapCanvas");
    require(!gpu || canvas, "missing GPU surface");
    auto frame = (gpu ? canvas->grabFramebuffer() : map.grab().toImage()).convertToFormat(QImage::Format_RGB32);
    require(!frame.isNull(), "empty frame");
    const auto name = QString(gpu ? "gpu-" : "raster-") + (coast ? "coast" : "seam");
    require(frame.save(output.filePath(name + ".png")), "cannot save frame");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (int y = 0; y < frame.height(); ++y)
        hash.addData(reinterpret_cast<const char*>(frame.constScanLine(y)), 4*frame.width());
    QJsonArray controls, grid;
    controls.append(picks(map, screenPoint(map,-76.576,39.222), coast ? "US3MD1AA" : "US5BALBA"));
    controls.append(picks(map, screenPoint(map,-76.574,39.222), coast ? "US3MD1AA" : "US5BALBB"));
    controls.append(picks(map, screenPoint(map,-76.575,39.227), "US3MD1AA"));
    for (int y = 60; y < map.height(); y += 120)
        for (int x = 50; x < map.width(); x += 100)
            grid.append(picks(map,{double(x),double(y)}));
    return {{"name",name}, {"sha256",QString::fromLatin1(hash.result().toHex())},
            {"width",frame.width()}, {"height",frame.height()}, {"controls",controls}, {"grid",grid}};
}
} // namespace

// 两个后端使用与性能路线相同的相机、尺寸和 DPI 策略，单独运行以免截图干扰帧计时。
int main(int argc, char** argv)
{
    QApplication::setAttribute(Qt::AA_DisableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_Use96Dpi);
    QApplication app(argc,argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"gpu","Capture the hardware OpenGL framebuffer"});
    parser.addPositionalArgument("fixtures","Directory with the three Baltimore cells");
    parser.addPositionalArgument("output","Output directory for PNG frames");
    parser.process(app);
    try {
        const auto paths = parser.positionalArguments();
        require(paths.size() == 2,"expected fixture and output directories");
        const QDir output(paths[1]);
        require(output.mkpath("."),"cannot create output directory");
        QTemporaryDir index;
        require(index.isValid(),"cannot create temporary index");
        qputenv("ENC_CATALOG_CACHE_DIRECTORY",index.path().toUtf8());
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        require(map,"missing map");
        route_probe::FrameClock trace(*map);
        map->setFixedSize(800,600);
        window.show();
        QApplication::processEvents();
        const bool gpu = parser.isSet("gpu");
        if (gpu) {
            map->setGpuRenderingEnabled(true);
            trace.wait([&] { return map->gpuRenderingEnabled(); });
        }
        trace.begin();
        window.openDirectory(paths[0]);
        trace.wait([&] { return trace.detailAt >= 0; });
        const QJsonArray images{capture(trace,output,gpu,false),capture(trace,output,gpu,true)};
        const QJsonObject report{{"renderer",map->gpuRenderer()}, {"dpi",map->logicalDpiX()},
                                 {"dpr",map->devicePixelRatioF()}, {"frames",images}};
        std::cout << QJsonDocument(report).toJson(QJsonDocument::Compact).constData() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
