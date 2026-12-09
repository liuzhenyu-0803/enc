// 独立核对真实四条记录之外的沉船分支，区分源水深、推定深度和直接查找规则。
#include <enc/hazard_portrayal.h>
#include "../sdk/qt/depth_symbols.h"
#include "../sdk/qt/hazard_portrayal.h"
#include <QCryptographicHash>
#include <QFile>
#include <QtTest>
#include <limits>

using namespace enc;

// 将与 Qt / 原生 GL 共用的决策按 WRECKS02 指令顺序展开，与独立运行的上游输出比较。
static QStringList wreckCommands(const HazardRules& rules, const HazardStyle& style, double safetyDepth)
{
    QStringList out;
    const bool area = rules.geometry == HazardGeometry::Area;
    const auto symbol = [&](HazardGlyph glyph) {
        if (glyph != HazardGlyph::None) out << QStringLiteral("SY(%1)").arg(hazardSymbolName(glyph));
    };
    if (area) {
        if (style.lowAccuracy && style.useEdgeQuality) out << "LC(LOWACC41)";
        else {
            const auto stroke = style.boundaryStyle == StrokePattern::Solid ? "SOLD" :
                style.boundaryStyle == StrokePattern::Dashes ? "DASH" : "DOTT";
            const auto color = style.boundaryColor == ChartColor::CHBLK ? "CHBLK" : "CSTLN";
            out << QStringLiteral("LS(%1,%2,%3)").arg(stroke).arg(style.boundaryWidth).arg(color);
        }
        if (style.fill) out << (*style.fill == ChartColor::CHBRN ? "AC(CHBRN)" :
                               *style.fill == ChartColor::DEPIT ? "AC(DEPIT)" : "AC(DEPVS)");
    }
    symbol(style.glyph);
    if (style.showWreckLabel) out << "TX('Wk',3,1,2,'15110',2,0,CHBLK,21)";
    if (style.showSafeClearance) symbol(HazardGlyph::WRECKS07);
    if (area && style.lowAccuracy) symbol(style.qualityGlyph);
    if (style.showDepth && rules.depth) {
        for (const auto& digit : soundingSymbolNames(*rules.depth,safetyDepth,rules.swept,rules.unreliable))
            out << QStringLiteral("SY(%1)").arg(QString::fromStdString(digit));
    }
    if (!area && style.lowAccuracy) symbol(style.qualityGlyph);
    return out;
}

// 使用独立输入检查已知值缺失、测量质量、分散残骸以及水深区边界。
class WreckPortrayalTest final : public QObject {
    Q_OBJECT
private slots:
    // QUAPOS 指令在真实日间图集使用各自的图块。缺失的 LOWACC03 走 QUESMRK1 回退。
    void qualityAtlas()
    {
        const std::array<std::pair<int,QRect>,4> samples{{
            {4,{521,415,22,21}}, {5,{553,415,22,21}}, {8,{585,415,26,21}}, {2,{127,239,8,14}}}};
        for (const auto& sample : samples) {
            Wreck wreck;
            wreck.positionQuality = sample.first;
            const auto style = hazardStyle(prepareHazard(wreck),{});
            const auto* symbol = enc::qt::hazardBitmap(style.qualityGlyph,ColorScheme::Day);
            QVERIFY(style.lowAccuracy && symbol);
            QCOMPARE(symbol->atlasRect,sample.second);
        }
    }
    // 对照独立运行的上游 WRECKS02 返回值和日间 PNG，验证两个码位的原始轮廓及定位点。
    void baltimoreSoundingSymbols()
    {
        const auto run = enc::qt::wreckSoundingGlyphs(3.1, 10., false, false, ColorScheme::Day);
        QCOMPARE(run.size(), 2);
        QCOMPARE(run[0]->name, QStringLiteral("SOUNDS13"));
        QCOMPARE(run[1]->name, QStringLiteral("SOUNDS51"));
        QCOMPARE(run[0]->bounds96, QRectF(-5, -4, 6, 10));
        QCOMPARE(run[1]->bounds96, QRectF(2, 0, 4, 10));
        const std::array<QByteArray,2> alphaHashes{
            "34c12a605cb2b41aa9316404506cc99b6b8f558d8b81b344da4188614b8edc74",
            "c9d82230249b60743182cb4d96112a789b31dd43f41c3a330ba2127875fd3f4b"};
        for (int i = 0; i < run.size(); ++i) {
            const QImage& image = run[i]->image;
            QByteArray alpha;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    alpha.append(char(qAlpha(image.pixel(x,y))));
            QCOMPARE(QCryptographicHash::hash(alpha,QCryptographicHash::Sha256).toHex(), alphaHashes[i]);
        }
    }

