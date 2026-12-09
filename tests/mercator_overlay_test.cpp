// 以 GDAL 的 EPSG:3857 输出独立核对港图笔迹、桌面交互和跨日期线高纬海域。
#include "main_window.h"
#include <enc/day_chart.h>
#include <enc/qt/chart_overlay.h>
#include <ogr_spatialref.h>

#include <QCheckBox>
#include <QLabel>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <QtTest>
#include <QOpenGLWidget>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <memory>

namespace {
using enc::qt::ChartOverlay;
using enc::qt::OverlayFrame;
using enc::qt::OverlayProjection;

// 来源为 NOAA 港图的独立经纬度控制点；颜色用于在关闭海图后找到宿主绘制的标记。
struct Control {
    enc::GeoPoint position;
    const char* objectClass;
    int recordId;
    QRgb marker;
};
constexpr std::array<Control,3> controls{{
    {{-76.5779364,39.2159234}, "WRECKS",352,qRgb(173,41,73)},
    {{-76.5773056,39.2145106}, "BOYLAT",14,qRgb(8,117,74)},
    {{-76.5753935,39.2203875}, "DEPCNT",583,qRgb(101,70,171)}
}};

// GDAL 按经、纬次序输出 EPSG:3857 的东、北坐标；再换成西北为原点、世界宽一的坐标。
QPointF referenceWorld(enc::GeoPoint point)
{
    static const std::unique_ptr<OGRCoordinateTransformation, decltype(&OGRCoordinateTransformation::DestroyCT)>
        transform([] {
            OGRSpatialReference source, target;
            if (source.importFromEPSG(4326) != OGRERR_NONE || target.importFromEPSG(3857) != OGRERR_NONE)
                return static_cast<OGRCoordinateTransformation*>(nullptr);
            source.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
            target.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
            return OGRCreateCoordinateTransformation(&source, &target);
        }(), &OGRCoordinateTransformation::DestroyCT);
    if (!transform || !transform->Transform(1, &point.lon, &point.lat))
        qFatal("GDAL EPSG:4326 to EPSG:3857 failed");
    constexpr double circumference = 40075016.68557849;
    return {.5 + point.lon / circumference, .5 - point.lat / circumference};
}

// 取固定的宿主相机，把地理中心放在给定逻辑像素。
QTransform camera(QPointF world, QPointF screen, double pixelsPerWorld)
{
    return {pixelsPerWorld, 0, 0, pixelsPerWorld,
            screen.x() - pixelsPerWorld * world.x(), screen.y() - pixelsPerWorld * world.y()};
}

// 只保留指定源记录的几何。透明背景上出现的每个笔迹都来自被测对象。
enc::DayChart onlyObject(const enc::DayChart& chart, const Control& control)
{
    enc::DayChart result;
    result.objects = chart.objects;
    const auto matches = [&](const auto& part) {
        const auto& info = chart.objects.at(part.objectIndex);
        return info.objectClass == control.objectClass && info.recordId == control.recordId;
    };
    const auto copy = [&](const auto& parts, auto& output) {
        std::copy_if(parts.begin(), parts.end(), std::back_inserter(output), matches);
    };
    copy(chart.wrecks, result.wrecks);
    copy(chart.features, result.features);
    copy(chart.navPoints, result.navPoints);
    copy(chart.lookupFeatures, result.lookupFeatures);
    return result;
}

// 在实际海图图层中按给定帧出图，透明像素表示宿主底图应保留。
QImage render(const ChartOverlay& overlay, const OverlayFrame& frame,
              const enc::DepthDisplaySettings& settings = {})
{
    QImage image(frame.screenRect.size().toSize(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    overlay.paint(painter, frame, settings);
    painter.end();
    return image;
}

// 对比局部图示边缘，两种栅格化内任一可见像素均应在对方一像素邻域找到对应笔迹。
bool strokesMatch(const QImage& source, const QImage& reference, const QRect& patch)
{
    for (int y = patch.top(); y <= patch.bottom(); ++y) {
        for (int x = patch.left(); x <= patch.right(); ++x) {
            if (qAlpha(source.pixel(x,y)) < 48)
                continue;
            bool found = false;
            for (int sy = y - 1; sy <= y + 1 && !found; ++sy)
                for (int sx = x - 1; sx <= x + 1; ++sx)
                    found |= qAlpha(reference.pixel(sx,sy)) >= 48;
            if (!found) return false;
        }
    }
    return true;
}

// 从真实控件取得逻辑像素快照。
QImage snapshot(QWidget* canvas)
{
    const auto image=canvas->findChild<QOpenGLWidget*>("nativeGlCanvas")->grabFramebuffer();
    return image.scaled(canvas->size(),Qt::IgnoreAspectRatio,Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
}

// 排除图框边沿的同色刻度，以十字的包围盒中心恢复宿主所画的标位。
QPointF markerCenter(const QImage& image, QRgb color)
{
    const auto area = image.rect().adjusted(32,32,-32,-32);
    QRect ink;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = area.left(); x <= area.right(); ++x)
            if (row[x] == color)
                ink |= QRect(x, y, 1, 1);
    }
    return ink.isEmpty() ? QPointF(-1,-1) : QRectF(ink).center();
}
}

// 将图层本身的位置、宿主的独立标位和真实窗口返回的源对象分别验证。
class MercatorOverlayTest final : public QObject {
    Q_OBJECT
private slots:
    // 源对象单独出图，以排除海图背景、浮标同位灯光或其他线条造成的假阳性。
    void recordStrokes()
    {
        const auto catalog = enc::readCatalog(std::filesystem::u8path(ENC_UPDATE_FIXTURE_DIR));
        QCOMPARE(catalog.cells.size(), std::size_t(1));
        const auto& cell = catalog.cells.front();
        QVERIFY(cell.id == "US5BALBA" && cell.edition == 6 && cell.update == 3);
        const auto chart = enc::readDayChart(cell);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        enc::DepthDisplaySettings settings{10,10,false};
        settings.textGroups.clear();
        const auto center = referenceWorld(controls[0].position);
        for (const auto& control : controls) {
            const auto single = onlyObject(chart,control);
            const ChartOverlay layer(cell, single, OverlayProjection::WebMercator);
            const ChartOverlay geographic(cell, single);
            const auto world = referenceWorld(control.position);
            for (const QPointF at : {QPointF(330,360), QPointF(45,360)}) {
                const OverlayFrame frame{camera(center, at, 16000000), QRectF(0,0,760,580), 12000};
                const auto anchor = frame.worldToScreen.map(world);
                const auto expected = anchor.toPoint();
                const auto image = render(layer, frame, settings);
                // 在独立真值上放置旧图示，在此点用 EPSG:3857 的经纬向局部比例复现应有笔迹。
                const double sx = frame.worldToScreen.m11() / 360.;
                const double sy = sx / std::cos(control.position.lat * std::acos(-1.) / 180.);
                const QTransform tangent(sx,0,0,sy,anchor.x()-sx*control.position.lon,
                                         anchor.y()+sy*control.position.lat);
                const auto oracle = render(geographic, {tangent, frame.screenRect, frame.scaleDenominator}, settings);
                const QRect shape(expected - QPoint(18,18), QSize(37,37));
                QVERIFY(image.rect().contains(shape.adjusted(-1,-1,1,1)));
                QVERIFY2(strokesMatch(image,oracle,shape) && strokesMatch(oracle,image,shape), control.objectClass);
                const QRect patch(expected - QPoint(7,7), QSize(15,15));
                QVERIFY(image.rect().contains(patch));
                int ink = 0;
                for (int y = patch.top(); y <= patch.bottom(); ++y)
                    for (int x = patch.left(); x <= patch.right(); ++x)
                        ink += qAlpha(image.pixel(x,y)) >= 48;
                QVERIFY2(ink >= 3, control.objectClass);
                const auto hits = layer.featuresAt(expected, frame, image.logicalDpiX(), settings);
                QVERIFY2(std::any_of(hits.begin(), hits.end(), [&](const auto& hit) {
                    return hit.cellId == cell.id && hit.feature.recordId == control.recordId &&
                           hit.feature.objectClass == control.objectClass;
                }), control.objectClass);
            }
        }
    }

