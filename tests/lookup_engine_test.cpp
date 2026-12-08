// 用桌面源库的具体查找行和颜色，检验五张表、透明度、裁剪、符号方向和文字替换。
#include "../sdk/qt/lookup_engine.h"
#include "../sdk/qt/lookup_conditions.h"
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
    bool symbol=false, vector=false, marine=false;
    QString name, definition;
    VectorReference current;
    while (!xml.atEnd()) {
        xml.readNext();
        const auto tag=xml.name().toString();
        if (xml.isEndElement()) {
            if (tag=="lookup") marine=false;
            else if (tag=="vector") vector=false;
            else if (tag=="color-table") palette=-1;
            else if (tag=="symbol") {
                if (definition!="R" && !current.hpgl.isEmpty()) result.vectors.insert(name,current);
                symbol=false;
            }
            continue;
        }
        if (!xml.isStartElement()) continue;
        const auto attrs=xml.attributes();
        if (tag=="symbol") { symbol=true; current={}; name.clear(); definition.clear(); }
        else if (symbol && tag=="vector") {
            vector=true;
            current.declared={attrs.value("width").toInt(),attrs.value("height").toInt()};
        }
        else if (symbol && tag=="name") name=xml.readElementText();
        else if (symbol && tag=="definition") definition=xml.readElementText();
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
        QVERIFY(engine.find({"ZZZZZZ"},LookupTable::Simplified)->instruction.contains("QUESMRK1"));
        QVERIFY(!engine.find({"ZZZZZZ"},LookupTable::Simplified,false));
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
        struct Sample { ColorScheme scheme; QColor land, edge; };
        for (const auto& s : {Sample{ColorScheme::Day,{201,185,122},{125,137,140}},
                              Sample{ColorScheme::Dusk,{44,41,27},{54,60,61}},
                              Sample{ColorScheme::Night,{13,10,8},{31,34,35}}}) {
            const auto frame = render(cmds,{},area,s.scheme,96,{},&edges);
            QCOMPARE(frame.pixelColor(40,40),s.land);
            QCOMPARE(frame.pixelColor(40,10),s.edge);
            QCOMPARE(frame.pixelColor(40,179),s.land);
            QCOMPARE(frame.pixelColor(100,90).alpha(),0);
            QCOMPARE(render("AC(LANDA,3)",{},area,s.scheme).pixelColor(40,40).alpha(),64);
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

    // RN461 的纵划长 4 mm，重复框宽 9 mm；以每毫米十像素验证间距、孔洞及局部裁剪。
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
            for (int x : {110,200,290}) {
                QCOMPARE(frame.pixelColor(x,52),color);
                QCOMPARE(frame.pixelColor(x-5,52).alpha(),0);
                QCOMPARE(frame.pixelColor(x+5,52).alpha(),0);
            }
            QCOMPARE(frame.pixelColor(110,88).alpha(),0);
            QCOMPARE(frame.pixelColor(200,88),color);
            QCOMPARE(frame.pixelColor(109,9).alpha(),0);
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
                QVERIFY2(!ink(frame).isEmpty(),qPrintable(name+QString::number(int(scheme))));
                QVERIFY2(ink(frame.copy(98,68,89,69)).isEmpty(),qPrintable(name));
            }
        for (const auto& name : {"CROSSX01","CROSSX02"}) {
            const auto cmd=QString("AP(%1)").arg(name);
            const auto day=render(cmd,{},full,ColorScheme::Day,25.4/.32);
            for (const auto scheme : {ColorScheme::Dusk,ColorScheme::Night}) {
                const auto frame=render(cmd,{},full,scheme,25.4/.32);
                const QColor expected=scheme==ColorScheme::Dusk ? QColor(54,44,17) : QColor(15,13,5);
                int solid=0;
                for (int y=0;y<16;++y)
                    for (int x=0;x<16;++x) {
                        const auto pixel=frame.pixelColor(x,y);
                        QCOMPARE(pixel.alpha(),day.pixelColor(x,y).alpha());
                        if (pixel.alpha()==255) { QCOMPARE(pixel,expected); ++solid; }
                    }
                QVERIFY(solid>0);
            }
        }
    }

    // WEDKLP03 为矢量，TOWERS74 为位图；均验证真正的可见范围和比例。
    void sourceSymbols()
    {
        const auto small = ink(render("SY(WEDKLP03)"));
        const auto large = ink(render("SY(WEDKLP03)",{}, {},ColorScheme::Day,192));
        QVERIFY(small.width() > 3);
        QVERIFY(large.width() >= 2*small.width()-3);
        const auto raster = ink(render("SY(TOWERS74)"));
        QVERIFY(raster.width()>3 && raster.width()<80);
        FeatureInfo lane{"FAIRWY","",12,{{"ORIENT","90"}}};
        QCOMPARE(render("SY(FAIRWY51,ORIENT)",lane),render("SY(FAIRWY51,90)",lane));
        QVERIFY(render("SY(FAIRWY51,0)",lane) != render("SY(FAIRWY51,90)",lane));
        const int reach = qCeil(lookupEngine().margin96("SY(FAIRWY51,ORIENT)",lane));
        QVERIFY(QRect(160-reach,100-reach,2*reach+1,2*reach+1).contains(ink(render("SY(FAIRWY51,ORIENT)",lane))));
        QVERIFY(ink(render("SY(MISSING1)")).isEmpty());
    }

    // 文字以等价常量做像素对照，检验有序底质缩写、精度、零填充、分组及缺失输入。
    void formattedText()
    {
        FeatureInfo feature{"SBDARE","",7,{{"NATSUR","1,4,6"},{"ORIENT","9.2"},{"VERCLR","10.552"}}};
        const QString tail = ",3,1,2,'15110',0,0,CHBLK,25)";
        const auto actual = render("TX(NATSUR"+tail,feature);
        QVERIFY(!ink(actual).isEmpty());
        QCOMPARE(actual,render("TX('M S G'"+tail));
        QCOMPARE(render("TE('%03.0lf deg','ORIENT'"+tail,feature),render("TX('009 deg'"+tail));
        QCOMPARE(render("TE('clr %4.1lf','VERCLR'"+tail,feature),render("TX('clr 10.6'"+tail));
        QVERIFY(ink(render("TX(OBJNAM"+tail,feature)).isEmpty());
        QVERIFY(ink(render("TE('%03.0lf deg','ORIENT'"+tail)).isEmpty());
        QVERIFY(ink(render("TX(NATSUR"+tail,feature,{},ColorScheme::Day,96,{11})).isEmpty());
        QCOMPARE(render("TX(NATSUR"+tail,feature,{},ColorScheme::Day,96,{25}),actual);
        QCOMPARE(expandLookupInstructions("SY(ABC);CS(TEST);TX(DEF)",[](QString name) {
            return name == "TEST" ? "AP(A);LS(B)" : "";
        }),QString("SY(ABC);AP(A);LS(B);TX(DEF)"));
    }

    // 两种平台全部 33 种编码均有真实查得到的符号，缺失形状和未列形状的图形不同。
    void topmarkAndNewObject()
    {
        for (int i=1; i<=33; ++i) {
            const FeatureInfo top{"TOPMAR","",9,{{"TOPSHP",std::to_string(i)}}};
            for (bool floating : {false,true}) {
                const auto cmd = lookupCondition("TOPMAR01",top,floating,1);
                QVERIFY(cmd);
                QVERIFY2(lookupEngine().acceptsEncodedInstructions(*cmd),qPrintable(*cmd));
                QVERIFY2(!ink(render(*cmd)).isEmpty(),qPrintable(*cmd));
            }
        }
        QCOMPARE(*lookupCondition("TOPMAR01",{"TOPMAR","",9,{{"TOPSHP","1"}}},true,1),QString("SY(TOPMAR02)"));
        QCOMPARE(*lookupCondition("TOPMAR01",{"TOPMAR","",9,{{"TOPSHP","1"}}},false,1),QString("SY(TOPMAR22)"));
        QCOMPARE(*lookupCondition("TOPMAR01",{"TOPMAR"},false,1),QString("SY(QUESMRK1)"));
        FeatureInfo newObj{"NEWOBJ","",3,{{"SYMINS","SY(WEDKLP03);LS(SOLD,2,CHGRD)"}}};
        QCOMPARE(*lookupCondition("SYMINS01",newObj,false,3),QString::fromStdString(newObj.attributes[0].second));
        for (const char* prohibited : {"CS(SYMINS01)","SY(NOSUCH01)","LS(SOLD,200,CHBLK)","SY(WEDKLP03);EXEC(1)"}) {
            newObj.attributes[0].second = prohibited;
            QCOMPARE(*lookupCondition("SYMINS01",newObj,false,1),QString("SY(NEWOBJ01)"));
            QCOMPARE(*lookupCondition("SYMINS01",newObj,false,2),QString("LC(NEWOBJ01)"));
        }
        const auto mark = render("SY(NEWOBJ01)");
        QVERIFY(ink(mark).width()>=21);
        QCOMPARE(mark.pixelColor(160,99).alpha(),0);
        QVERIFY(mark.pixelColor(166,99).alpha()>200);
        QCOMPARE(render("SY(NEWOBJ 01)"),mark);
        QCOMPARE(render("SY(DGPS01DRFSTA01)"),render("SY(DRFSTA01)"));
        QVERIFY(ink(render("SY(DRFSTA01)")).width()>30);
        QVERIFY(!ink(render("SY(FLTHAZ02)")).isEmpty());
        QCOMPARE(render("SY(BOYSPH79)"),render("SY(BOYCON79)"));
        QVERIFY(lookupEngine().symbolGraphic("TOPSHP33"));
        QVERIFY(render("SY(TOPSHP33)")!=render("SY(TOPSHP29)"));
        QCOMPARE(render("SY(BCNCON81)"),render("SY(QUESMRK1)"));
        QVERIFY(!ink(render("SY(ESSARE01)")).isEmpty());
        QVERIFY(render("SY(ESSARE01)")!=render("SY(PSSARE01)"));
        QPainterPath edge;
        edge.moveTo(4,100);
        edge.lineTo(310,100);
        QVERIFY(ink(render("LC(NEWOBJ01)",{},edge)).height()>=12);
        QVERIFY(ink(render("LC(ARCSLN01)",{},edge)).height()>5);
        QVERIFY(lookupCondition("DATCVR01",{"M_COVR"},false,3)->isEmpty());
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
        QCOMPARE(checked,204);
        QCOMPARE(empty,0);
    }

    // 在图集原生像素密度对三处夜间缺图逐像素比较 alpha，并检查复原后的语义色。
    void missingDarkTiles()
    {
        for (const auto& name : {"BCNSTK82","BCNSTK83","TOPSHPD5"}) {
            const auto cmd=QStringLiteral("SY(%1)").arg(name);
            const auto day=render(cmd,{},{},ColorScheme::Day,25.4/.32);
            const auto bounds=ink(day);
            QVERIFY(!bounds.isEmpty());
            for (const auto scheme : {ColorScheme::Dusk,ColorScheme::Night}) {
                const auto actual=render(cmd,{},{},scheme,25.4/.32);
                QCOMPARE(ink(actual),bounds);
                int red=0;
                for (int y=bounds.top();y<=bounds.bottom();++y)
                    for (int x=bounds.left();x<=bounds.right();++x) {
                        const auto reference=day.pixelColor(x,y), pixel=actual.pixelColor(x,y);
                        QCOMPARE(pixel.alpha(),reference.alpha());
                        if (reference==QColor(249,56,56)) {
                            QCOMPARE(pixel,scheme==ColorScheme::Dusk ? QColor(80,28,35) : QColor(59,17,10));
                            ++red;
                        }
                    }
                QVERIFY(red>0);
            }
        }
    }
};
QTEST_MAIN(LookupEngineTest)
#include "lookup_engine_test.moc"
