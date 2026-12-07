// 用原港图的控制点和独立宿主画布检验单元叠加的图示、点选与有效绘制范围。
#include <enc/day_chart.h>
#include <enc/qt/chart_overlay.h>
#include <enc/qt/map_view.h>
#include "../sdk/qt/coverage_portrayal.h"

#include <QPainter>
#include <QtTest>
#include <QtMath>
#include <algorithm>

namespace {
using enc::qt::ChartOverlay;
using enc::qt::FeatureHit;
using enc::qt::OverlayFrame;

constexpr enc::GeoPoint wreck{-76.5779364, 39.2159234};
constexpr enc::GeoPoint contour{-76.5753935, 39.2203875};

// 由对象所属单元、类别和 RCID 共同定位源记录。
auto record(const std::vector<FeatureHit>& hits, const char* cell, const char* kind, int id)
{
    return std::find_if(hits.begin(), hits.end(), [&](const auto& hit) {
        return hit.cellId == cell && hit.feature.objectClass == kind && hit.feature.recordId == id;
    });
}

// 构造有外环的矩形海域，供测试将覆盖、空洞和排除区放在不同像素。
enc::Polygon box(double west, double east, double south, double north)
{
    return {{{west,south}, {east,south}, {east,north}, {west,north}, {west,south}}, {}};
}

// 在指定几何中写入一个可辨认的浅水区，供覆盖与世界副本两种测试复用。
enc::DayChart waterChart(const enc::Polygon& polygon)
{
    enc::DayChart chart;
    chart.objects.push_back({"DEPARE", "", 7});
    enc::DayFeature area;
    area.areas = {polygon};
    area.depthMin = 1.8;
    area.depthMax = 3.6;
    area.objectIndex = 0;
    chart.features.push_back(area);
    return chart;
}

// 沿用港图基准中的线色容差识别抗锯齿像素；与旧画面的对照仍逐像素相等。
int countInk(const QImage& patch, QRgb color, int tolerance = 0)
{
    int count = 0;
    for (int y = 0; y < patch.height(); ++y) {
        for (int x = 0; x < patch.width(); ++x) {
            const auto pixel = patch.pixel(x,y);
            if (std::max({std::abs(qRed(pixel) - qRed(color)), std::abs(qGreen(pixel) - qGreen(color)),
                          std::abs(qBlue(pixel) - qBlue(color))}) <= tolerance)
                ++count;
        }
    }
    return count;
}
}

// 叠加使用调用方给出的屏幕矩形和地理变换，并且宿主对既有底图保持所有权。
class ChartOverlayTest final : public QObject {
    Q_OBJECT
private slots:
    // 港图沉船、周围浅水色和安全等深线须与已经验收的同尺度 MapView 笔迹相同。
    void harborMatchesReference()
    {
        const auto catalog = enc::readCatalog(std::filesystem::u8path(ENC_UPDATE_FIXTURE_DIR));
        QCOMPARE(catalog.cells.size(), std::size_t{1});
        const auto& cell = catalog.cells.front();
        QVERIFY(cell.id == "US5BALBA");
        QCOMPARE(cell.edition, 6);
        QCOMPARE(cell.update, 3);
        const auto chart = enc::readDayChart(cell);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        enc::DepthDisplaySettings settings{10, 10, false};
        settings.textGroups.clear();
        const enc::GeoPoint center{wreck.lon, (wreck.lat + contour.lat) / 2};
        enc::qt::MapView reference;
        reference.resize(760, 540);
        reference.setCatalog(&catalog);
        reference.setDayChart(0, &chart);
        reference.setDepthDisplaySettings(settings);
        reference.setView(center, 12000);

        const double pixels = reference.viewport().pixelsPerDegree;
        QTransform transform;
        transform.translate(reference.width() / 2., reference.height() / 2.);
        transform.scale(pixels, pixels);
        transform.translate(-center.lon, center.lat);
        const OverlayFrame frame{transform, QRectF(reference.rect()), 12000};
        ChartOverlay overlay(cell, chart);
        QImage original(reference.size(), QImage::Format_RGB32);
        original.setDotsPerMeterX(qRound(reference.logicalDpiX() / .0254));
        original.setDotsPerMeterY(qRound(reference.logicalDpiY() / .0254));
        QImage actual = original.copy();
        reference.render(&original);
        QPainter painter(&actual);
        // 安全线紧邻无数据区。此处先铺旧视图相同的背景，以便连抗锯齿边缘也能逐像素比较。
        enc::qt::CoveragePortrayal::noData(painter, frame.screenRect, reference.logicalDpiX(), enc::ColorScheme::Day);
        overlay.paint(painter, frame, settings);
        painter.end();

        const QPoint hull = transform.map(QPointF(wreck.lon, -wreck.lat)).toPoint();
        const QPoint line = transform.map(QPointF(contour.lon, -contour.lat)).toPoint();
        const auto atHull = overlay.featuresAt(hull, frame, reference.logicalDpiX(), settings);
        const auto ship = record(atHull, "US5BALBA", "WRECKS", 352);
        const auto water = record(atHull, "US5BALBA", "DEPARE", 373);
        QVERIFY(ship != atHull.end() && water != atHull.end() && ship < water);
        QVERIFY(ship->feature.attribute("VALSOU") == "3.1");
        const auto atLine = overlay.featuresAt(line, frame, reference.logicalDpiX(), settings);
        const auto safety = record(atLine, "US5BALBA", "DEPCNT", 583);
        QVERIFY(safety != atLine.end() && safety->feature.attribute("VALDCO") == "15.2");

        const int radius = qCeil(18 * reference.logicalDpiX() / 96.);
        for (const auto& anchor : {hull, line}) {
            const auto patch = QRect(anchor, QSize(1, 1)).adjusted(-radius, -radius, radius, radius);
            QVERIFY(actual.rect().contains(patch));
            QCOMPARE(actual.copy(patch), original.copy(patch));
        }
        const auto hullPixels = actual.copy(QRect(hull - QPoint(12,12), QSize(25,25)));
        QVERIFY(countInk(hullPixels, qRgb(115,182,239)) > 10);
        const auto linePixels = actual.copy(QRect(line - QPoint(6,6), QSize(13,13)));
        QVERIFY(countInk(linePixels, qRgb(82,90,92), 20) >= 5);
    }

