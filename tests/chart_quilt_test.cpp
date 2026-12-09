// 用可辨认的两种日间面色核对跨比例尺、真实覆盖孔洞和日期线的拼图归属。
#include <enc/day_chart.h>
#include <enc/chart_scale.h>
#include <enc/qt/chart_quilt.h>
#include <enc/qt/map_view.h>
#include "../sdk/qt/day_portrayal.h"
#include "../sdk/qt/coverage_portrayal.h"

#include <QtTest>
#include <QPainter>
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
    // 固定版使用严格大于 3.9 的宿主提示；数据质量与元对象开关分开判定。
    void opencpnScaleAndMetadata()
    {
        QVERIFY(!isChartOverzoom(39000,10001));
        QVERIFY(!isChartOverzoom(39000,10000));
        QVERIFY(isChartOverzoom(39000,9999));
        QVERIFY(!isChartOverzoom(39000,0));
        QVERIFY(!isChartOverzoom(0,10000));
        DepthDisplaySettings settings;
        QVERIFY(settings.showsMetadata("M_NSYS",1));
        QVERIFY(!settings.showsMetadata("M_COVR",2));
        settings.showMeta = true;
        QVERIFY(settings.showsMetadata("M_CSCL",2));
        QVERIFY(!settings.showsMetadata("M_QUAL",2));
        settings.showQuality = true;
        QVERIFY(settings.showsMetadata("M_QUAL",2));
        settings.displayCategory = 1;
        settings.showMeta = false;
        QVERIFY(!settings.showsMetadata("M_NSYS",1));
    }

    // 同用途接边、点接触和相机裁切边没有用途分界；粗图在两倍阈值起单侧绘图案。
    void scaleBoundariesAndOverscale()
    {
        const DayPortrayal chart(DayChart{},0);
        const auto mask = [](QRectF box) { QPainterPath path; path.addRect(box); return path; };
        const auto a = mask({0,0,100,100}), b = mask({100,0,100,100});
        auto sources = std::vector<CoverageSource>{{0,24000,5,a,&chart},{1,12000,5,b,&chart}};
        QVERIFY(CoveragePortrayal(sources).boundary(0).isEmpty());
        sources[0].usage = 3;
        const CoveragePortrayal coverage(sources);
        QCOMPARE(coverage.boundary(0).length(),100.);
        QCOMPARE(coverage.boundary(1).length(),100.);
        QCOMPARE(coverage.boundary(0).boundingRect(),QRectF(100,0,0,100));
        QCOMPARE(coverage.finestScale(QRectF(0,0,200,100)),12000);
        QCOMPARE(coverage.finestScale(QRectF(5,5,40,40)),24000);
        const auto frame = [&](double scale, int finest, int cell) {
            QImage image(200,100,QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            coverage.draw(painter,cell,QTransform{},image.rect(),scale,finest,96,ColorScheme::Day);
            return image;
        };
        QImage white(80,80,QImage::Format_RGB32);
        white.fill(Qt::white);
        const QRect coarse(10,10,80,80), fine(110,10,80,80);
        const auto threshold = frame(12000,12000,0);
        QVERIFY(threshold.copy(coarse) != white);
        // 固定版 OVERSC01 源框纳入 pivot 后宽 8 mm，在 96 DPI 上为 30.24 逻辑像素。
        std::vector<int> stripes;
        bool previous = false;
        for (int x=1;x<98;++x) {
            bool painted = false;
            for (int y=10;y<90 && !painted;++y) painted = threshold.pixel(x,y) != qRgb(255,255,255);
            if (painted && !previous) stripes.push_back(x);
            previous = painted;
        }
        QVERIFY(stripes.size() >= 2);
        QVERIFY(std::abs(stripes.back() - stripes[stripes.size()-2] - 30) <= 1);
        QCOMPARE(frame(12001,12000,0).copy(coarse),white);
        QCOMPARE(frame(3000,24000,0).copy(coarse),white);
        QCOMPARE(frame(3000,12000,1).copy(fine),white);
        sources[1].mask = mask({100,100,100,100});
        QVERIFY(CoveragePortrayal(sources).boundary(0).isEmpty());

        // 仅在粗图附近移动相机时，缓存中的真实边不能在屏幕边缘重新生成。
        QImage image(70,80,QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        coverage.draw(painter,0,QTransform::fromTranslate(-10,-10),image.rect(),12000,24000,96,ColorScheme::Day);
        painter.end();
        QCOMPARE(image.pixelColor(0,0),QColor(Qt::white));
        QCOMPARE(image.pixelColor(69,40),QColor(Qt::white));
    }

    // 基本显示中的无覆盖底色与纹理，以及主动放大时独立的倍率注记。
    void noDataAndScaleIndication()
    {
        QImage image(200,120,QImage::Format_RGB32);
        QPainter painter(&image);
        CoveragePortrayal::noData(painter,image.rect(),96,ColorScheme::Day);
        painter.end();
        int fill = 0;
        for (int y=0;y<image.height();++y)
            for (int x=0;x<image.width();++x) fill += image.pixel(x,y) == qRgb(163,180,183);
        QVERIFY(fill > 1000 && fill < image.width()*image.height());
        const auto original = image.copy();
        painter.begin(&image);
        CoveragePortrayal::indication(painter,image.rect(),12000,12000,ColorScheme::Day);
        painter.end();
        QCOMPARE(original,image);
        painter.begin(&image);
        CoveragePortrayal::indication(painter,image.rect(),9000,12000,ColorScheme::Day);
        painter.end();
        QVERIFY(original != image);
    }

    // M_CSCL 使用独立 CSCALE 参与局部倍率，跨日期线也应找到与之对齐的源覆盖。
    void localCompilationScale()
    {
        DayChart data;
        data.objects.push_back({"M_CSCL","",5,{{"CSCALE","3000"}}});
        ChartGeometry inset;
        inset.objectIndex = 0;
        inset.primitive = 3;
        inset.areas.push_back(rectangle(179.5,-179.5,-.5,.5));
        data.lookupFeatures.push_back(inset);
        const DayPortrayal layer(data,180);
        QCOMPARE(layer.scaleOverrides().size(),size_t(1));
        for (double x : {180.,-180.}) {
            QPainterPath mask;
            mask.addRect(x-2,-2,4,4);
            const CoveragePortrayal coverage({{0,24000,5,mask,&layer}});
            QCOMPARE(coverage.finestScale(QRectF(x-.1,-.1,.2,.2)),3000);
            QCOMPARE(coverage.finestScale(QRectF(x+1,1,.2,.2)),24000);
            QVERIFY(coverage.boundary(0).isEmpty()); // 用途仍相同。
        }
    }

    // 巴尔的摩两张 1:12000 港图在同用途共边不画线，北侧转入 1:180000 沿岸图才画。
    void baltimoreScaleBoundary()
    {
        const auto catalog = readCatalog(std::filesystem::u8path(ENC_QUILT_FIXTURE_DIR));
        QCOMPARE(catalog.cells.size(),size_t(3));
        ChartQuilt quilt(catalog);
        const auto plan = quilt.plan({QRectF(-76.581,-39.230,.012,.014),12000,24000});
        QCOMPARE(plan.visible.size(),size_t(3));
        std::vector<std::shared_ptr<const DayPortrayal>> charts;
        std::vector<CoverageSource> sources;
        for (const auto& patch : plan.visible) {
            const auto& cell = catalog.cells.at(patch.index);
            const auto data = readDayChart(cell);
            QVERIFY2(data.error.empty(),data.error.c_str());
            charts.emplace_back(std::make_shared<DayPortrayal>(data,quilt.referenceLongitude(patch.index)));
            sources.push_back({patch.index,cell.scale,cell.usage,patch.mask,charts.back().get()});
        }
        const CoveragePortrayal coverage(sources);
        for (const auto& source : sources) {
            const auto& border = coverage.boundary(source.index);
            QVERIFY(!border.isEmpty());
            QVERIFY(std::abs(border.boundingRect().top()+39.225) < .000001);
            QVERIFY(std::abs(border.boundingRect().bottom()+39.225) < .000001);
        }
        QCOMPARE(coverage.finestScale(QRectF(-76.576,-39.223,.001,.001)),12000);
        QCOMPARE(coverage.finestScale(QRectF(-76.576,-39.228,.001,.001)),180000);
    }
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
        // 同区另一用途的编图比例尺更大，OpenCPN 先选原生分母更小的候选。
        catalog.cells.push_back(cell("APPROACH", 10000, 4, harbor.coverage.front()));
        const ChartQuilt quilt(catalog);
        const QuiltViewport broad{QRectF(-2,-2,4,4), 160000, 160};
        const auto coast = quilt.plan(broad);
        QCOMPARE(owner(coast, {0,0}), 0);
        QCOMPARE(owner(coast, {1.7,0}), -1); // 沿岸参考图不会由更精细的港图补空。
        QuiltViewport detail = broad;
        detail.scale = 12000;
        const auto port = quilt.plan(detail);
        QCOMPARE(owner(port, {0,0}), 3);
        QCOMPARE(owner(port, {-0.35,-0.25}), 3);
        QCOMPARE(owner(port, {0.2,0.2}), 0);
        QCOMPARE(owner(port, {0.49,0}), 3);
        QCOMPARE(owner(port, {0.51,0}), 2);
        const auto fallback = quilt.plan(detail, {1,3});
        QCOMPARE(owner(fallback, {0,0}), 0);
        QCOMPARE(owner(fallback, {1,0}), 2);
    }

    // 参考图覆盖整个视口时先于等尺度重叠图。缓冲区预读与可见图独立。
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
        QCOMPARE(owner(plan, {0.7,-0.4}), 0);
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