    // 扫测与质量记号在数字前，负水深标记在数字后；校验大小阈值及非有限输入。
    void soundingPositionsAndQuality()
    {
        const auto names = [](double depth, double safety, bool swept = false, bool unreliable = false) {
            QStringList ids;
            for (const auto* glyph : enc::qt::wreckSoundingGlyphs(depth, safety, swept, unreliable, ColorScheme::Day))
                ids.append(glyph->name);
            return ids;
        };
        QCOMPARE(names(-3.1, 10., true, true),
                 QStringList({"SOUNDSB1","SOUNDSC2","SOUNDS13","SOUNDS51","SOUNDSA1"}));
        QCOMPARE(names(30.5, 10.), QStringList({"SOUNDG23","SOUNDG10","SOUNDG55"}));
        QCOMPARE(names(31.5, 10.), QStringList({"SOUNDG13","SOUNDG01"}));
        QCOMPARE(names(10., 10.), QStringList({"SOUNDG21","SOUNDG10"}));
        QCOMPARE(names(1234., 10.), QStringList({"SOUNDG21","SOUNDG12","SOUNDG03","SOUNDG44"}));
        QVERIFY(names(std::numeric_limits<double>::infinity(), 10.).isEmpty());
        QVERIFY(names(1., std::numeric_limits<double>::quiet_NaN()).isEmpty());
    }

    // 上游 WRECKS02 用安全等深线选圈；等于阈值时选 DANGER52，安全水深只影响数字。
    void knownPointDepth()
    {
        Wreck wreck;
        wreck.depth = 3.1;
        wreck.category = 1;
        wreck.waterLevel = 3;
        wreck.quality = {6};
        wreck.waters = {{"DEPARE", 373, 1.8, 3.6, true}};
        const auto rules = prepareHazard(wreck);
        const auto shallow = hazardStyle(rules, {10, 2, false});
        QCOMPARE(shallow.glyph, HazardGlyph::DANGER51);
        QVERIFY(shallow.showWreckLabel && shallow.showDepth && !shallow.showSafeClearance);
        QCOMPARE(hazardStyle(rules, {3.1, 10, true}).glyph, HazardGlyph::DANGER52);
        QCOMPARE(hazardStyle(rules, {3.0, 10, true}).glyph, HazardGlyph::DANGER52);
    }

    // QUASOU=7 允许在深水区显示净空和深度；普通水深同处则提升为孤立危险。
    void guaranteedClearance()
    {
        Wreck wreck;
        wreck.depth = 3.1;
        wreck.waterLevel = 3;
        wreck.waters = {{"DEPARE", 1, 15., 20., true}};
        const auto isolated = hazardStyle(prepareHazard(wreck), {10, 10, true});
        QCOMPARE(isolated.glyph, HazardGlyph::ISODGR51);
        QVERIFY(isolated.displayBase && !isolated.ignoreScaleMinimum && !isolated.showWreckLabel && !isolated.showSafeClearance);
        QCOMPARE(isolated.priority, 4);
        QVERIFY(!isolated.aboveScaleMinimum(200000,200000));
        QVERIFY(isolated.aboveScaleMinimum(200001,200000));
        QVERIFY(!isolated.aboveScaleMinimum(100000002,0));
        QVERIFY(isolated.aboveScaleMinimum(100000003,0));
        wreck.quality = {6, 7};
        const auto clearance = hazardStyle(prepareHazard(wreck), {10, 10, true});
        QCOMPARE(clearance.glyph, HazardGlyph::DANGER51);
        QVERIFY(!clearance.displayBase && !clearance.ignoreScaleMinimum && clearance.showDepth);
        QVERIFY(clearance.showSafeClearance && clearance.showWreckLabel);
    }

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

