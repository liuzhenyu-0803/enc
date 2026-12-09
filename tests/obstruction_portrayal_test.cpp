// 检验真实四条记录以外的安全设置、水域组合、质量和屏边裁剪分支。
#include "../sdk/qt/day_portrayal.h"
#include "../sdk/qt/lookup_engine.h"
#include <QImage>
#include <QFile>
#include <QPainter>
#include <QtTest>
#include <cmath>

using namespace enc;
using namespace enc::qt;

// 按显示器实际消费的字段恢复 OBSTRN04 或直接表行的图形指令，核对笔型、符号和测深次序。
static QByteArray obstructionCommands(const HazardRules& rules,const HazardStyle& style,double safetyDepth,bool direct)
{
    QList<QByteArray> out;
    const auto symbol = [&](HazardGlyph glyph) {
        if (glyph != HazardGlyph::None) out << QByteArray("SY(") + hazardSymbolName(glyph) + ')';
    };
    if (direct) symbol(style.glyph);
    if (style.fill) {
        const auto color = *style.fill == ChartColor::CHBRN ? "CHBRN" : *style.fill == ChartColor::DEPIT ? "DEPIT" : "DEPVS";
        out << QByteArray("AC(") + color + ')';
    }
    if (style.foulPattern) out << "AP(FOULAR01)";
    if (rules.geometry != HazardGeometry::Point && style.showBoundary) {
        if (style.symbolizedBoundary) out << "LC(NAVARE51)";
        else {
            const auto color = style.boundaryColor == ChartColor::CHBLK ? "CHBLK" :
                style.boundaryColor == ChartColor::CHGRD ? "CHGRD" : style.boundaryColor == ChartColor::CHMGD ? "CHMGD" : "CSTLN";
            const auto stroke = style.boundaryStyle == StrokePattern::Solid ? "SOLD" :
                style.boundaryStyle == StrokePattern::Dashes ? "DASH" : "DOTT";
            out << QByteArray("LS(") + stroke + ',' + QByteArray::number(style.boundaryWidth) + ',' + color + ')';
        }
    }
    if (!direct) symbol(style.glyph);
    if (style.showDepth && rules.depth) {
        for (const auto& digit : soundingSymbolNames(*rules.depth,safetyDepth,rules.swept,rules.unreliable))
            out << QByteArray("SY(") + QByteArray::fromStdString(digit) + ')';
    }
    if (style.lowAccuracy) symbol(style.qualityGlyph);
    return out.join(';');
}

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
        QVERIFY(style.displayBase && !style.fill && style.ignoreScaleMinimum);
        QVERIFY(!style.aboveScaleMinimum(200001,200000));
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
        QVERIFY(style.ignoreScaleMinimum);
        obstruction.geometry = HazardGeometry::Point;
        obstruction.category = 10;
        // 同时满足 WATLEV7 的点先命中 CATOBS10 的 Other 直接行，线/面对应行属于基本类别。
        style = hazardStyle(prepareHazard(obstruction), {10, 10});
        QVERIFY(!style.displayBase && style.aboveScaleMinimum(200001,200000));
    }

    // EXPSOU=1 保留未知深度，原版不把关联面的浅限当作该岩礁的测深。
    void rockOnDepthBoundary()
    {
        Obstruction rock;
        rock.kind = HazardKind::Rock;
        rock.waterLevel = 3;
        rock.exposition = 1;
        rock.waters = {{"DEPARE", 11, 4., 10., true}, {"DEPARE", 12, 10., 20., false}};
        auto rules = prepareHazard(rock);
        QVERIFY(std::isinf(rules.dangerDepth));
        auto style = hazardStyle(rules, {10, 10});
        QCOMPARE(style.glyph, HazardGlyph::UWTROC03);
        QVERIFY(!style.ignoreScaleMinimum && !style.showDepth);
        style = hazardStyle(rules, {11, 10});
        QCOMPARE(style.glyph, HazardGlyph::UWTROC03);
        QVERIFY(!style.ignoreScaleMinimum && !style.showDepth);
        rock.waters.push_back({"UNSARE", 13, {}, {}, true});
        rock.exposition = 3;
        QCOMPARE(prepareHazard(rock).dangerDepth, 0.01);
        rock.waterLevel = 2;
        style = hazardStyle(prepareHazard(rock), {10, 10});
        QCOMPARE(style.glyph, HazardGlyph::LNDARE01);
        QCOMPARE(style.priority, 4);
        QVERIFY(style.displayBase && style.aboveScaleMinimum(200001,200000));
        QVERIFY(!style.ignoreScaleMinimum && !style.showDepth);
    }

    // 固定版 OBSTRN04 在 20 米处分支，WATLEV、源类型与缺失水深分别参与选择。
    void tidalPoints()
    {
        Obstruction point;
        point.depth = 20.;
        const auto glyph = [&](int water, HazardGlyph expected, bool depth) {
            point.waterLevel = water;
            for (const double safetyDepth : {9., 20., 30.}) {
                const auto style = hazardStyle(prepareHazard(point), {15, safetyDepth});
                QCOMPARE(style.glyph, expected);
                QCOMPARE(style.showDepth, depth);
            }
        };
        glyph(0, HazardGlyph::DANGER01, true);
        glyph(1, HazardGlyph::LNDARE01, false);
        glyph(2, HazardGlyph::LNDARE01, false);
        glyph(3, HazardGlyph::DANGER52, true);
        glyph(4, HazardGlyph::DANGER53, true);
        glyph(5, HazardGlyph::DANGER53, true);
        glyph(6, HazardGlyph::DANGER51, true);
        point.kind = HazardKind::Rock;
        glyph(3, HazardGlyph::DANGER51, true);
        glyph(4, HazardGlyph::UWTROC04, false);
        point.depth = 20.1;
        glyph(4, HazardGlyph::DANGER52, true);
        point.kind = HazardKind::Obstruction;
        glyph(1, HazardGlyph::DANGER52, true);
        point.depth.reset();
        glyph(2, HazardGlyph::OBSTRN11, false);
        glyph(3, HazardGlyph::OBSTRN01, false);
        glyph(4, HazardGlyph::OBSTRN03, false);
        point.kind = HazardKind::Rock;
        glyph(2, HazardGlyph::LNDARE01, false);
        glyph(3, HazardGlyph::UWTROC03, false);
        glyph(0, HazardGlyph::UWTROC04, false);
    }

    // 对象自身的低精度会让固定版 OBSTRN04 线分支提前返回；面的质量标志仍在中心。
    void lineAndAreaWater()
    {
        Obstruction obstruction;
        obstruction.geometry = HazardGeometry::Line;
        obstruction.positionQuality = 4;
        obstruction.depth = 11;
        auto style = hazardStyle(prepareHazard(obstruction), {10, 10});
        QVERIFY(!style.showBoundary);
        QCOMPARE(style.boundaryColor, ChartColor::CHBLK);
        QVERIFY(!style.lowAccuracy && !style.showDepth);
        obstruction.geometry = HazardGeometry::Area;
        style = hazardStyle(prepareHazard(obstruction), {10, 10});
        QCOMPARE(style.boundaryColor, ChartColor::CHBLK);
        QCOMPARE(style.boundaryStyle, StrokePattern::Dots);
        QVERIFY(style.lowAccuracy && !style.fill);
        obstruction.waters.push_back({"DRGARE", 17, 11., 20., true});
        style = hazardStyle(prepareHazard(obstruction), {11, 10});
        QCOMPARE(style.glyph, HazardGlyph::ISODGR51);
        QCOMPARE(style.boundaryStyle, StrokePattern::Dots);
        QVERIFY(style.fill == ChartColor::DEPVS && style.foulPattern && !style.showDepth);
    }

    // Qt 栅格按优先级叠画，OpenCPN GL 最后画点，两个后端均不随危险分类交换桶。
    void priorityWithCoast()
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
            QCOMPARE(hits[0].feature.recordId, 1);
            QCOMPARE(hits[1].feature.recordId, 89);
            const auto glHits = portrayal.hitTest({50.,50.5}, camera, mask, viewport, settings, 0, 96, 1., true);
            QCOMPARE(glHits.size(), std::size_t(2));
            QCOMPARE(glHits.front().feature.recordId, 89);

            QImage image(100, 100, QImage::Format_ARGB32_Premultiplied);
            image.setDotsPerMeterX(qRound(96. / 0.0254));
            image.setDotsPerMeterY(qRound(96. / 0.0254));
            QPainter painter(&image);
            painter.setWorldTransform(camera);
            QCOMPARE(portrayal.paint(painter, mask, viewport, settings), std::size_t(2));
            painter.end();
            QCOMPARE(image.pixelColor(50, 50), chartColor(ColorScheme::Day, ChartColor::CSTLN));
        }
    }

    // 各配色的实际 RGBA、像素盒与定位点均须使用同一套桌面图集。
    void atlasPoints()
    {
        struct Entry { HazardGlyph glyph; const char* name; };
        const Entry symbols[] = {
            {HazardGlyph::DANGER01,"DANGER01"}, {HazardGlyph::DANGER02,"DANGER02"},
            {HazardGlyph::DANGER03,"DANGER03"}, {HazardGlyph::DANGER51,"DANGER51"},
            {HazardGlyph::DANGER52,"DANGER52"}, {HazardGlyph::DANGER53,"QUESMRK1"},
            {HazardGlyph::WRECKS01,"WRECKS01"}, {HazardGlyph::WRECKS04,"WRECKS04"},
            {HazardGlyph::WRECKS05,"WRECKS05"}, {HazardGlyph::WRECKS07,"WRECKS07"},
            {HazardGlyph::ISODGR01,"ISODGR01"}, {HazardGlyph::ISODGR51,"ISODGR51"}, {HazardGlyph::FOULGND1,"FOULGND1"},
            {HazardGlyph::ACHARE02,"ACHARE02"}, {HazardGlyph::OBSTRN01,"OBSTRN01"},
            {HazardGlyph::OBSTRN03,"OBSTRN03"}, {HazardGlyph::OBSTRN11,"OBSTRN11"},
            {HazardGlyph::UWTROC03,"UWTROC03"}, {HazardGlyph::UWTROC04,"UWTROC04"},
            {HazardGlyph::LOWACC01,"LOWACC01"}, {HazardGlyph::LNDARE01,"LNDARE01"}
        };
        for (const auto scheme : {ColorScheme::Day,ColorScheme::Dusk,ColorScheme::Night}) {
            for (const auto& entry : symbols) {
                const auto* bitmap = hazardBitmap(entry.glyph, scheme);
                QVERIFY2(bitmap,entry.name);
                QCOMPARE(bitmap->image,lookupEngine().symbolBitmap(QString::fromLatin1(entry.name),scheme));
                QCOMPARE(bitmap->bounds96.size(),QSizeF(bitmap->image.size()));
            }
            QVERIFY(!hazardBitmap(HazardGlyph::None,scheme));
            const auto* missing=hazardBitmap(HazardGlyph::FLTHAZ02,scheme);
            QVERIFY(missing); QCOMPARE(missing->image,lookupEngine().symbolBitmap("QUESMRK1",scheme));
        }
        QCOMPARE(hazardBitmap(HazardGlyph::OBSTRN01,ColorScheme::Day)->bounds96,QRectF(-6,-6,13,13));
        QCOMPARE(hazardBitmap(HazardGlyph::LOWACC01,ColorScheme::Day)->bounds96,QRectF(-36,-39,34,37));
        QCOMPARE(hazardBitmapBounds(QRectF(-36,-39,34,37),120.,1.5),QRectF(-67./1.5,-73./1.5,63./1.5,69./1.5));
        QCOMPARE(hazardBitmap(HazardGlyph::ISODGR01,ColorScheme::Day)->image.pixelColor(10,10).alpha(),0);
    }

    // QUAPOS01 偏离标位。视口只含质量标志时仍须从同一套图集绘制和点中真实对象。
    void lowAccuracyOutsideAnchor()
    {
        DayChart chart;
        chart.objects = {{"OBSTRN", "", 341, {}}};
        Obstruction point;
        point.objectIndex = 0;
        point.waterLevel = 3;
        point.positionQuality = 4;
        point.position = {.5,-.5};
        chart.obstructions = {point};
        const DayPortrayal portrayal(chart,0);
        const auto camera = QTransform::fromScale(200.,200.);
        const auto* mark = hazardBitmap(HazardGlyph::QUAPOS01,ColorScheme::Day);
        QVERIFY(mark);
        QPoint probe;
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < mark->image.width(); ++x)
                if (mark->image.pixelColor(x,y).alpha() > 160)
                    probe = QPoint(100,100) + mark->bounds96.topLeft().toPoint() + QPoint(x,y);
        QVERIFY(!probe.isNull());
        const QRectF viewport = camera.inverted().mapRect(QRectF(probe-QPoint(2,2),QSize(5,5)));
        QPainterPath coverage;
        coverage.addRect(viewport);
        QImage canvas(200,200,QImage::Format_ARGB32_Premultiplied);
        canvas.setDotsPerMeterX(qRound(96/.0254));
        canvas.setDotsPerMeterY(qRound(96/.0254));
        canvas.fill(Qt::transparent);
        QPainter painter(&canvas);
        painter.setWorldTransform(camera);
        QCOMPARE(portrayal.paint(painter,coverage,viewport,{},0,ColorScheme::Day,{},true),std::size_t(1));
        painter.end();
        const auto source = probe - QPoint(100,100) - mark->bounds96.topLeft().toPoint();
        QCOMPARE(canvas.pixelColor(probe).alpha(),mark->image.pixelColor(source).alpha());
        const auto hits = portrayal.hitTest(probe,camera,coverage,viewport,{},0,96);
        QCOMPARE(hits.size(),std::size_t(1));
        QCOMPARE(hits.front().feature.recordId,341);
    }

    // Qt 以真实上游 TX(OBJNAM,...,26) 绘制碍航物名称，切换文字组只改变对应标注。
    void namedRockGroup()
    {
        DayChart chart;
        chart.objects={{"UWTROC","Horn Rock",34,{{"OBJNAM","Horn Rock"}}}};
        Obstruction rock;
        rock.kind=HazardKind::Rock;
        rock.objectIndex=0;
        rock.position={.5,-.5};
        chart.obstructions.push_back(rock);
        const DayPortrayal scene(chart,0);
        QPainterPath coverage;
        const QRectF view(0,0,1,1);
        coverage.addRect(view);
        const auto frame=[&](int group) {
            QImage image(200,200,QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.scale(200,200);
            DepthDisplaySettings settings;
            settings.textGroups={group};
            scene.paint(painter,coverage,view,settings,0,ColorScheme::Day,{},true);
            painter.end();
            return image;
        };
        QVERIFY(frame(26)!=frame(21));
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

    // 262 行来自上游条件过程；另 34 行逐行覆盖固定显示库五张表的直接查找行。
    void upstreamCases()
    {
        QFile file(QFINDTESTDATA("data/portrayal-reference/obstrn04-cases.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        file.readLine();
        int rows=0;
        while (!file.atEnd()) {
            auto line=file.readLine();
            while (line.endsWith('\n') || line.endsWith('\r')) line.chop(1);
            const auto v=line.split('\t');
            QCOMPARE(v.size(),14);
            Obstruction object;
            object.kind=v[1]=="UWTROC" ? HazardKind::Rock : HazardKind::Obstruction;
            object.geometry=v[2]=="point" ? HazardGeometry::Point : v[2]=="line" ? HazardGeometry::Line : HazardGeometry::Area;
            DepthDisplaySettings settings{v[3].toDouble(),v[4].toDouble()};
            settings.symbolizedBoundaries=v[2]=="symbolized";
            settings.simplifiedPoints=!v[0].startsWith("Paper-");
            if (v[5]!="none") {
                WreckWater water{"DEPARE",1,{},40.,true};
                if (v[5]!="missing") water.depthMin=v[5].toDouble();
                object.waters.push_back(water);
            }
            object.category=v[6].toInt(); object.waterLevel=v[7].toInt();
            if (!v[8].isEmpty()) object.depth=v[8].toDouble();
            for (const auto& q:v[9].split(',')) if (!q.isEmpty()) object.quality.push_back(q.toInt());
            object.positionQuality=v[10].toInt(); object.exposition=v[11].toInt();
            const auto rules=prepareHazard(object);
            const auto style=hazardStyle(rules,settings);
            const auto actual=obstructionCommands(rules,style,settings.safetyDepth,v[0]!="OBSTRN04");
            QVERIFY2(actual==v[12],(line+" actual: "+actual).constData());
            QVERIFY2(style.displayBase==bool(v[13].toInt()),line.constData());
            QCOMPARE(style.priority,4);
            QCOMPARE(style.ignoreScaleMinimum,v[0]!="OBSTRN04" && bool(v[13].toInt()));
            ++rows;
        }
        QCOMPARE(rows,296);
    }
};

QTEST_APPLESS_MAIN(ObstructionPortrayalTest)
#include "obstruction_portrayal_test.moc"
