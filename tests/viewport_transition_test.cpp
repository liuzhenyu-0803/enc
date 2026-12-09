// 对比当前相机首帧与后台随后发布的详图，验证新入屏的水域、覆盖孔和相邻图幅。
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>
#include "../sdk/qt/day_portrayal.h"
#include <QOpenGLWidget>
#include <QtTest>

namespace {
using namespace enc;
using namespace enc::qt;

// 测试几何以视口宽高为单位构造，适配不同 DPI 的桌面和无窗口 CI。
enc::Polygon box(double x1,double y1,double x2,double y2)
{
    return {{{x1,y1},{x2,y1},{x2,y2},{x1,y2},{x1,y1}},{}};
}

// 两幅不同深度的水域使错误归属在图上和点选结果中都可观察。
std::shared_ptr<const DayPortrayal> water(const enc::Polygon& area,int id,double depth,Ring line = {})
{
    DayChart chart;
    chart.objects.push_back({"DEPARE","",id,{}});
    DayFeature feature;
    feature.objectIndex = 0;
    feature.areas.push_back(area);
    feature.depthMin = depth;
    feature.depthMax = depth+1;
    chart.features.push_back(feature);
    if (!line.empty()) {
        chart.objects.push_back({"COALNE","",14,{}});
        DayFeature shore;
        shore.object = DayObject::Coastline;
        shore.objectIndex = 1;
        shore.lines.push_back(std::move(line));
        chart.features.push_back(std::move(shore));
    }
    return std::make_shared<DayPortrayal>(chart,0);
}

// 与 MapView 相同的经纬度投影，输出逻辑像素供点选和取色。
QPoint pixel(const MapView& map,double x,double y)
{
    const auto vp = map.viewport();
    return {qRound((x-vp.bounds.left())*vp.pixelsPerDegree),
            qRound((-y-vp.bounds.top())*vp.pixelsPerDegree)};
}

// 在实际图面上识别指定的源记录，空白区域不应有候选命中。
int picked(const MapView& map,const QPoint& pos)
{
    const auto hits = map.featuresAt(pos);
    return hits.empty() ? -1 : hits.front().feature.recordId;
}
} // namespace

// 同尺度小步平移可使用已规划的缓冲带，大跳和跨选择阈值不能借用未经归属的海图。
class ViewportTransitionTest final : public QObject {
    Q_OBJECT
private slots:
    // CI 用普通绘制；桌面验收同时核对真实 GPU 帧缓冲中的相同控制点。
    void moveBeforePublication_data()
    {
        QTest::addColumn<bool>("gpu");
        QTest::newRow("raster") << false;
        if (qEnvironmentVariableIntValue("ENC_REQUIRE_VIEWPORT_GPU")) QTest::newRow("gpu") << true;
    }
    void moveBeforePublication()
    {
        QFETCH(bool,gpu);
        MapView map;
        map.resize(800,600);
        map.setView({0,0},12000);
        const auto bounds = map.viewport().bounds;
        const double w = bounds.width(), h = bounds.height();
        const auto area = box(-2*w,-2*h,2*w,2*h);
        const auto hole = box(.53*w,-.25*h,.59*w,-.12*h);
        const auto adjacent = box(.52*w,.12*h,.8*w,.25*h);
        Catalog catalog;
        Cell port, neighbor, coast;
        port.id="PORT"; port.usage=5; port.scale=12000; port.coverage={area}; port.exclusions={hole};
        neighbor.id="BERTH"; neighbor.usage=6; neighbor.scale=12000; neighbor.coverage={adjacent};
        coast.id="COAST"; coast.usage=3; coast.scale=180000; coast.coverage={area}; coast.exclusions={hole};
        catalog.cells = {port,neighbor,coast};
        auto quilt = std::make_shared<ChartQuilt>(catalog);
        map.setQuiltCatalog(quilt);
        map.setView({0,0},12000);
        map.show();
        QOpenGLWidget* canvas = nullptr;
        if (gpu) {
            map.setGpuRenderingEnabled(true);
            QTRY_VERIFY_WITH_TIMEOUT(map.gpuRenderingEnabled(),5000);
            canvas = map.findChild<QOpenGLWidget*>("gpuMapCanvas");
            QVERIFY(canvas && canvas->isValid());
        }
        const auto capture = [&] { return canvas ? canvas->grabFramebuffer() : map.grab().toImage(); };
        const std::vector<std::shared_ptr<const DayPortrayal>> charts{
            water(area,11,2,{{.53*w,.30*h},{.59*w,.30*h}}),water(adjacent,12,30),water(area,13,30)};
        const auto publish = [&] {
            auto plan = quilt->plan(map.viewport());
            std::vector<QuiltLayer> layers;
            // 与 readViewportCharts 相同，缓冲区内只有外缘笔迹能进入视口的邻图才随帧发布。
            for (const auto& patch : plan.visible) {
                const auto& chart = charts.at(patch.index);
                if (!patch.mask.isEmpty() || chart->hasBoundaryMarks())
                    layers.push_back({patch,chart});
            }
            map.setQuiltFrame(std::move(layers));
        };
        publish();
        QCOMPARE(map.frameSafetyContours().size(),size_t(1));
        QVERIFY(!quilt->plan(map.viewport()).visible.front().mask.contains(QPointF(.56*w,0)));
        map.setView({.10*w,0},12000);
        const auto wet = pixel(map,.56*w,0), gap = pixel(map,.56*w,-.18*h);
        const auto berth = pixel(map,.56*w,.18*h);
        const auto shore = pixel(map,.56*w,.30*h);
        const auto before = capture();
        const int beforeWet = picked(map,wet);
        const int beforeShore = picked(map,shore);
        QCOMPARE(picked(map,gap),-1);
        QCOMPARE(picked(map,berth),-1); // 尚未发布的新图幅不由周围旧港图代填。
        publish();
        const auto after = capture();
        QCOMPARE(picked(map,wet),11);
        QCOMPARE(picked(map,gap),-1);
        QCOMPARE(picked(map,berth),12);
        QCOMPARE(beforeWet,11);
        QCOMPARE(beforeShore,14);
        QCOMPARE(picked(map,shore),14);
        const QPoint sample = (wet * before.devicePixelRatio());
        QCOMPARE(before.pixelColor(sample),after.pixelColor(sample));
        // 固定版 GL 颜色经着色器量化后，每个水色通道比日间栅格调色板低一级。
        QCOMPARE(before.pixelColor(sample),gpu ? QColor("#97c4f1") : QColor("#98c5f2"));
        const QRect linePixels((shore-QPoint(4,3))*before.devicePixelRatio(),QSize(9,7)*before.devicePixelRatio());
        QCOMPARE(before.copy(linePixels),after.copy(linePixels));
        bool ink = false;
        for (int y=linePixels.top(); y<=linePixels.bottom(); ++y)
            ink |= before.pixelColor(linePixels.center().x(),y) != before.pixelColor(sample);
        QVERIFY(ink);

        map.setView({.45*w,0},12000);
        const auto beyond = pixel(map,.85*w,0);
        QCOMPARE(picked(map,beyond),-1); // 已超过上次规划的 1/8 缓冲距离。
        publish();
        QCOMPARE(picked(map,beyond),11);
        map.setView({.45*w,0},90000);
        const auto center = pixel(map,.45*w,0);
        QCOMPARE(picked(map,center),-1); // 港口已切换到沿岸编图等级，等待新帧。
        publish();
        QCOMPARE(picked(map,center),13);
    }
};

QTEST_MAIN(ViewportTransitionTest)
#include "viewport_transition_test.moc"
