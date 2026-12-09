// 用同一相机的大视口中心裁片，核对小视口真实拼图上的屏边笔迹和点选。
#include "../sdk/qt/day_portrayal.h"
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>

#include <QOpenGLWidget>
#include <QtTest>
#include <algorithm>
#include <cmath>

namespace {
using enc::qt::MapView;
const QSize smallView(320, 240), largeView(640, 432);
constexpr int featureId = 29;
enum class Example { EnclosingWater, CrossingCoast, OutsideWreck, OutsideName };

// 以小窗口为基准放置要素，窗口大小变化时地理坐标保持不动。
enc::GeoPoint position(double x, double y, double ppd)
{
    return {(x - smallView.width() / 2.) / ppd, -(y - smallView.height() / 2.) / ppd};
}

// 在赤道同一海图中构造大于窗口的基础水域和单个可独立移除的目标要素。
enc::DayChart scene(Example example, double ppd, bool visible)
{
    enc::DayChart chart;
    chart.objects.push_back({"DEPARE", "", 1, {}});
    enc::DayFeature water;
    water.objectIndex = 0;
    water.depthMin = 60;
    water.depthMax = 80;
    water.areas.push_back({{{-1, 1}, {1, 1}, {1, -1}, {-1, -1}}, {}});
    chart.features.push_back(water);
    if (example == Example::EnclosingWater && visible) {
        chart.objects.push_back({"DEPARE", "", featureId, {}});
        water.objectIndex = 1;
        water.depthMin = 4;
        water.depthMax = 8;
        water.areas = {{{position(-50, -50, ppd), position(370, -50, ppd),
                         position(370, 290, ppd), position(-50, 290, ppd)}, {}}};
        chart.features.push_back(water);
    } else if (example == Example::CrossingCoast && visible) {
        chart.objects.push_back({"COALNE", "", featureId, {}});
        enc::DayFeature coast;
        coast.object = enc::DayObject::Coastline;
        coast.objectIndex = 1;
        coast.lines.push_back({position(-60, 55.5, ppd), position(380, 130.5, ppd)});
        chart.features.push_back(coast);
    } else if (example == Example::OutsideWreck && visible) {
        chart.objects.push_back({"WRECKS", "", featureId, {}});
        enc::Wreck wreck;
        wreck.objectIndex = 1;
        wreck.position = position(-2, 132, ppd);
        wreck.category = 2;
        wreck.waterLevel = 2;
        chart.wrecks.push_back(wreck);
    } else if (example == Example::OutsideName) {
        // 屏外 50 像素处保留同一浮标；有无名称这两帧的差异只可能来自文字。
        chart.objects.push_back({"BOYLAT", visible ? "Baltimore Eastern Approach Channel" : "",
                                 featureId, {{"CATLAM", "1"}, {"COLOUR", "4"}}});
        if (visible) chart.objects.back().attributes.emplace_back("OBJNAM",chart.objects.back().name);
        chart.navPoints.push_back({position(370, 140, ppd), 1, 0});
    }
    return chart;
}

// 每次重算 Demo 的真实选图掩膜，走与后台已发布帧相同的绘制和点选入口。
QImage render(MapView& map, const enc::qt::ChartQuilt& quilt,
              const std::shared_ptr<enc::qt::DayPortrayal>& chart)
{
    const auto plan = quilt.plan(map.viewport());
    if (plan.visible.size() != 1)
        return {};
    map.setQuiltFrame({{plan.visible.front(), chart}});
    if (map.gpuRenderingEnabled()) {
        auto* canvas = map.findChild<QOpenGLWidget*>("gpuMapCanvas");
        return canvas->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
    }
    return map.grab().toImage().convertToFormat(QImage::Format_RGB32);
}

// 同一后端比较开启与移除目标前后的像素，忽略很淡的抗锯齿覆盖。
bool hasInk(const QImage& image, const QImage& background, QPoint p)
{
    const auto a = image.pixel(p), b = background.pixel(p);
    return std::max({std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)),
                     std::abs(qBlue(a) - qBlue(b))}) > 20;
}
}

// 把独立绘制的大窗口作为期望值；没有实际笔迹、漏绘或额外笔迹均会失败。
class ViewportEdgeTest final : public QObject {
    Q_OBJECT
private slots:
    // 普通回归运行软件绘制；显式硬件验收同时运行 GPU 并要求设备真正就绪。
    void compareWithLargerViewport_data()
    {
        QTest::addColumn<int>("example");
        QTest::addColumn<bool>("gpu");
        const char* names[] = {"enclosing-water", "crossing-coast", "outside-wreck", "outside-name"};
        for (int i = 0; i < 4; ++i) {
            QTest::newRow(names[i]) << i << false;
            if (qEnvironmentVariableIntValue("ENC_REQUIRE_VIEWPORT_GPU"))
                QTest::newRow((QByteArray(names[i]) + "-gpu").constData()) << i << true;
        }
    }

