// 在同一个 Qt 栅格窗口上重放港内平移和以浮标为锚的缩放，成对测量两种投影。
#include <enc/day_chart.h>
#include <enc/qt/chart_overlay.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using enc::qt::ChartOverlay;
using enc::qt::OverlayFrame;
using enc::qt::OverlayProjection;
constexpr double radians = 3.14159265358979323846 / 180.;
constexpr double equatorialMetersPerDegree = 6378137. * radians;
constexpr enc::GeoPoint wreck{-76.5779364, 39.2159234}, buoy{-76.5773056, 39.2145106};

// 在宽度为 360 的世界中生成相机路线，便于直接指定屏幕移动距离。
QPointF mercatorDegrees(enc::GeoPoint p)
{
    return {p.lon, -std::asinh(std::tan(p.lat * radians)) / radians};
}

// 每个停靠点的两帧采用同一地理中心、水平地面比例尺和窗口尺寸。
struct Pose {
    OverlayFrame geographic, mercator;
};

// 先把沉船拖到左边缘，再保持浮标像素固定放大；沿原路返回。
std::vector<Pose> cameraRoute(QSize size, int dpi)
{
    const auto hull = mercatorDegrees(wreck);
    const auto mark = mercatorDegrees(buoy);
    const QPointF midpoint(size.width() / 2., size.height() / 2.);
    const double initialPixels = equatorialMetersPerDegree * std::cos(wreck.lat * radians) * dpi / (.0254 * 20000.);
    const QPointF shift(size.width() * .40, -size.height() * .12);
    const QPointF edgeCenter = hull + shift / initialPixels;
    const auto pose = [&](QPointF center, double pixels) {
        const double latitude = std::atan(std::sinh(-center.y() * radians)) / radians;
        const double scale = equatorialMetersPerDegree * std::cos(latitude * radians) * dpi / (.0254 * pixels);
        const QRectF viewport(QPointF{}, QSizeF(size));
        const QPointF normalized = (center + QPointF(180,180)) / 360.;
        const double world = pixels * 360.;
        return Pose{
            {QTransform(pixels,0,0,pixels,midpoint.x()-center.x()*pixels,midpoint.y()+latitude*pixels), viewport,scale},
            {QTransform(world,0,0,world,midpoint.x()-normalized.x()*world,midpoint.y()-normalized.y()*world), viewport,scale}};
    };
    std::vector<Pose> route;
    for (int step = 0; step <= 16; ++step)
        route.push_back(pose(hull + shift * (step / 16.) / initialPixels, initialPixels));
    for (int step = 1; step <= 16; ++step) {
        const double zoom = std::pow(1.5, step / 16.);
        route.push_back(pose(mark - (mark - edgeCenter) / zoom, initialPixels * zoom));
    }
    for (int step = 31; step > 0; --step)
        route.push_back(route[step]);
    return route;
}

// 同步重绘真实窗口，确保每个计时样本都实际产生一帧。
class BenchWindow final : public QWidget {
public:
    BenchWindow()
    {
        setWindowTitle(QStringLiteral("Web Mercator 海图帧耗时复验"));
        setFixedSize(960,640);
        setAttribute(Qt::WA_OpaquePaintEvent);
        settings_.safetyContour = settings_.safetyDepth = 10;
        settings_.showSoundings = false;
        settings_.textGroups.clear();
    }

    // 帧参数已在计时外生成；测量窗口清底、SDK 图元筛选、栅格绘图及同步重绘返回。
    double draw(const ChartOverlay& layer, const OverlayFrame& frame)
    {
        overlay_ = &layer;
        frame_ = frame;
        const auto previous = frameCount_;
        QElapsedTimer timer;
        timer.start();
        repaint();
        const auto elapsed = timer.nsecsElapsed();
        if (frameCount_ != previous + 1)
            throw std::runtime_error("synchronous window repaint did not produce one frame");
        return elapsed / 1e6;
    }

protected:
    // 两种投影使用同一绘图表面和显示参数；底色保留无数据区。
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(240,244,238));
        if (overlay_)
            overlay_->paint(painter, frame_, settings_);
        ++frameCount_;
    }

private:
    const ChartOverlay* overlay_ = nullptr;
    OverlayFrame frame_;
    enc::DepthDisplaySettings settings_;
    int frameCount_ = 0;
};

// 一轮包含整个往返路线。每个分位数取排序后最接近的上秩。
void runRoute(BenchWindow& window, const ChartOverlay& layer, const std::vector<Pose>& route, bool mercator, int round)
{
    std::vector<double> times;
    for (const auto& pose : route)
        times.push_back(window.draw(layer, mercator ? pose.mercator : pose.geographic));
    if (round == 0)
        return;
    std::sort(times.begin(), times.end());
    const auto percentile = [&](double fraction) { return times[static_cast<size_t>(std::ceil(fraction*times.size()))-1]; };
    std::cout << round << ',' << (mercator ? "mercator" : "geographic") << ',' << times.size()
              << ',' << percentile(.50) << ',' << percentile(.95) << '\n';
}
}

// 只接受固定版本的 NOAA 港图。两种投影各编译一次，预热后交替先后顺序。
int main(int argc, char** argv)
{
    QApplication app(argc,argv);
    try {
        const auto args = app.arguments();
        if (args.size() != 2)
            throw std::runtime_error("usage: mercator_route_probe <US5BALBA directory>");
        const auto catalog = enc::readCatalog(std::filesystem::u8path(args.at(1).toUtf8().toStdString()));
        const auto cell = std::find_if(catalog.cells.begin(), catalog.cells.end(), [](const auto& c) {
            return c.id == "US5BALBA" && c.edition == 6 && c.update == 3;
        });
        if (cell == catalog.cells.end())
            throw std::runtime_error("missing US5BALBA edition 6 update 3");
        const auto chart = enc::readDayChart(*cell);
        if (!chart.error.empty())
            throw std::runtime_error(chart.error);
        const ChartOverlay geographic(*cell,chart);
        const ChartOverlay mercator(*cell,chart,OverlayProjection::WebMercator);
        BenchWindow window;
        window.show();
        QApplication::processEvents();
        const auto route = cameraRoute(window.size(),window.logicalDpiX());
        std::cout << "QWidget " << window.width() << 'x' << window.height() << " dpi=" << window.logicalDpiX()
                  << " dpr=" << window.devicePixelRatioF() << " platform=" << app.platformName().toStdString()
                  << "\nround,projection,frames,p50_ms,p95_ms\n" << std::fixed << std::setprecision(3);
        for (int round = 0; round <= 6; ++round) {
            for (const bool web : {round % 2 == 0, round % 2 != 0})
                runRoute(window, web ? mercator : geographic, route, web, round);
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
