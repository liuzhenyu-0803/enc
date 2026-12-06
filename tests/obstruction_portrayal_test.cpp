// 检验真实四条记录以外的安全设置、水域组合、质量和屏边裁剪分支。
#include "../sdk/qt/day_portrayal.h"
#include <QImage>
#include <QPainter>
#include <QtTest>

using namespace enc;
using namespace enc::qt;

// 构造控制变量，检查每种几何的直接查找、危险提升及分支顺序。
class ObstructionPortrayalTest final : public QObject {
    Q_OBJECT
private slots:
    // 直接查找优先于危险判定，保持原来的点符号优先级和空白背景。
    void specialLookup()
    {
        Obstruction obstruction;
        obstruction.category = 10;
        obstruction.geometry = HazardGeometry::Area;
        obstruction.waters.push_back({"DEPARE", 1, 10., 20., true});
        auto style = hazardStyle(prepareHazard(obstruction), {10, 10});
        QCOMPARE(style.glyph, HazardGlyph::FLTHAZ02);
        QCOMPARE(style.priority, 4);
        QVERIFY(style.displayBase && !style.fill && !style.ignoreScaleMinimum);
        QCOMPARE(style.boundaryWidth, 1);
        QCOMPARE(style.boundaryColor, ChartColor::CSTLN);
        QCOMPARE(style.boundaryStyle, StrokePattern::Dashes);
        obstruction.geometry = HazardGeometry::Line;
        obstruction.category = 0;
        obstruction.waterLevel = 7;
        style = hazardStyle(prepareHazard(obstruction), {10, 10});
        QCOMPARE(style.glyph, HazardGlyph::None);
        QCOMPARE(style.priority, 4);
        QCOMPARE(style.boundaryColor, ChartColor::CSTLN);
    }

    // 水深区浅限与用户设置均取等号。覆盖海底、临边水域和未测水域分别影响推定值。
    void rockOnDepthBoundary()
    {
        Obstruction rock;
        rock.kind = HazardKind::Rock;
        rock.waterLevel = 3;
        rock.exposition = 1;
        rock.waters = {{"DEPARE", 11, 4., 10., true}, {"DEPARE", 12, 10., 20., false}};
        auto rules = prepareHazard(rock);
        QCOMPARE(rules.dangerDepth, 4.);
        auto style = hazardStyle(rules, {10, 10});
        QCOMPARE(style.glyph, HazardGlyph::ISODGR01);
        QVERIFY(style.ignoreScaleMinimum && !style.showDepth);
        style = hazardStyle(rules, {11, 10});
        QCOMPARE(style.glyph, HazardGlyph::UWTROC03);
        QVERIFY(!style.ignoreScaleMinimum && !style.showDepth);
        rock.waters.push_back({"UNSARE", 13, {}, {}, true});
        QCOMPARE(prepareHazard(rock).dangerDepth, 0.01);
        rock.waterLevel = 2;
        style = hazardStyle(prepareHazard(rock), {10, 10});
        QCOMPARE(style.glyph, HazardGlyph::UWTROC04);
        QCOMPARE(style.priority, 8);
        QVERIFY(!style.ignoreScaleMinimum && !style.showDepth);
    }

    // 已知深度先与安全水深比较，出水点和潮间带使用各自的图形和水深标注。
    void tidalPoints()
    {
        Obstruction obstruction;
        obstruction.waterLevel = 1;
        obstruction.depth = 10;
        auto style = hazardStyle(prepareHazard(obstruction), {15, 10});
        QCOMPARE(style.glyph, HazardGlyph::OBSTRN11);
        QVERIFY(!style.showDepth);
        style = hazardStyle(prepareHazard(obstruction), {15, 9});
        QCOMPARE(style.glyph, HazardGlyph::DANGER02);
        QVERIFY(style.showDepth);
        obstruction.waterLevel = 4;
        style = hazardStyle(prepareHazard(obstruction), {15, 10});
        QCOMPARE(style.glyph, HazardGlyph::DANGER03);
        QVERIFY(style.showDepth);
        obstruction.kind = HazardKind::Rock;
        style = hazardStyle(prepareHazard(obstruction), {15, 10});
        QCOMPARE(style.glyph, HazardGlyph::UWTROC04);
        QVERIFY(!style.showDepth);
    }

    // 线的定位质量由每条边处理；普通浅水边、深水边和危险面图案彼此独立。
    void lineAndAreaWater()
    {
        Obstruction obstruction;
        obstruction.geometry = HazardGeometry::Line;
        obstruction.positionQuality = 4;
        obstruction.depth = 11;
        auto style = hazardStyle(prepareHazard(obstruction), {10, 10});
        QCOMPARE(style.boundaryStyle, StrokePattern::Dashes);
        QCOMPARE(style.boundaryColor, ChartColor::CHBLK);
        QVERIFY(!style.lowAccuracy && style.showDepth);
        obstruction.geometry = HazardGeometry::Area;
        style = hazardStyle(prepareHazard(obstruction), {10, 10});
        QCOMPARE(style.boundaryColor, ChartColor::CHGRD);
        QVERIFY(style.lowAccuracy && !style.fill);
        obstruction.waters.push_back({"DRGARE", 17, 11., 20., true});
        style = hazardStyle(prepareHazard(obstruction), {11, 10});
        QCOMPARE(style.glyph, HazardGlyph::ISODGR01);
        QCOMPARE(style.boundaryStyle, StrokePattern::Dots);
        QVERIFY(style.fill == ChartColor::DEPVS && style.foulPattern && !style.showDepth);
    }