    // 纬度 79° 至 81° 的跨日期线水域，两侧应相接，空洞和外界仍透出底图。
    void highLatitudeAndDateline()
    {
        const enc::Polygon extent{{{178,79},{-178,79},{-178,81},{178,81},{178,79}}, {}};
        enc::Cell cell;
        cell.id = "HIGH";
        cell.coverage = {extent};
        cell.coverage[0].holes = {{{179.8,79.8},{-179.8,79.8},{-179.8,80.2},{179.8,80.2},{179.8,79.8}}};
        enc::DayChart chart;
        chart.objects.push_back({"DEPARE","",7});
        enc::DayFeature feature;
        feature.depthMin = 1.8;
        feature.depthMax = 3.6;
        feature.areas = {extent};
        feature.objectIndex = 0;
        chart.features.push_back(feature);
        const ChartOverlay layer(cell, chart, OverlayProjection::WebMercator);
        for (const double seam : {0.,1.}) {
            const OverlayFrame frame{camera({seam,referenceWorld({180,80}).y()}, {180,180}, 8500),
                                     QRectF(0,0,360,360), 12000};
            const auto image = render(layer,frame);
            for (const enc::GeoPoint point : {enc::GeoPoint{179,80},{-179,80},{179.9,80},{-179.9,80},{177,80},{179,81.1}}) {
                auto world = referenceWorld(point);
                world.rx() += std::round(seam - world.x());
                const auto pixel = frame.worldToScreen.map(world).toPoint();
                QVERIFY(image.rect().contains(pixel));
                const bool wet = std::abs(point.lon) == 179 && point.lat == 80;
                QCOMPARE(qAlpha(image.pixel(pixel)) > 0, wet);
                const auto hits = layer.featuresAt(pixel,frame,image.logicalDpiX());
                QCOMPARE(!hits.empty(), wet);
                if (wet) {
                    QCOMPARE(hits.front().feature.recordId, 7);
                    QVERIFY(hits.front().cellId == "HIGH");
                }
            }
        }
    }

