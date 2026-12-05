// 用可辨认的两种日间面色核对跨比例尺、真实覆盖孔洞和日期线的拼图归属。
#include <enc/day_chart.h>
#include <enc/qt/chart_quilt.h>
#include <enc/qt/map_view.h>
#include "../sdk/qt/day_portrayal.h"

#include <QtTest>
#include <QWheelEvent>
#include <cmath>

using namespace enc;
using namespace enc::qt;

namespace {

// 西经大于东经时表示短距离跨越日期线。
Polygon rectangle(double west, double east, double south, double north)
{
    return {{{west,south}, {east,south}, {east,north}, {west,north}, {west,south}}, {}};
}

// 构造一个包含编图比例尺、航海用途和单个有效覆盖面的单元。
Cell cell(const char* id, int scale, int usage, const Polygon& area)
{
    Cell cell;
    cell.id = id;
    cell.scale = scale;
    cell.usage = usage;
    cell.coverage.push_back(area);
    return cell;
}

// 同一点按规则必须最多只属于一张海图，-2 表示发生重复分配。
int owner(const QuiltPlan& plan, QPointF point)
{
    int hit = -1;
    for (const auto& patch : plan.visible) {
        if (patch.mask.contains(point)) {
            if (hit != -1)
                return -2;
            hit = patch.index;
        }
    }
    return hit;
}

// 为实际 Qt 视口创建日间水深图层，颜色由 SDK 的正规着色函数决定。
std::shared_ptr<const DayPortrayal> water(const Polygon& area, double depth, double longitude)
{
    DayFeature feature;
    feature.areas.push_back(area);
    feature.depthMin = depth;
    feature.depthMax = depth + 1;
    DayChart chart;
    chart.features.push_back(std::move(feature));
    return std::make_shared<const DayPortrayal>(chart, longitude);
}

} // namespace

// 验证后台选图结果及这些区域在正式地图控件中的像素和点选。
class ChartQuiltTest : public QObject {
    Q_OBJECT

private slots:
    // 海岸图、港图和相邻港图依次接管。孔洞、错误图幅和细图独占区均有明确归属。
    void purposeScaleAndNoData()
    {
        Catalog catalog;
        catalog.cells.push_back(cell("COAST", 160000, 3, rectangle(-2, 1.5, -2, 2)));
        auto harbor = cell("PORT-W", 12000, 5, rectangle(-1, 0.5, -1, 1));
        harbor.exclusions.push_back(rectangle(-0.5, -0.2, 0.1, 0.4));
        harbor.coverage.front().holes.push_back(rectangle(0.1, 0.3, -0.4, -0.1).outer);
        catalog.cells.push_back(harbor);
        catalog.cells.push_back(cell("PORT-E", 12000, 5, rectangle(0.5, 2, -1, 1)));
        // 同区另一用途的编图比例尺更大；港区在满足港图比例尺时以港图为先。
        catalog.cells.push_back(cell("APPROACH", 10000, 4, harbor.coverage.front()));
        const ChartQuilt quilt(catalog);
        const QuiltViewport broad{QRectF(-2,-2,4,4), 160000, 160};
        const auto coast = quilt.plan(broad);
        QCOMPARE(owner(coast, {0,0}), 0);
        QCOMPARE(owner(coast, {1.7,0}), 2);
        QuiltViewport detail = broad;
        detail.scale = 12000;
        const auto port = quilt.plan(detail);
        QCOMPARE(owner(port, {0,0}), 1);
        QCOMPARE(owner(port, {-0.35,-0.25}), 3);
        QCOMPARE(owner(port, {0.2,0.2}), 0);
        QCOMPARE(owner(port, {0.49,0}), 1);
        QCOMPARE(owner(port, {0.51,0}), 2);
        const auto fallback = quilt.plan(detail, {1,3});
        QCOMPARE(owner(fallback, {0,0}), 0);
        QCOMPARE(owner(fallback, {1,0}), 2);
    }