    // 同一个出水方块的优先级随安全等深线在 8 与 4 之间切换，合成岸线的优先级为 7。
    void priorityOverCoast()
    {
        DayChart chart;
        chart.objects = {{"OBSTRN", "", 89, {}}, {"COALNE", "", 1, {}}};
        Obstruction dry;
        dry.objectIndex = 0;
        dry.position = {.5, -.505};
        dry.depth = 10;
        dry.waterLevel = 1;
        dry.waters = {{"DEPARE", 111, 10., 30., true}};
        chart.obstructions.push_back(dry);
        DayFeature coast;
        coast.objectIndex = 1;
        coast.object = DayObject::Coastline;
        coast.lines = {{{0., -.505}, {1., -.505}}};
        chart.features.push_back(coast);
        const DayPortrayal portrayal(chart, 0);
        const QRectF viewport(0, 0, 1, 1);
        const auto camera = QTransform::fromScale(100., 100.);
        QPainterPath mask;
        mask.addRect(viewport);
        for (const double contour : {10., 15.}) {
            const DepthDisplaySettings settings{contour, 10.};
            const auto hits = portrayal.hitTest({50., 50.5}, camera, mask, viewport, settings, 0, 96);
            QCOMPARE(hits.size(), std::size_t(2));
            const bool raised = contour == 10.;
            QCOMPARE(hits[0].feature.recordId, raised ? 89 : 1);
            QCOMPARE(hits[1].feature.recordId, raised ? 1 : 89);

            QImage image(100, 100, QImage::Format_ARGB32_Premultiplied);
            image.setDotsPerMeterX(qRound(96. / 0.0254));
            image.setDotsPerMeterY(qRound(96. / 0.0254));
            QPainter painter(&image);
            painter.setWorldTransform(camera);
            QCOMPARE(portrayal.paint(painter, mask, viewport, settings), std::size_t(2));
            painter.end();
            QCOMPARE(image.pixelColor(50, 50), chartColor(ColorScheme::Day, raised ? ChartColor::LANDA : ChartColor::CSTLN));
        }
    }

    // 两种洋红符号用实际笔迹区分，浮障上半的交叉与下半的波峰之间留有空白。
    void floatingAndIsolatedInk()
    {
        const auto& floating = hazardSymbol(HazardGlyph::FLTHAZ02);
        const auto& isolated = hazardSymbol(HazardGlyph::ISODGR01);
        QCOMPARE(floating.parts.size(), std::size_t(1));
        QCOMPARE(isolated.parts.size(), std::size_t(1));
        const double mm = 96. / 25.4;
        const QPointF upperCross(0., -1.05 * mm), gap(1.6 * mm, .15 * mm);
        QVERIFY(floating.parts[0].shape.contains(upperCross));
        QVERIFY(!floating.parts[0].shape.contains(gap));
        QVERIFY(isolated.parts[0].shape.contains(gap));
    }

    // 纯水平或垂直的浮障线仅一端伸入视口，线中标位位于屏外。
    void crossingLine()
    {
        DayChart chart;
        chart.objects.push_back({"OBSTRN", "", 96, {}});
        Obstruction line;
        line.waterLevel = 7;
        line.geometry = HazardGeometry::Line;
        line.objectIndex = 0;
        line.position = {5, -.5};
        line.edges.push_back({{{0., -.5}, {10., -.5}}, 0});
        chart.obstructions.push_back(line);
        line.position = {.5, -5};
        line.edges = {{{{.5, 0.}, {.5, -10.}}, 0}};
        chart.obstructions.push_back(line);
        const DayPortrayal portrayal(chart, 0);
        const QRectF viewport(0., 0., 1., 1.);
        QPainterPath mask;
        mask.addRect(viewport);
        const auto camera = QTransform::fromScale(100., 100.);
        for (const QPointF screen : {QPointF(5, 50), QPointF(50, 5)}) {
            const auto hits = portrayal.hitTest(screen, camera, mask, viewport, {}, 0, 96);
            QCOMPARE(hits.size(), std::size_t(1));
            QCOMPARE(hits.front().feature.recordId, 96);
        }
        QVERIFY(portrayal.hitTest({22, 22}, camera, mask, viewport, {}, 0, 96).empty());
    }
};

QTEST_APPLESS_MAIN(ObstructionPortrayalTest)
#include "obstruction_portrayal_test.moc"