    // 即使水深面跨越整个画布，视口、宿主裁剪、单元边界、内环及排除区仍分别生效。
    void honorsHostCanvas()
    {
        enc::Cell cell;
        cell.id = "TEST";
        cell.coverage = {box(0, 4, 0, 3)};
        cell.coverage.front().holes.push_back(box(1, 2, 1, 2).outer);
        cell.exclusions = {box(3, 4, 2, 3)};
        const auto chart = waterChart(box(-5, 8, -4, 7));
        ChartOverlay overlay(cell, chart);
        const OverlayFrame frame{QTransform(30, 0, 0, 30, 60, 145), QRectF(30,20,180,120), 12000};

        QImage image(240, 160, QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                image.setPixel(x, y, qRgb((x*3)%256, (y*5)%256, 150));
        const QImage base = image;
        QPainter painter(&image);
        painter.setClipRect(QRect(0,0,170,160));
        painter.translate(11, 7);
        painter.setPen(QPen(Qt::red, 3));
        const auto beforeTransform = painter.worldTransform();
        const auto beforeClip = painter.clipRegion();
        const auto beforeHints = painter.renderHints();
        overlay.paint(painter, frame);
        QCOMPARE(painter.clipRegion(), beforeClip);
        QCOMPARE(painter.renderHints(), beforeHints);
        QCOMPARE(painter.worldTransform(), beforeTransform);
        QCOMPARE(painter.pen(), QPen(Qt::red, 3));
        painter.end();
        const QPoint wet(75, 100);
        QCOMPARE(image.pixel(wet), qRgb(115,182,239));
        const auto wetHits = overlay.featuresAt(wet, frame, image.logicalDpiX());
        QVERIFY(record(wetHits, "TEST", "DEPARE", 7) != wetHits.end());
        // 所有窗口均避开抗锯齿边缘；原底图的渐变应逐像素保存。
        for (const auto& dry : {QPoint(47,60), QPoint(105,100), QPoint(160,70), QPoint(80,143)}) {
            const auto sample = QRect(dry - QPoint(2,2), QSize(5,5));
            QCOMPARE(image.copy(sample), base.copy(sample));
            QVERIFY(overlay.featuresAt(dry, frame, image.logicalDpiX()).empty());
        }
        const QRect hostClipped(172,90,6,16);
        QCOMPARE(image.copy(hostClipped), base.copy(hostClipped));
    }

    // 跨日期线海域的东西两侧在连续宿主经度中相邻，任意相距整圈的相机均给出同一幅图。
    void wrappedHostLongitude()
    {
        enc::Cell cell;
        cell.id = "DATE";
        cell.coverage = {box(179, -179, -1, 1)};
        ChartOverlay overlay(cell, waterChart(cell.coverage.front()));
        QImage base(200, 120, QImage::Format_RGB32);
        base.fill(Qt::magenta);
        QImage first;
        for (const double center : {180., -180., 360. * 1e11 + 180.}) {
            const OverlayFrame frame{QTransform(40, 0, 0, 40, 100 - center * 40, 60), QRectF(base.rect()), 12000};
            QImage image = base;
            QPainter painter(&image);
            overlay.paint(painter, frame);
            painter.end();
            for (const auto& water : {QPoint(80,60), QPoint(120,60)}) {
                QCOMPARE(image.pixel(water), qRgb(115,182,239));
                const auto hits = overlay.featuresAt(water, frame, image.logicalDpiX());
                QVERIFY(record(hits, "DATE", "DEPARE", 7) != hits.end());
            }
            QCOMPARE(image.pixel(20,60), base.pixel(20,60));
            QVERIFY(overlay.featuresAt(QPoint(20,60), frame, image.logicalDpiX()).empty());
            if (first.isNull())
                first = image;
            else
                QCOMPARE(image, first);
        }
        // 超出两圈宽度的无效宿主视口不得写到底图，点选也应为空。
        const OverlayFrame invalid{QTransform(.1, 0, 0, 40, 82, 60), QRectF(base.rect()), 12000};
        QImage image = base;
        QPainter painter(&image);
        overlay.paint(painter, invalid);
        painter.end();
        QCOMPARE(image, base);
        QVERIFY(overlay.featuresAt(QPoint(100,60), invalid, image.logicalDpiX()).empty());
    }
};

QTEST_MAIN(ChartOverlayTest)
#include "chart_overlay_test.moc"
