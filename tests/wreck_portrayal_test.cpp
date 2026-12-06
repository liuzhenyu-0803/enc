// 独立核对真实四条记录之外的沉船分支，区分源水深、推定深度和直接查找规则。
#include <enc/hazard_portrayal.h>
#include <QtTest>

using namespace enc;

// 使用独立输入检查已知值缺失、测量质量、分散残骸以及水深区边界。
class WreckPortrayalTest final : public QObject {
    Q_OBJECT
private slots:
    // CATWRK=3 的点和面各有带水深及不带水深的直接查找行。
    void distributedRemains()
    {
        for (const bool area : {false, true}) {
            for (const bool known : {false, true}) {
                enc::Wreck w;
                w.category = 3;
                if (area)
                    w.areas.emplace_back();
                if (known)
                    w.depth = 0;
                w.waterLevel = 3;
                w.waters.push_back({"DEPARE", 2, 10., 30., true});
                const auto style = hazardStyle(prepareHazard(w), {10, 10, true});
                QCOMPARE(style.glyph, area ? HazardGlyph::None : HazardGlyph::FOULGND1);
                QCOMPARE(style.priority, 4);
                QVERIFY(!style.showDepth && !style.fill && !style.ignoreScaleMinimum);
                DepthDisplaySettings symbolized;
                symbolized.symbolizedBoundaries = true;
                QVERIFY(!style.symbolizedBoundary);
                QCOMPARE(hazardStyle(prepareHazard(w), symbolized).symbolizedBoundary, area);
                if (area) {
                    QCOMPARE(style.boundaryColor, ChartColor::CHBLK);
                    QCOMPARE(style.boundaryStyle, StrokePattern::Dashes);
                    QCOMPARE(style.boundaryWidth, 1);
                }
            }
        }
    }

    // 相邻深侧水域参与危险判定；只有实际覆盖沉船的水域才能用来推定海底深度。
    void inferredDepthAndUnknownSounding()
    {
        enc::Wreck w;
        w.category = 1;
        w.waterLevel = 3;
        w.exposition = 1;
        w.waters = {{"DRGARE", 7, 12., 25., true}, {"DEPARE", 8, 40., 60., false}};
        const auto rules = prepareHazard(w);
        QVERIFY(!rules.depth && rules.dangerDepth == 12);
        const auto hazard = hazardStyle(rules, {15, 5, false});
        QCOMPARE(hazard.glyph, HazardGlyph::ISODGR01);
        QVERIFY(hazard.ignoreScaleMinimum && !hazard.showDepth);
        const auto normal = hazardStyle(rules, {10, 5, false});
        QCOMPARE(normal.glyph, HazardGlyph::WRECKS04);
        QVERIFY(!normal.showDepth);
        w.waters.push_back({"UNSARE", 9, {}, {}, true});
        QCOMPARE(prepareHazard(w).dangerDepth, 20.1);
        w.depth = 0;
        w.positionQuality = 4;
        w.technique = {6};
        const auto zero = prepareHazard(w);
        QVERIFY(zero.depth == 0 && zero.dangerDepth == 0 && zero.lowAccuracy && zero.swept && zero.unreliable);
    }
};

QTEST_APPLESS_MAIN(WreckPortrayalTest)
#include "wreck_portrayal_test.moc"