    // 同尺度同用途的优先级由稳定标识决定。可见图与缓冲区预读不重合，极小港图排除。
    void prefetchAndTies()
    {
        Catalog catalog;
        catalog.cells.push_back(cell("B", 10000, 5, rectangle(0, 1, 0, 1)));
        catalog.cells.push_back(cell("A", 10000, 5, rectangle(0, 1, 0, 1)));
        catalog.cells.push_back(cell("NEXT", 10000, 5, rectangle(1.01, 1.5, 0, 1)));
        catalog.cells.push_back(cell("FAR", 10000, 5, rectangle(2, 2.5, 0, 1)));
        const ChartQuilt quilt(catalog);
        const auto plan = quilt.plan({QRectF(0,-1,1,1), 10000, 600});
        QCOMPARE(plan.visible.size(), std::size_t{1});
        QCOMPARE(owner(plan, {0.7,-0.4}), 1);
        QCOMPARE(plan.prefetch.size(), std::size_t{1});
        QCOMPARE(plan.prefetch.front(), 2);
        const auto world = quilt.plan({QRectF(-180,-90,360,180), 100000000, 2});
        QVERIFY(world.visible.empty());
        QVERIFY(world.prefetch.empty());
    }

    // 同一覆盖在连续经度和经度减 360 度的视口中必须分配给相同单元。
    void antimeridianCopies()
    {
        Catalog catalog;
        catalog.cells.push_back(cell("COAST", 180000, 3, rectangle(174,-174,-4,4)));
        auto harbor = cell("PORT", 20000, 5, rectangle(178,-178,-1,1));
        harbor.exclusions.push_back(rectangle(179.5,-179.5,-0.5,0.5));
        catalog.cells.push_back(harbor);
        const ChartQuilt quilt(catalog);
        for (double offset : {0., -360.}) {
            const auto plan = quilt.plan({QRectF(176+offset,-2,8,4), 20000, 100});
            QCOMPARE(owner(plan, {179+offset,0}), 1);
            QCOMPARE(owner(plan, {181+offset,0}), 1);
            QCOMPARE(owner(plan, {180+offset,0}), 0);
            QCOMPARE(owner(plan, {183+offset,0}), 0);
        }
    }

    // 正式地图控件的水色和点选都必须使用分配掩膜；缩放、清空目录不会留下旧图。
    void renderedQuilt()
    {
        Catalog catalog;
        const auto coverage = rectangle(-0.015,0.015,-0.01,0.01);
        catalog.cells.push_back(cell("COAST", 160000, 3, coverage));
        auto port = cell("PORT", 12000, 5, coverage);
        port.exclusions.push_back(rectangle(-0.004,0.004,-0.003,0.003));
        catalog.cells.push_back(port);
        auto quilt = std::make_shared<ChartQuilt>(catalog);
        MapView view;
        view.resize(800,600);
        view.show();
        QSignalSpy changed(&view, &MapView::viewportChanged);
        view.setQuiltCatalog(quilt);
        QApplication::processEvents();
        QVERIFY(changed.count() > 0);
        const auto at = [&](double x, double y) {
            const auto vp = view.viewport();
            const double worldX = x + 360 * std::round((vp.bounds.center().x() - x) / 360);
            return QPoint(qRound((worldX-vp.bounds.left())*vp.pixelsPerDegree),
                          qRound((y-vp.bounds.top())*vp.pixelsPerDegree));
        };
        const auto plan = quilt->plan(view.viewport());
        QCOMPARE(plan.visible.size(), std::size_t{2});
        std::vector<QuiltLayer> layers;
        for (const auto& patch : plan.visible) {
            layers.push_back({patch, water(coverage, patch.index == 1 ? 2 : 30,
                                           quilt->referenceLongitude(patch.index))});
        }
        view.setQuiltFrame(std::move(layers));
        const QImage image = view.grab().toImage();
        const auto pixel = [&](QPoint p) { return image.pixelColor(p * image.devicePixelRatio()); };
        QCOMPARE(pixel(at(0,0)), QColor("#d4eaee"));
        QCOMPARE(pixel(at(0.01,0)), QColor("#98c5f2"));
        QSignalSpy picked(&view, &MapView::cellPicked);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, at(0,0));
        QCOMPARE(picked.last().first().toInt(), 0);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, at(0.01,0));
        QCOMPARE(picked.last().first().toInt(), 1);
        const QPointF pos(400,300);
        QWheelEvent wheel(pos, view.mapToGlobal(pos.toPoint()), {}, QPoint(0,120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        const int before = changed.count();
        QApplication::sendEvent(&view, &wheel);
        QVERIFY(changed.count() > before);
        view.setCatalog(nullptr);
        QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, at(0,0));
        QCOMPARE(picked.last().first().toInt(), -1);
    }
};

QTEST_MAIN(ChartQuiltTest)
#include "chart_quilt_test.moc"