    // CATWRK=1 的推定深度固定为 20 米，实际深度缺失时不显示数字。
    void inferredDepthAndUnknownSounding()
    {
        enc::Wreck w;
        w.category = 1;
        w.waterLevel = 3;
        w.exposition = 1;
        w.waters = {{"DRGARE", 7, 12., 25., true}, {"DEPARE", 8, 40., 60., false}};
        const auto rules = prepareHazard(w);
        QVERIFY(!rules.depth && rules.dangerDepth == 20.);
        const auto hazard = hazardStyle(rules, {20, 5, false});
        QCOMPARE(hazard.glyph, HazardGlyph::ISODGR51);
        QVERIFY(hazard.displayBase && !hazard.ignoreScaleMinimum && !hazard.showDepth);
        const auto normal = hazardStyle(rules, {10, 5, false});
        QCOMPARE(normal.glyph, HazardGlyph::WRECKS04);
        QVERIFY(!normal.showDepth);
        w.waters.push_back({"UNSARE", 9, {}, {}, true});
        QCOMPARE(prepareHazard(w).dangerDepth, 20.);
        w.depth = 0;
        w.positionQuality = 4;
        w.technique = {6};
        const auto zero = prepareHazard(w);
        QVERIFY(zero.depth == 0 && zero.dangerDepth == 0 && zero.lowAccuracy && zero.swept && zero.unreliable);
    }

    // 原始表格由固定源码和 wxBase 单独执行生成，同时检查整串指令及 DISPLAYBASE 副作用。
    void upstreamCases()
    {
        QFile file(QFINDTESTDATA("data/portrayal-reference/wrecks02-cases.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        file.readLine();
        int rows = 0;
        while (!file.atEnd()) {
            auto line = file.readLine();
            while (line.endsWith('\n') || line.endsWith('\r')) line.chop(1);
            const auto v = line.split('\t');
            QCOMPARE(v.size(), 12);
            Wreck w;
            w.geometry = v[0] == "area" ? HazardGeometry::Area : HazardGeometry::Point;
            const DepthDisplaySettings settings{v[1].toDouble(),v[2].toDouble()};
            if (v[3] != "none") {
                WreckWater water{"DEPARE",1,{},40.,true};
                if (v[3] != "missing") water.depthMin = v[3].toDouble();
                w.waters.push_back(water);
            }
            w.category = v[4].toInt();
            w.waterLevel = v[5].toInt();
            if (!v[6].isEmpty()) w.depth = v[6].toDouble();
            for (const auto& quality : v[7].split(',')) if (!quality.isEmpty()) w.quality.push_back(quality.toInt());
            w.positionQuality = v[8].toInt();
            w.exposition = v[9].toInt();
            const auto rules = prepareHazard(w);
            const auto style = hazardStyle(rules,settings);
            const auto actual = wreckCommands(rules,style,settings.safetyDepth).join(';').toLatin1();
            QVERIFY2(actual == v[10], (line + " actual: " + actual).constData());
            QVERIFY2(style.displayBase == bool(v[11].toInt()), line.constData());
            QCOMPARE(style.priority,4);
            QVERIFY(!style.ignoreScaleMinimum);
            ++rows;
        }
        QCOMPARE(rows, 174);
    }
};

QTEST_GUILESS_MAIN(WreckPortrayalTest)
#include "wreck_portrayal_test.moc"
