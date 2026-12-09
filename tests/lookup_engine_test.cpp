// 用桌面源库的具体查找行和颜色，检验五张表、透明度、裁剪、符号方向和文字替换。
#include "../sdk/qt/lookup_engine.h"
#include "../sdk/qt/lookup_conditions.h"
#include "../sdk/qt/hazard_portrayal.h"
#include "../sdk/qt/day_portrayal.h"
#include <enc/day_chart.h>
#include <QApplication>
#include "../sdk/qt/straight_image.h"
#include <QOffscreenSurface>
#include <QOpenGLFramebufferObject>
#include <QOpenGLPaintDevice>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <enc/portrayal_text.h>
#include <QPainter>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <QtTest>
#include <array>
#include <cmath>

namespace {
using namespace enc;
using namespace enc::qt;

// 模拟相同视口的离屏绘制，使符号、文字和边界都从真实解释器进入。
QImage render(const QString& command, const FeatureInfo& object = {}, const QPainterPath& path = {},
              ColorScheme scheme = ColorScheme::Day, double dpi = 96, QSet<int> groups = {-1},
              const QPainterPath* edges = nullptr, QRectF clip = {0,0,320,200})
{
    QImage image(320,200,QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    lookupEngine().draw(painter,command,object,path,{160,100},clip,dpi,scheme,groups,edges);
    return image;
}

// 包围非透明像素，检测是否漏画或错误扩大到整张边框。
QRect ink(const QImage& image)
{
    QRect result;
    for (int y=0; y<image.height(); ++y)
        for (int x=0; x<image.width(); ++x)
            if (qAlpha(image.pixel(x,y))) result |= QRect(x,y,1,1);
    return result;
}

// 验证器仅从原始 XML 的矢量记录与目录读取预期，不调用被测库的资源对象。
struct VectorReference {
    QString hpgl, colors;
    QPoint pivot, origin;
    QSize declared;
};
struct SourceReference {
    QSet<QString> used;
    QHash<QString,VectorReference> vectors;
    std::array<QHash<QString,QColor>,3> palettes;
};

// 只纳入字典内的海上地理和元对象，排除航海员对象及内河扩展。
SourceReference readReference(QFile& xmlFile, QFile& catalog)
{
    SourceReference result;
    QSet<QString> classes;
    const QRegularExpression record("^([0-9]+),\"[^\"]*\",([A-Z0-9_]{6}),.*,[GM],");
    while (!catalog.atEnd()) {
        const auto row = record.match(QString::fromUtf8(catalog.readLine()));
        if (row.hasMatch() && row.captured(1).toInt()<500) classes.insert(row.captured(2));
    }
    const QStringList schemes{"DAY_BRIGHT","DUSK","NIGHT"};
    QXmlStreamReader xml(&xmlFile);
    int palette = -1;
    bool symbol=false, vector=false, marine=false, bitmap=false, preferBitmap=true;
    QString name;
    VectorReference current;
    while (!xml.atEnd()) {
        xml.readNext();
        const auto tag=xml.name().toString();
        if (xml.isEndElement()) {
            if (tag=="lookup") marine=false;
            else if (tag=="vector") vector=false;
            else if (tag=="color-table") palette=-1;
            else if (tag=="symbol") {
                if (!current.hpgl.isEmpty() && (!bitmap || !preferBitmap)) result.vectors.insert(name,current);
                else result.vectors.remove(name);
                symbol=false;
            }
            continue;
        }
        if (!xml.isStartElement()) continue;
        const auto attrs=xml.attributes();
        if (tag=="symbol") { symbol=true; current={}; name.clear(); bitmap=false; preferBitmap=true; }
        else if (symbol && tag=="vector") {
            vector=true;
            current.declared={attrs.value("width").toInt(),attrs.value("height").toInt()};
        }
        else if (symbol && tag=="name") name=xml.readElementText();
        else if (symbol && tag=="bitmap") bitmap=true;
        else if (symbol && tag=="prefer-bitmap") {
            const auto preference=xml.readElementText();
            preferBitmap=preference!="no" && preference!="false";
        }
        else if (symbol && tag=="HPGL") current.hpgl=xml.readElementText();
        else if (symbol && tag=="color-ref") current.colors=xml.readElementText();
        else if (vector && tag=="pivot") current.pivot={attrs.value("x").toInt(),attrs.value("y").toInt()};
        else if (vector && tag=="origin") current.origin={attrs.value("x").toInt(),attrs.value("y").toInt()};
        else if (tag=="lookup") marine=classes.contains(attrs.value("name").toString());
        else if (marine && tag=="instruction") {
            for (const auto& op : xml.readElementText().split(';'))
                if (op.startsWith("SY(")) result.used.insert(op.mid(3).section(',',0,0).section(')',0,0));
        } else if (tag=="color-table") palette=schemes.indexOf(attrs.value("name").toString());
        else if (palette>=0 && tag=="color") result.palettes[std::size_t(palette)].insert(attrs.value("name").toString(),
                    QColor(attrs.value("r").toInt(),attrs.value("g").toInt(),attrs.value("b").toInt()));
    }
    return result;
}

// 独立从有墨的 HPGL 端点/圆计算相对 pivot 的毫米包围框；抬笔移动本身没有笔迹。
QRectF coordinateEnvelope(const VectorReference& symbol)
{
    QPointF cursor;
    QRectF result;
    const auto include=[&](QPointF p,double radius) { result=result.united(QRectF(p-QPointF(radius,radius),QSizeF(radius*2,radius*2))); };
    double pen=.15;
    bool visible=true;
    for (const auto& op : symbol.hpgl.split(';',Qt::SkipEmptyParts)) {
        const auto code=op.left(2), arg=op.mid(2);
        if (code=="SW") pen=.15*qMax(1,arg.toInt());
        else if (code=="ST") visible=arg.toInt()<4;
        else if (code=="CI" && visible) include(cursor,.01*arg.toDouble()+pen);
        else if (code=="PU" || code=="PD") {
            if (code=="PD" && visible) include(cursor,pen);
            const auto points=arg.split(',');
            for (int i=0;i+1<points.size();i+=2) {
                cursor=(QPointF(points[i].toDouble(),points[i+1].toDouble())-symbol.pivot)*.01;
                if (code=="PD" && visible) include(cursor,pen);
            }
        }
    }
    return result;
}
}

class LookupEngineTest : public QObject {
    Q_OBJECT
private slots:
    // 构建指定资源缺失即暴露，避免所有图空白的退化被跳过。
    void initTestCase() { QVERIFY2(lookupEngine().ready(),qPrintable(lookupEngine().error())); }