    // 直接向 Demo 发鼠标事件，在三个标位开关图层、拖动到边缘并围绕浮标缩放。
    void harborInDemo()
    {
        MainWindow window;
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR), "mercator-wreck352");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QWidget*>("overlayCanvas"), 20000);
        auto* canvas = window.findChild<QWidget*>("overlayCanvas");
        auto* status = window.findChild<QLabel*>("nativeFrameStatus");
        QTRY_VERIFY_WITH_TIMEOUT(status && status->property("ready").toBool(),15000);
        auto* visible = window.findChild<QCheckBox*>("overlayVisible");
        auto* hit = window.findChild<QLabel*>("overlayHit");
        QVERIFY(visible && hit && visible->isChecked());
        QTest::mouseClick(visible, Qt::LeftButton);
        std::array<QPointF,3> positions, world;
        for (size_t i = 0; i < controls.size(); ++i)
            world[i] = referenceWorld(controls[i].position);
        // 三处 GDAL 真值决定初始包围盒。按 1:12000 换算像素，并为控件图框与标记留边。
        const auto [left,right] = std::minmax({world[0].x(),world[1].x(),world[2].x()});
        const auto [top,bottom] = std::minmax({world[0].y(),world[1].y(),world[2].y()});
        const QPointF center((left+right)*.5,(top+bottom)*.5);
        const QRectF plot = QRectF(canvas->rect()).adjusted(24,24,-24,-24);
        // 球面墨卡托在此平行圈的周长等于赤道周长除以 cosh(投影北距/地球半径)。
        const double parallel = 40075016.68557849 / std::cosh(std::acos(-1.)*(1.-2.*center.y()));
        const double scale = std::min({parallel * canvas->logicalDpiX() / (.0254 * 12000),
                                       (plot.width()-60.)/(right-left), (plot.height()-60.)/(bottom-top)});
        const auto transform = camera(center,plot.center(),scale);
        for (size_t i = 0; i < controls.size(); ++i)
            positions[i] = transform.map(world[i]);
        // 十字包围盒由成图像素量取；与独立预测坐标的欧氏距离以逻辑像素报告。
        const auto markerError = [&](const char* stage) {
            const auto base = snapshot(canvas);
            double maximum = 0;
            for (size_t i = 0; i < controls.size(); ++i) {
                const auto actual = markerCenter(base,controls[i].marker);
                maximum = std::max(maximum,QLineF(actual,positions[i]).length());
            }
            qInfo("marker_error stage=%s max_logical_px=%.3f canvas=%dx%d dpi=%d",
                  stage,maximum,canvas->width(),canvas->height(),canvas->logicalDpiX());
            return maximum;
        };
        QVERIFY(markerError("initial") < 2.);

        // 每次检查均从记录的地理位置或鼠标操作推导位置，不能读取 SDK 拾取索引。
        const auto checkPicks = [&] {
            QVERIFY(!snapshot(canvas).isNull());
            for (size_t i = 0; i < controls.size(); ++i) {
                QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, positions[i].toPoint());
                const auto record = QStringLiteral("%1 #%2").arg(controls[i].objectClass).arg(controls[i].recordId);
                QVERIFY2(hit->text().contains(record), qPrintable(record + " / " + hit->text()));
            }
        };
        QTest::mouseClick(visible, Qt::LeftButton);
        checkPicks();
        QTest::mouseClick(visible, Qt::LeftButton);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, positions[0].toPoint());
        QVERIFY(hit->text().isEmpty());
        const QPoint press = positions[0].toPoint();
        const QPoint delta(62 - press.x(), 0);
        QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, press);
        QMouseEvent move(QEvent::MouseMove, QPointF(press + delta), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &move);
        QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, press + delta);
        for (auto& position : positions) position += delta;
        QVERIFY(markerError("drag") < 2.);
        const QPoint buoy = positions[1].toPoint();
        QWheelEvent wheel(buoy, canvas->mapToGlobal(buoy), {}, QPoint(0,-120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(canvas, &wheel);
        for (auto& position : positions)
            position = QPointF(buoy) + (position - buoy) / 1.35;
        QVERIFY(markerError("zoom") < 2.);
        QTest::mouseClick(visible, Qt::LeftButton);
        checkPicks();
    }
};

QTEST_MAIN(MercatorOverlayTest)
#include "mercator_overlay_test.moc"