    // 在完整单元内，缩小窗口只裁掉屏外部分，仍可从保留下来的笔迹查到原始记录。
    void compareWithLargerViewport()
    {
        QFETCH(int, example);
        QFETCH(bool, gpu);
        const auto kind = static_cast<Example>(example);
        enc::Cell cell{"EDGE", 12000, 0, {{{{-1, 1}, {1, 1}, {1, -1}, {-1, -1}}, {}}}};
        cell.usage = 5;
        const auto quilt = std::make_shared<enc::qt::ChartQuilt>(enc::Catalog{{cell}});
        MapView map;
        map.resize(largeView);
        map.setQuiltCatalog(quilt);
        map.setView({0, 0}, 12000);
        map.show();
        QVERIFY(QTest::qWaitForWindowExposed(&map));
        if (gpu) {
            map.setGpuRenderingEnabled(true);
            QTRY_VERIFY_WITH_TIMEOUT(map.gpuRenderingEnabled(), 5000);
        }
        const double ppd = map.viewport().pixelsPerDegree;
        const auto original = std::make_shared<enc::qt::DayPortrayal>(scene(kind, ppd, true), 0);
        const auto removed = std::make_shared<enc::qt::DayPortrayal>(scene(kind, ppd, false), 0);
        const auto wideEmpty = render(map, *quilt, removed);
        const auto wide = render(map, *quilt, original);
        map.resize(smallView);
        QCoreApplication::processEvents();
        const auto smallEmpty = render(map, *quilt, removed);
        const auto cropped = render(map, *quilt, original);
        QVERIFY(!wide.isNull() && !cropped.isNull());
        QCOMPARE(wide.size(), wideEmpty.size());
        QCOMPARE(cropped.size(), smallEmpty.size());
        const QPoint offset((wide.width() - cropped.width()) / 2, (wide.height() - cropped.height()) / 2);
        int expected = 0, actual = 0, both = 0;
        QRect inkBounds;
        QPoint hitPixel(-1, -1);
        QVector<int> referenceLine(cropped.width(), -1), actualLine(cropped.width(), -1);
        for (int y = 0; y < cropped.height(); ++y) {
            for (int x = 0; x < cropped.width(); ++x) {
                const QPoint at(x, y);
                const bool referenceInk = hasInk(wide, wideEmpty, at + offset);
                const bool smallInk = hasInk(cropped, smallEmpty, at);
                expected += referenceInk;
                actual += smallInk;
                both += referenceInk && smallInk;
                if (referenceInk)
                    inkBounds |= QRect(at, QSize(1, 1));
                if (kind == Example::CrossingCoast) {
                    if (referenceInk) referenceLine[x] = y;
                    if (smallInk) actualLine[x] = y;
                }
                if (referenceInk && smallInk && x > 0 && y > 0 && hitPixel.x() < 0)
                    hitPixel = at;
            }
        }
        if (kind == Example::EnclosingWater)
            QCOMPARE(expected, cropped.width() * cropped.height());
        if (kind == Example::CrossingCoast) {
            QCOMPARE(inkBounds.left(), 0);
            QCOMPARE(inkBounds.right(), cropped.width() - 1);
            // Qt 栅格器会从设备裁剪后的起点重新量化细斜线；每一列都必须有线且位置误差至多一像素。
            for (int x = 0; x < cropped.width(); ++x) {
                QVERIFY(referenceLine[x] >= 0 && actualLine[x] >= 0);
                QVERIFY(std::abs(referenceLine[x] - actualLine[x]) <= 1);
            }
            QVERIFY(std::abs(actual - expected) <= .02 * expected);
        } else {
            QVERIFY(both >= .98 * expected && both >= .98 * actual);
        }
        QVERIFY2(expected >= 10 && actual >= 10, "Expected visible strokes from this object");
        qInfo() << "edge reference/actual/intersection pixels" << expected << actual << both;
        QVERIFY(hitPixel.x() >= 0);
        const qreal ratio = cropped.width() / qreal(smallView.width());
        const auto hits = map.featuresAt((QPointF(hitPixel) + QPointF(.5, .5)) / ratio);
        QVERIFY(std::any_of(hits.cbegin(), hits.cend(), [](const auto& hit) {
            return hit.cellId == "EDGE" && hit.feature.recordId == featureId;
        }));
    }
};

QTEST_MAIN(ViewportEdgeTest)
#include "viewport_edge_test.moc"