    // 反向航道跨两个分配片区，只允许同向或反向共线的部分出墨，虚线沿原始边计距。
    void fairwayDashKeepsPhaseAcrossCoverageGaps()
    {
        QPainterPath edge;
        edge.moveTo(60,146);
        edge.lineTo(60,8);
        const auto draw = [&](const QPainterPath& owned) {
            QImage image(90,160,QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setClipRect(QRect(60,0,30,160));
            lookupEngine().drawBoundaryDashes(painter,"LS(DASH,1,CHGRD)",edge,owned,ColorScheme::Day,12.);
            painter.end();
            return image;
        };
        QPainterPath full, pieces;
        full.addRect(10,0,50,158);
        pieces.addRect(10,17,50,31);
        pieces.addRect(10,72,50,49);
        pieces.addRect(55,135,14,8); // 穿过航道但没有重合边。
        const auto uncut = draw(full), clipped = draw(pieces);
        QVERIFY(ink(clipped).height() > 65);
        for (int y = 0; y < clipped.height(); ++y) {
            const bool owned = (17 <= y && y < 48) || (72 <= y && y < 121);
            QCOMPARE(clipped.pixel(60,y), owned ? uncut.pixel(60,y) : QRgb(0));
            QCOMPARE(clipped.pixel(59,y), QRgb(0));
            QCOMPARE(clipped.pixel(61,y), QRgb(0));
        }
    }

    // 原始 GL 图集以子框定位。放大后的首末行须采到框外不同颜色的纹素，绘制范围止于目标框。
    void atlasEdgesSampleAdjacentTexels()
    {
        QOpenGLContext context;
        if (!context.create() && QGuiApplication::platformName() == "offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The headless Qt platform cannot create a GL context.");
        QVERIFY(context.isValid());
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        QVERIFY(context.makeCurrent(&surface));
        QOpenGLFramebufferObject target(16,16,QOpenGLFramebufferObject::CombinedDepthStencil);
        QVERIFY(target.bind());
        QImage atlas(5,6,QImage::Format_RGBA8888);
        atlas.fill(Qt::red);
        for (int x=0; x<atlas.width(); ++x) {
            atlas.setPixelColor(x,0,Qt::green);
            atlas.setPixelColor(x,3,Qt::blue);
        }
        QOpenGLPaintDevice device(target.size());
        QPainter p(&device);
        p.fillRect(0,0,16,16,Qt::black);
        drawStraightImage(p,{4,4,8,8},atlas,ImageInk::Symbol,{1,1,2,2});
        p.end();
        const auto result = target.toImage();
        QCOMPARE(result.pixelColor(7,7),QColor(Qt::red));
        QCOMPARE(result.pixelColor(7,3),QColor(Qt::black));
        QCOMPARE(result.pixelColor(7,12),QColor(Qt::black));
        const auto upper = result.pixelColor(7,4), lower = result.pixelColor(7,11);
        QVERIFY(std::abs(upper.green()-96)<=1 && upper.blue()==0);
        QVERIFY(std::abs(lower.blue()-96)<=1 && lower.green()==0);
        QImage raster(target.size(),QImage::Format_ARGB32_Premultiplied);
        raster.fill(Qt::black);
        QPainter software(&raster);
        software.setRenderHint(QPainter::SmoothPixmapTransform);
        drawStraightImage(software,{4,4,8,8},atlas,ImageInk::Symbol,{1,1,2,2});
        software.end();
        QCOMPARE(raster.pixelColor(7,3),QColor(Qt::black));
        QCOMPARE(raster.pixelColor(7,12),QColor(Qt::black));
        // Qt 光栅变换与定点双线性插值在末行产生 94/255，GPU 理论值为 96/255。
        QVERIFY(std::abs(raster.pixelColor(7,4).green()-upper.green())<=2);
        QVERIFY(std::abs(raster.pixelColor(7,11).blue()-lower.blue())<=2);
    }

    // 双倍 DPR、复合模板剪裁和半透明宿主用同一组逻辑坐标；下一条 Qt 笔画也必须保持裁剪。
    void clippedStraightImageOnTransparentHost()
    {
        QOpenGLContext context;
        if (!context.create() && QGuiApplication::platformName() == "offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The headless Qt platform cannot create a GL context.");
        QVERIFY(context.isValid());
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        QVERIFY(context.makeCurrent(&surface));
        QOpenGLFramebufferObject target(80, 64, QOpenGLFramebufferObject::CombinedDepthStencil);
        QVERIFY(target.bind());
        QOpenGLPaintDevice device(target.size());
        device.setDevicePixelRatio(2);
        QImage sprite(3,5,QImage::Format_RGBA8888);
        sprite.fill(QColor(200,100,52,128));
        // 清空 FBO，然后由宿主写入半透明底色。
        auto& gl = *context.functions();
        gl.glClearColor(0,0,0,0);
        gl.glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        QPainter p(&device);
        p.fillRect(QRectF(0,0,40,32),QColor(20,40,60,128));
        QPainterPath mask;
        mask.addRect(QRectF(3,3,31,22));
        mask.addEllipse(QRectF(13,8,11,12));
        p.setClipPath(mask);
        p.setClipRect(QRectF(4,3,28,19),Qt::IntersectClip);
        p.setOpacity(.5);
        drawStraightImage(p, QRectF(0,0,40,32), sprite, ImageInk::Symbol);
        p.setOpacity(1);
        p.fillRect(QRectF(5,5,2,2),Qt::magenta);
        p.fillRect(QRectF(16,12,3,3),Qt::magenta);
        p.end();
        const auto image = target.toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const auto composited = image.pixel(20,12);
        // 目标 alpha=.5*(1-.25)+.25，RGB 保持预乘显示，无双乘 alpha。
        QVERIFY(std::abs(qAlpha(composited)-160) <= 1);
        QVERIFY(std::abs(qRed(composited)-58) <= 1);
        QVERIFY(std::abs(qGreen(composited)-40) <= 1);
        QVERIFY(std::abs(qBlue(composited)-35) <= 1);
        const auto background = qRgba(10,20,30,128);
        QCOMPARE(image.pixel(36,26),background); // 宿主模板中的孔。
        QCOMPARE(image.pixel(66,26),background); // 第二个矩形剪裁范围以外。
        QCOMPARE(image.pixel(2,2),background);
        QCOMPARE(image.pixel(12,12),qRgb(255,0,255)); // native pass 后继续使用 Qt。
    }
    // 整目录为空时，显式返回错误及无规则。
    void missingResources()
    {
        QTemporaryDir folder;
        LookupEngine missing(folder.path());
        QVERIFY(!missing.ready());
        QVERIFY(!missing.error().isEmpty());
        QVERIFY(!missing.find({},LookupTable::Plain));
    }

    // 同名三种几何及两种点、面模式走各自查找表；空行和未知类分别处理。
    void selectTableAndPriority()
    {
        const FeatureInfo mark{"LNDMRK","",1,{{"CATLMK","17"},{"FUNCTN","33"},{"CONVIS","1"}}};
        const auto& engine = lookupEngine();
        const auto* selected = engine.find(mark,LookupTable::Plain);
        QVERIFY(selected);
        QCOMPARE(selected->rcid,32121);
        QCOMPARE(selected->category,1);
        QCOMPARE(engine.find(mark,LookupTable::Lines)->rcid,31838);
        QCOMPARE(engine.find(mark,LookupTable::Simplified)->rcid,31192);
        QCOMPARE(engine.find({"BRIDGE"},LookupTable::Paper)->instruction,QString());
        QVERIFY(!engine.find({"ZZZZZZ"},LookupTable::Simplified));
        QVERIFY(engine.find({"ZZZZZZ"},LookupTable::Simplified,true)->instruction.contains("QUESMRK1"));
        QCOMPARE(engine.find({"ACHARE"},LookupTable::Plain)->instruction,
                 QString("SY(ACHARE51);LS(DASH,2,CHMGF);CS(RESTRN01)"));
        QVERIFY(engine.find({"ACHARE"},LookupTable::Symbolized)->instruction.contains("LC(ACHARE51)"));
        FeatureInfo multi{"BCNLAT","",2,{{"COLOUR","3,1,7"}}};
        QCOMPARE(engine.find(multi,LookupTable::Simplified)->rcid,31054);
        multi.attributes[0].second = "3";
        QCOMPARE(engine.find(multi,LookupTable::Simplified)->rcid,31052);
        multi.attributes[0].second = "3,4,3";
        QCOMPARE(engine.find(multi,LookupTable::Simplified)->rcid,31049);
        multi.attributes[0].second = "03"; // L 型单值也是字符串。
        QCOMPARE(engine.find(multi,LookupTable::Simplified)->rcid,31054);
        // 同一输入中 E 型按整数比较，L、S 型仍须精确相等。
        const FeatureInfo padded{"BOYSPP","",1,{{"BOYSHP","02"},{"COLOUR","6"},{"INFORM","white/orange"}}};
        QCOMPARE(engine.find(padded,LookupTable::Paper)->rcid,3024200);
        QCOMPARE(engine.find({"DEPARE"},LookupTable::Plain)->rcid,32076);
        QCOMPARE(engine.find({"DEPARE"},LookupTable::Symbolized)->rcid,32415);
        FeatureInfo exact{"TOPMAR","",8,{{"COLOUR","4"},{"INFORM","square|SG"}}};
        QCOMPARE(engine.find(exact,LookupTable::Paper)->rcid,940121);
        // INFORM 是自由文本，附带说明时回到仅匹配 COLOUR4 的顶标行。
        exact.attributes[1].second = "square|SG, additional information";
        QCOMPARE(engine.find(exact,LookupTable::Paper)->rcid,94012);
    }

    // 直接取 5.14.2 源行检验问号计分、无缺省行、跨类覆盖以及 XML id 并列时的优先级。
    void desktopSelectionOrder()
    {
        const auto& engine = lookupEngine();
        QCOMPARE(engine.find({"DEPARE"},LookupTable::Plain)->rcid,32076);
        QCOMPARE(engine.find({"DEPARE","",1,{{"DRVAL1",""},{"DRVAL2",""}}},LookupTable::Plain)->rcid,32076);
        QCOMPARE(engine.find({"GENNAV"},LookupTable::Paper)->rcid,54026);
        QCOMPARE(engine.find({"TUNNEL","",1,{{"BURDEP","0.000"}}},LookupTable::Plain)->rcid,32246);
        QCOMPARE(engine.find({"LIGHTS"},LookupTable::Paper)->rcid,30378);
        QCOMPARE(engine.find({"BOYSPP","",1,{{"BOYSHP","2"},{"COLOUR","6"},{"INFORM","white/orange"}}},
                             LookupTable::Paper)->rcid,3024200);
        const FeatureInfo oldMark{"notmrk","",1,{{"catnmk","48"},{"fnctnm","4"}}};
        QCOMPARE(engine.find(oldMark,LookupTable::Simplified)->rcid,31578);
        QCOMPARE(engine.find({"TOPMAR","",1,{{"TOPSHP","16"}}},LookupTable::Simplified)->rcid,31539);
    }

    // 原始色表、面孔洞、线掩蔽和笔迹 alpha 都可从结果像素独立检查。
    void areasAndEdges()
    {
        QPainterPath area, edges;
        area.addRect(10,10,240,170);
        area.addRect(80,60,90,60);
        edges.moveTo(10,10);
        edges.lineTo(250,10);
        const QString cmds = "AC(LANDA);LS(SOLD,3,CHGRD)";
        struct Sample { ColorScheme scheme; QColor land, edge, traffic; };
        for (const auto& s : {Sample{ColorScheme::Day,{201,185,122},{125,137,140},{211,166,233}},
                              Sample{ColorScheme::Dusk,{44,41,27},{54,60,61},{58,20,57}},
                              Sample{ColorScheme::Night,{13,10,8},{31,34,35},{52,18,52}}}) {
            const auto frame = render(cmds,{},area,s.scheme,96,{},&edges);
            QCOMPARE(frame.pixelColor(40,40),s.land);
            QCOMPARE(frame.pixelColor(40,10),s.edge);
            QCOMPARE(frame.pixelColor(40,179),s.land);
            QCOMPARE(frame.pixelColor(100,90).alpha(),0);
            const FeatureInfo zone{"TSEZNE"};
            for (const auto table : {LookupTable::Plain,LookupTable::Symbolized}) {
                const auto* rule = lookupEngine().find(zone,table);
                QVERIFY(rule);
                QCOMPARE(rule->rcid,table == LookupTable::Plain ? 32232 : 32573);
                const auto fill = render(rule->instruction,zone,area,s.scheme);
                QCOMPARE(fill.pixelColor(40,40),s.traffic);
                QCOMPARE(fill.pixelColor(100,90).alpha(),0);
                QCOMPARE(fill.pixelColor(5,5).alpha(),0);
            }
        }
        const auto pattern = render("AP(DRGARE01)",{},area);
        QVERIFY(!ink(pattern).isEmpty());
        QVERIFY(ink(pattern.copy(85,65,80,50)).isEmpty());
        const auto clipped = render("AP(DRGARE01)",{},area,ColorScheme::Day,96,{},nullptr,{36,36,170,90});
        QCOMPARE(pattern.copy(36,36,170,90),clipped.copy(36,36,170,90));
        QVERIFY(ink(clipped.copy(0,0,30,190)).isEmpty());
        const auto decorated = render("LC(ACHARE51)",{},area,ColorScheme::Day,96,{},&edges);
        QVERIFY(!ink(decorated).isEmpty());
        QVERIFY(ink(decorated).bottom() < 80);
    }

    // 原版将 (4243,1227) 的 pivot 纳入原始零宽框后得到 8 × 4 mm。软件画布独立验证尺寸、孔洞和裁剪。
    void overscalePattern()
    {
        QPainterPath area;
        area.addRect(20,12,286,168);
        area.addRect(88,69,46,42);
        const QString cmd="AP(OVERSC01)";
        for (const auto scheme : {ColorScheme::Day,ColorScheme::Dusk,ColorScheme::Night}) {
            const auto frame=render(cmd,{},area,scheme,254);
            const auto color=scheme==ColorScheme::Day ? QColor(125,137,140) :
                             scheme==ColorScheme::Dusk ? QColor(54,60,61) : QColor(31,34,35);
            for (int x : {100,180,260}) {
                QCOMPARE(frame.pixelColor(x,52),color);
                QCOMPARE(frame.pixelColor(x-5,52).alpha(),0);
                QCOMPARE(frame.pixelColor(x+5,52).alpha(),0);
            }
            QCOMPARE(frame.pixelColor(100,88).alpha(),0);
            QCOMPARE(frame.pixelColor(180,88),color);
            QCOMPARE(frame.pixelColor(99,9).alpha(),0);
            const QRect clip(92,37,108,75);
            QCOMPARE(render(cmd,{},area,scheme,254,{},nullptr,clip).copy(clip),frame.copy(clip));
        }
    }

    // 独立枚举原始 XML 的全部面图案（包括没有静态查找行、由条件过程引用的五种）。
    void allPatternDefinitions()
    {
        const QDir directory(qEnvironmentVariable("ENC_S52_DATA_DIR",QStringLiteral(ENC_S52_DEFAULT_DATA_DIR)));
        QFile file(directory.filePath("chartsymbols.xml"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QXmlStreamReader xml(&file);
        QSet<QString> patterns, direct;
        bool pattern=false;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.name()=="pattern") pattern=xml.isStartElement();
            else if (pattern && xml.isStartElement() && xml.name()=="name") patterns.insert(xml.readElementText());
            else if (xml.isStartElement() && xml.name()=="instruction") {
                for (const auto& op : xml.readElementText().split(';'))
                    if (op.startsWith("AP(")) direct.insert(op.mid(3).section(')',0,0));
            }
        }
        QVERIFY(!xml.hasError());
        QCOMPARE(patterns.size(),30);
        QCOMPARE(direct.size(),25);
        QVERIFY(patterns.contains(direct));
        QPainterPath full;
        full.addRect(0,0,320,200);
        full.addRect(95,65,95,75);
        for (const auto& name : patterns)
            for (const auto scheme : {ColorScheme::Day,ColorScheme::Dusk,ColorScheme::Night}) {
                const auto frame=render("AP("+name+")",{},full,scheme);
                const bool emptyTile=scheme!=ColorScheme::Day && (name=="CROSSX01" || name=="CROSSX02");
                QCOMPARE(ink(frame).isEmpty(),emptyTile);
                QVERIFY2(ink(frame.copy(98,68,89,69)).isEmpty(),qPrintable(name));
            }

    }

    // WEDKLP03 与 TOWERS74 使用图集，FAIRWY51 明确要求可旋转的矢量。
    void sourceSymbols()
    {
        const auto ink96 = ink(render("SY(WEDKLP03)"));
        const auto large = ink(render("SY(WEDKLP03)",{}, {},ColorScheme::Day,192));
        QVERIFY(ink96.width() > 3);
        QVERIFY(large.width() >= 2*ink96.width()-3);
        const auto raster = ink(render("SY(TOWERS74)"));
        QVERIFY(raster.width()>3 && raster.width()<80);
        FeatureInfo lane{"FAIRWY","",12,{{"ORIENT","90"}}};
        QCOMPARE(render("SY(FAIRWY51,ORIENT)",lane),render("SY(FAIRWY51,90)",lane));
        QCOMPARE(render("SY(FAIRWY51,0)",lane),render("SY(FAIRWY51,90)",lane));
        FeatureInfo call{"RDOCAL","",1,{{"ORIENT","90"}}};
        const auto* rule = lookupEngine().find(call,LookupTable::Paper);
        QVERIFY(rule);
        QCOMPARE(rule->rcid,30506);
        QVERIFY(rule->instruction.startsWith("SY(RCLDEF01);"));
        const auto rotated = render(rule->instruction,call);
        QCOMPARE(rotated,render("SY(RCLDEF01,90)"));
        QVERIFY(rotated != render(rule->instruction));
        const int reach = qCeil(lookupEngine().margin96("SY(FAIRWY51,ORIENT)",lane));
        QVERIFY(QRect(160-reach,100-reach,2*reach+1,2*reach+1).contains(ink(render("SY(FAIRWY51,ORIENT)",lane))));
        QCOMPARE(render("SY(MISSING1)"),render("SY(QUESMRK1)"));
    }

    // 以 OpenCPN 5.14.2 的底质字符串核对图面正文，并覆盖转义格式、文字组和未知编码。
    void formattedText()
    {
        FeatureInfo feature{"SBDARE","",7,{{"NATSUR","1,4,6"},{"ORIENT","9.2"},{"VERCLR","10.552"}}};
        const QString tail = ",3,1,2,'15110',0,0,CHBLK,25)";
        const auto actual = render("TX(NATSUR"+tail,feature);
        QVERIFY(!ink(actual).isEmpty());
        QCOMPARE(actual,render("TX('mud,sand,gravel'"+tail));
        for (auto scheme : {ColorScheme::Day,ColorScheme::Dusk,ColorScheme::Night}) {
            FeatureInfo realBed{"SBDARE","",1851,{{"NATSUR","1"}}};
            QCOMPARE(render("TX(NATSUR"+tail,realBed,{},scheme),render("TX('mud'"+tail,{}, {},scheme));
        }
        FeatureInfo extra{"SBDARE","",8,{{"NATSUR","51,56,10,?"}}};
        QCOMPARE(render("TX(NATSUR"+tail,extra),render("TX('Wd,Bo,unk,unk'"+tail));
        QCOMPARE(render("TX('Baltimore Harbor',1,2,3,'15110',0,0,CHBLK,26)"),
                 render("TX('Baltimore Harbor',1,2,2,'15110',0,0,CHBLK,26)"));
        QCOMPARE(render("TE('%03.0lf deg','ORIENT'"+tail,feature),render("TX('009 deg'"+tail));
        QCOMPARE(render("TE('clr %4.1lf','VERCLR'"+tail,feature),render("TX('clr 10.6'"+tail));
        FeatureInfo unknown{"BRIDGE","",1,{{"VERCLR","2147483641"}}};
        QVERIFY(ink(render("TE('clr %4.1lf','VERCLR'"+tail,unknown)).isEmpty());
        FeatureInfo named{"SEAARE","Harbour",1,{{"NOBJNM","Harbour"}}};
        QVERIFY(ink(render("TX(OBJNAM"+tail,named)).isEmpty());
        named.attributes.emplace_back("OBJNAM","Sea");
        QCOMPARE(render("TX(OBJNAM"+tail,named),render("TX('Sea'"+tail));
        QVERIFY(ink(render("TX(OBJNAM"+tail,feature)).isEmpty());
        QVERIFY(ink(render("TE('%03.0lf deg','ORIENT'"+tail)).isEmpty());
        QVERIFY(ink(render("TX(NATSUR"+tail,feature,{},ColorScheme::Day,96,{11})).isEmpty());
        QCOMPARE(render("TX(NATSUR"+tail,feature,{},ColorScheme::Day,96,{25}),actual);
        QCOMPARE(expandLookupInstructions("SY(ABC);CS(TEST0001);TX(DEF)",[](QString name) {
            return name == "TEST0001" ? "AP(A);LS(B)" : "";
        }),QString("SY(ABC);AP(A);LS(B)"));
    }

    // 独立 wxScreenDC 实测的度量：192 DPI 上规格 X 宽 14，22 pt Wk 的 92×78 含下降部 16。
    void desktopTextMetrics()
    {
        using namespace enc::portrayal;
        QCOMPARE(chartTextPoints(9,10),11);
        const auto place = placeText({92,78,16},14,.5,3,1,2,0);
        QCOMPARE(place.x,28);
        QCOMPARE(place.y,-30);
        const auto centered = placeText({92,78,16},14,.5,1,2,0,0);
        QCOMPARE(centered.x,-23);
        QCOMPARE(centered.y,-18);
        QCOMPARE(int(textCoverage(255,64,0)),106);
        for (double dpi : {96.,144.,192.}) {
            for (auto scheme : {ColorScheme::Day, ColorScheme::Dusk, ColorScheme::Night}) {
                const auto mark = wreckLabel(dpi,1,scheme,true);
                QVERIFY(!mark.image.isNull());
                QImage expected(320,200,QImage::Format_ARGB32_Premultiplied);
                expected.fill(Qt::transparent);
                QPainter painter(&expected);
                painter.setRenderHint(QPainter::SmoothPixmapTransform);
                painter.drawImage(mark.bounds.translated(160,100),mark.image);
                painter.end();
                QCOMPARE(render("TX('Wk',3,1,2,'15110',2,0,CHBLK,21)",{}, {},scheme,dpi),expected);
            }
        }
    }

#ifdef Q_OS_WIN
    // 独立 OpenCPN OpenGL 捕获的 Wk 全部位于颜色均匀的水域，可逐通道核对实际字形。
    void windowsGlyphAgainstOpenCpn()
    {
        const auto font = QApplication::font("QMessageBox");
        if (font.family() != "Microsoft YaHei UI" || font.pointSize() != 9)
            QSKIP("Reference uses Microsoft YaHei UI 9 pt.");
        // 5.14.2 在这台 192 DPI 设备上预先用 18pt Arial 作网格字。空面名规格 X
        // 在 18pt 复用该字，而 10、20pt 保持各自的默认字体，覆盖分别使用 -1/0/2 的标位。
        for (const auto& sample : {std::make_pair(10,14),std::make_pair(18,31),std::make_pair(20,27)}) {
            LookupTextSpec spec{sample.first,5,1,2,0,0};
            const auto centered = lookupTextImage("sample",spec,Qt::black,192.,1.,false);
            spec.xOffset = -1;
            const auto shifted = lookupTextImage("sample",spec,Qt::black,192.,1.,false);
            QCOMPARE(centered.bounds.x()-shifted.bounds.x(),double(sample.second));
        }
        const auto path = QFINDTESTDATA("data/portrayal-reference/us5balba-352-opencpn-gl.png");
        const QImage reference(path);
        QCOMPARE(reference.size(),QSize(2122,1203));
        const QRect roi(1087,569,61,41);
        const QPointF anchor(reference.width()/2,reference.height()/2);
        const auto glyph = wreckLabel(192,1,ColorScheme::Day,true);
        QImage expected(roi.size(),QImage::Format_RGB32);
        expected.fill(reference.pixel(roi.bottomRight()));
        QPainter painter(&expected);
        painter.drawImage(glyph.bounds.translated(anchor-roi.topLeft()),glyph.image);
        painter.end();
        int worst = 0;
        for (int y=0; y<roi.height(); ++y) for (int x=0; x<roi.width(); ++x) {
            const auto a=expected.pixel(x,y), b=reference.pixel(roi.x()+x,roi.y()+y);
            worst = std::max({worst,std::abs(qRed(a)-qRed(b)),std::abs(qGreen(a)-qGreen(b)),std::abs(qBlue(a)-qBlue(b))});
        }
        QVERIFY2(worst <= 2,qPrintable(QString("Maximum RGB difference: %1").arg(worst)));
    }
#endif

    // 同一标位的两个海域名按源记录先后避让，隐藏的文字即使在较短名称外也不能点选。
    void declutterLabels()
    {
        DayChart chart;
        chart.objects = {{"SEAARE","I",10,{{"OBJNAM","I"}}},
                         {"SEAARE","Wide Second Name",20,{{"OBJNAM","Wide Second Name"}}}};
        ChartGeometry label;
        label.primitive = 1;
        label.anchor = {1.6,-1.0};
        label.objectIndex = 0;
        chart.lookupFeatures.push_back(label);
        DayPortrayal first(chart,0);
        label.objectIndex = 1;
        chart.lookupFeatures.insert(chart.lookupFeatures.begin(),label);
        DayPortrayal both(chart,0);
        const QRectF view(0,0,3.2,2);
        QPainterPath coverage;
        coverage.addRect(view);
        const auto transform = QTransform::fromScale(100.,100.);
        DepthDisplaySettings settings;
        settings.textGroups = {26};
        const auto frame = [&](const DayPortrayal& layer) {
            QImage image(320,200,QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setTransform(transform);
            layer.paint(painter,coverage,view,settings);
            return image;
        };
        const auto all = frame(both);
        settings.declutterText = true;
        const auto placed = frame(both);
        QCOMPARE(placed,frame(first));
        QVERIFY(placed != all);
        for (int y=75; y<128; ++y) for (int x=80; x<143; ++x) {
            if (all.pixel(x,y) == placed.pixel(x,y)) continue;
            QPointF click(x+.5,y+.5);
            const double dpi = QImage(1,1,QImage::Format_RGB32).logicalDpiX();
            QVERIFY(both.hitTest(click,transform,coverage,view,settings,0,dpi).empty());
            settings.declutterText = false;
            const auto hits = both.hitTest(click,transform,coverage,view,settings,0,dpi);
            QVERIFY(!hits.empty());
            QCOMPARE(hits.front().feature.recordId,20);
            return;
        }
        QFAIL("The second label did not extend beyond the first label");
    }

    // MARSYS51 的 HPGL 数据从 x=112 的 pivot 起绘，每次前进 2558+109-112 个百分之一毫米。
    void calibratedComplexLine()
    {
        const double physical = 3072./312.;
        const double period = (2558.+109.-112.)*.01*physical;
        const auto draw = [&](double length, bool subdivide = false) {
            QImage image(1080,100,QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            QPainterPath edge(QPointF(5,50));
            if (subdivide) {
                for (int x=105; x<length; x+=100) {
                    edge.lineTo(x,50);
                    edge.moveTo(x,50);
                }
            }
            edge.lineTo(5+length,50);
            lookupEngine().draw(painter,"LC(MARSYS51)",{},edge,{},image.rect(),96,ColorScheme::Day,{},nullptr,physical);
            return image;
        };
        const auto image = draw(1050);
        // 相接的 FSPT 可能把一条长直边拆为十余段。简化应使同一印模的相位贯通整条链。
        QCOMPARE(draw(1050,true).copy(0,0,750,100),image.copy(0,0,750,100));
        for (int i=0; i<4; ++i) {
            // 上三分之一只包含 A 的顶点；每个 A 均应位于该周期的 pivot 之后约 7.3 mm。
            const int x = qRound(5 + i*period + 7.31*physical);
            QVERIFY(!ink(image.copy(x-8,33,17,5)).isEmpty());
            QVERIFY(ink(image.copy(x+10,33,12,5)).isEmpty());
        }
        const auto shortInk = ink(draw(std::floor(period)));
        QVERIFY(!shortInk.isEmpty());
        QVERIFY(shortInk.height() <= 2);
    }

    // 两种平台全部 33 种编码均有真实查得到的符号，缺失形状和未列形状的图形不同。
    void newObjectSectorPicking()
    {
        using namespace enc;
        DepthDisplaySettings display;
        display.displayPixelsPerMm=2; display.displayWidthMm=180; display.textGroups.clear();
        const QRectF view(-1,-1,2,2);
        QPainterPath coverage;
        coverage.addRect(view);
        QTransform transform;
        transform.translate(100,100);
        transform.scale(100,100);
        for (const int primitive:{1,2,3}) {
            DayChart chart;
            chart.objects.push_back({"NEWOBJ","",primitive,{{"SYMINS","CA(CHGRN,4,LITRD,2,30,150,15,0)"},{"SCAMIN","90000"}}});
            ChartGeometry g;
            g.primitive=primitive; g.objectIndex=0; g.scaleMinimum=90000;
            if (primitive==2) g.lines.push_back({{-.01,0},{.01,0}});
            if (primitive==3) g.areas.push_back({{{-.01,-.01},{.01,-.01},{.01,.01},{-.01,.01}},{}});
            chart.lookupFeatures.push_back(g);
            enc::qt::DayPortrayal portrayal(chart,0);
            const auto pick=[&](QPointF p) {
                return portrayal.hitTest(p,transform,coverage,view,display,3000,96);
            };
            const auto hits=pick({130,100});
            QCOMPARE(hits.size(),std::size_t(1));
            QCOMPARE(hits.front().feature.recordId,primitive);
            QVERIFY(pick({70,100}).empty()); // the same radius outside the chosen bearings
            QVERIFY(pick({100,100}).empty()); // 没有扇腿时圆心透明。
            chart.objects[0].attributes[0].second="CA(CHGRN,4,LITRD,2,90,180,15,25)";
            enc::qt::DayPortrayal withLegs(chart,0);
            // 第 6 个实段位于距中心 40 至 44 像素，超出半径 30 像素的灯弧。
            QCOMPARE(withLegs.hitTest({142,100},transform,coverage,view,display,3000,96).size(),std::size_t(1));
            QVERIFY(withLegs.hitTest({58,100},transform,coverage,view,display,3000,96).empty());
        }
    }

    void topmarkAndNewObject()
    {
        for (int i=1; i<=33; ++i) {
            const FeatureInfo top{"TOPMAR","",9,{{"TOPSHP",std::to_string(i)}}};
            for (bool floating : {false,true}) {
                const auto cmd = lookupCondition("TOPMAR01",top,floating,1);
                QVERIFY(cmd);
                QVERIFY2(lookupEngine().symbolGraphic(cmd->mid(3,8)),qPrintable(*cmd));
                QVERIFY2(!ink(render(*cmd)).isEmpty(),qPrintable(*cmd));
            }
        }
        QCOMPARE(*lookupCondition("TOPMAR01",{"TOPMAR","",9,{{"TOPSHP","1"}}},true,1),QString("SY(TOPMAR02)"));
        QCOMPARE(*lookupCondition("TOPMAR01",{"TOPMAR","",9,{{"TOPSHP","1"}}},false,1),QString("SY(TOPMAR22)"));
        QCOMPARE(*lookupCondition("TOPMAR01",{"TOPMAR"},false,1),QString("SY(QUESMRK1)"));
        FeatureInfo newObj{"NEWOBJ","",3,{{"SYMINS","SY(WEDKLP03);LS(SOLD,2,CHGRD)"}}};
        QCOMPARE(*lookupCondition("SYMINS01",newObj,false,3),QString::fromStdString(newObj.attributes[0].second));
        QCOMPARE(*lookupCondition("SYMINS01",{"NEWOBJ"},false,2),QString());
        newObj.attributes[0].second=std::string(79,'X')+"SY(WEDKLP03)";
        QCOMPARE(*lookupCondition("SYMINS01",newObj,false,2),QString(79,'X'));
        newObj.attributes[0].second="SY(MISSING1);SY(WEDKLP03)";
        QCOMPARE(*lookupCondition("SYMINS01",newObj,false,3),QString::fromStdString(newObj.attributes[0].second));
        for (auto scheme:{ColorScheme::Day,ColorScheme::Dusk,ColorScheme::Night}) {
            const auto mark=render("SY(QUESMRK1)",{},{},scheme);
            QVERIFY(!ink(mark).isEmpty());
            for (const auto* missing:{"FLTHAZ02","NEWOBJ01","NEWOBJ 01","DGPS01DRFSTA01","DRFSTA01","BOYSPH79",
                                       "TOPSHP33","BCNCON81","ESSARE01","PSSARE01","rdocal02","rdocal03","boyspp50"}) {
                QVERIFY(!lookupEngine().symbolGraphic(missing));
                QCOMPARE(render(QString("SY(%1)").arg(missing),{},{},scheme),mark);
            }
            QCOMPARE(render("SY(TOWERS74|)",{},{},scheme),render("SY(TOWERS74)",{},{},scheme));
        }
        // 真正的 QUESMRK1 线型另有三根短划。缺名 LC 用点表问号 HPGL，重复周期仅 0.05 mm。
        QPainterPath edge;
        edge.moveTo(4,40); edge.lineTo(110,40);
        const auto absent=render("LC(NEWOBJ01)",{},edge);
        QCOMPARE(render("LC(ARCSLN01)",{},edge),absent);
        QVERIFY(!ink(absent).isEmpty());
        QVERIFY(absent!=render("LC(QUESMRK1)",{},edge));
        QVERIFY(ink(absent.copy(50,75,120,65)).height()>10);
        QCOMPARE(*lookupCondition("DATCVR01",{"M_COVR"},false,3),QStringLiteral("LC(HODATA01)"));
        QVERIFY(!lookupCondition("OWNSHP02",{},false,1));
    }

    // 全量比较海上类直接引用的矢量定义、三色表以及定位点对应的物理笔迹范围。
    void marineVectorLibrary()
    {
        const QDir directory(qEnvironmentVariable("ENC_S52_DATA_DIR",QStringLiteral(ENC_S52_DEFAULT_DATA_DIR)));
        QFile xml(directory.filePath("chartsymbols.xml")), catalog(directory.filePath("s57objectclasses.csv"));
        QVERIFY(xml.open(QIODevice::ReadOnly));
        QVERIFY(catalog.open(QIODevice::ReadOnly));
        const auto source=readReference(xml,catalog);
        int checked=0, empty=0, translucent=0;
        QStringList extended, translucentNames;
        for (const auto& name : source.used) {
            const auto it=source.vectors.constFind(name);
            if (it==source.vectors.cend()) continue;
            const auto extent=coordinateEnvelope(it.value());
            if (extent.isEmpty()) { ++empty; continue; }
            const double scale=std::min(12.,800./std::max(extent.width(),extent.height()));
            const QPointF anchor(8-extent.left()*scale,8-extent.top()*scale);
            const QSize size(qCeil(scale*extent.width())+16,qCeil(scale*extent.height())+16);
            const QRectF expected(8,8,extent.width()*scale,extent.height()*scale);
            for (int i=0;i<3;++i) {
                QImage frame(size,QImage::Format_ARGB32);
                frame.fill(Qt::transparent);
                QPainter painter(&frame);
                lookupEngine().draw(painter,"SY("+name+")",{},{},anchor,QRectF(frame.rect()),
                                    scale*25.4,ColorScheme(i),{});
                painter.end();
                const auto box=ink(frame);
                const auto label=name+QString(" scheme=%1 actual=(%2,%3 %4x%5) expected=(8,8 %6x%7)")
                         .arg(i).arg(box.x()).arg(box.y()).arg(box.width()).arg(box.height())
                         .arg(expected.width()).arg(expected.height());
                QVERIFY2(!box.isEmpty(),qPrintable(label));
                // 端点和墨迹可能相差圆端、斜边投影或填充线宽；差异大于 1 mm 即失败。
                const double tolerance=scale+2;
                QVERIFY2(expected.adjusted(-tolerance,-tolerance,tolerance,tolerance).contains(QRectF(box)),qPrintable(label));
                QVERIFY2(QRectF(box).adjusted(-tolerance,-tolerance,tolerance,tolerance).contains(expected),qPrintable(label));
                if (i==0) {
                    const QRectF declared(anchor+QPointF(it->origin-it->pivot)*(.01*scale),
                                          QSizeF(it->declared)*(.01*scale));
                    if (!declared.adjusted(-tolerance,-tolerance,tolerance,tolerance).contains(QRectF(box)))
                        extended.append(name);
                }
                QVector<QColor> allowed;
                for (int k=0;k+6<=it->colors.size();k+=6)
                    allowed.append(source.palettes[std::size_t(i)].value(it->colors.mid(k+1,5)));
                int solid=0,matched=0,translucentMatches=0;
                for (int y=box.top();y<=box.bottom();++y)
                    for (int x=box.left();x<=box.right();++x) {
                        const auto pixel=frame.pixelColor(x,y);
                        if (pixel.alpha()<48) continue;
                        if (pixel.alpha()>=245) ++solid;
                        for (const auto& token : allowed)
                            if (std::abs(pixel.red()-token.red())<=3 && std::abs(pixel.green()-token.green())<=3 &&
                                std::abs(pixel.blue()-token.blue())<=3) {
                                if (pixel.alpha()>=245) ++matched;
                                else ++translucentMatches;
                                break;
                            }
                    }
                if (!solid) {
                    QVERIFY2(translucentMatches>0,qPrintable(label));
                    ++translucent;
                    if (i==0) translucentNames.append(name);
                }
                else QVERIFY2(matched*2>=solid,qPrintable(label+QString(" palette match %1/%2").arg(matched).arg(solid)));
            }
            ++checked;
        }
        extended.sort();
        qInfo("marine vectors %d, empty %d, translucent-only frames %d (%s), beyond XML box %d (%s)",
              checked,empty,translucent,qPrintable(translucentNames.join(',')),extended.size(),qPrintable(extended.join(',')));
        QCOMPARE(checked,27);
        QCOMPARE(empty,0);
    }

    // 固定版的三个昏、夜裁片透明，检查 SY 不会从日间图集中引入墨迹。
    void missingDarkTiles()
    {
        for (const auto& name : {"BCNSTK82","BCNSTK83","TOPSHPD5"}) {
            const auto cmd=QStringLiteral("SY(%1)").arg(name);
            QVERIFY(!ink(render(cmd,{},{},ColorScheme::Day)).isEmpty());
            QVERIFY(ink(render(cmd,{},{},ColorScheme::Dusk)).isEmpty());
            QVERIFY(ink(render(cmd,{},{},ColorScheme::Night)).isEmpty());
        }
    }
};
QTEST_MAIN(LookupEngineTest)
#include "lookup_engine_test.moc"
