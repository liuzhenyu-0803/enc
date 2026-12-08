// 从三张 S-64 原始单元进入 SDK 和地图控件，对照源几何、属性、墨迹和命中顺序。
#include "../sdk/qt/lookup_engine.h"
#include "../sdk/qt/traffic_rules.h"
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QtTest>
#include <algorithm>
#include <cmath>

namespace {
using enc::qt::MapView;
using enc::qt::LookupTable;
constexpr QRgb land = qRgb(201, 185, 122), brown = qRgb(177, 145, 57);
constexpr QRgb black = qRgb(7, 7, 7), towerInk = qRgb(34, 31, 31);
constexpr QRgb grey = qRgb(125, 137, 140), coast = qRgb(82, 90, 92);
constexpr QRgb magenta = qRgb(197, 69, 195);

// 通过共享目录和单元接口进入实际地图。只加载当前场景所属单元。
struct Scene {
    enc::Catalog catalog;
    enc::DayChart chart;
    MapView map;

    // 从目录查找真实单元，默认启用标准显示、简化点和符号化边界。
    void load(const QDir& root, const char* folder, const char* cell)
    {
        catalog = enc::readCatalog(root.filePath(QString(folder) + "/ENC_ROOT").toStdWString());
        const auto found = std::find_if(catalog.cells.begin(), catalog.cells.end(),
                                        [&](const auto& c){ return c.id == cell; });
        QVERIFY2(found != catalog.cells.end(), cell);
        chart = enc::readDayChart(*found);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        map.resize(800, 600);
        map.setCatalog(&catalog);
        map.setDayChart(int(found - catalog.cells.begin()), &chart);
        enc::DepthDisplaySettings settings;
        settings.safetyContour = settings.safetyDepth = 10;
        settings.displayCategory = 1;
        settings.symbolizedBoundaries = true;
        map.setDepthDisplaySettings(settings);
    }

    // 将地理控制点转换成当前地图的逻辑像素。
    QPoint pixel(enc::GeoPoint point) const
    {
        const auto v = map.viewport();
        return {qRound((point.lon-v.bounds.left()) * v.pixelsPerDegree),
                qRound((-point.lat-v.bounds.top()) * v.pixelsPerDegree)};
    }

    // 绘制完整视口，测试只比较预先指定的地理位置。
    QImage frame()
    {
        QImage image(map.size(), QImage::Format_RGB32);
        map.render(&image);
        return image;
    }
};

// 返回到观察者的相对次序，底层水深或陆地应排在上层图元之后。
int indexOf(const std::vector<enc::qt::FeatureHit>& hits, const char* name, int id)
{
    auto it = std::find_if(hits.begin(), hits.end(), [&](const auto& hit) {
        return hit.feature.objectClass == name && hit.feature.recordId == id;
    });
    return it == hits.end() ? -1 : int(it - hits.begin());
}

// 找出局部墨迹的包围框。容差允许由背景混入少量抗锯齿像素。
QRect ink(const QImage& image, QRect sample, QRgb target, int tolerance = 20)
{
    QRect bounds;
    sample = sample.intersected(image.rect());
    for (int y = sample.top(); y <= sample.bottom(); ++y) {
        for (int x = sample.left(); x <= sample.right(); ++x) {
            const auto c = image.pixel(x, y);
            if (std::abs(qRed(c)-qRed(target)) <= tolerance &&
                std::abs(qGreen(c)-qGreen(target)) <= tolerance &&
                std::abs(qBlue(c)-qBlue(target)) <= tolerance)
                bounds |= QRect(x,y,1,1);
        }
    }
    return bounds;
}

// 以地图坐标处为中心截取局部样框。
QRect around(QPoint p, int x, int y)
{
    return QRect(p-QPoint(x,y), p+QPoint(x,y));
}
}

// 每个分支都有独立输入和预期。桌面库原始行之外，另核对全链路实际像素。
class TrafficReferenceTest final : public QObject {
    Q_OBJECT
    QDir root{qEnvironmentVariable("ENC_S64_DISPLAY_DIR", QStringLiteral(ENC_S64_DEFAULT_DIR))};

private slots:
    // 严格模式下必须具备每张官方测试单元和所选显示库。
    void initTestCase()
    {
        if (!QFileInfo::exists(root.filePath("Standard/ENC_ROOT/AA5STNDR.000")) &&
            !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") != 1)
            QSKIP("Provide the S-64 3.1 ENC Display scenes");
        QVERIFY2(enc::qt::lookupEngine().ready(), qPrintable(enc::qt::lookupEngine().error()));
    }

    // 显著点、分类名称和显著面在标准显示出现，并保留原陆地的底色与身份。
    void conspicuousLandmarks()
    {
        Scene s;
        s.load(root, "Standard", "AA5STNDR");
        const enc::GeoPoint point{10.15545,10.10963};
        s.map.setView(point, 12000);
        const auto pos = s.pixel(point);
        const auto hits = s.map.featuresAt(pos);
        const int top = indexOf(hits, "LNDMRK", 2);
        QVERIFY(top >= 0 && indexOf(hits, "LNDARE", 189) > top);
        QVERIFY(hits[top].feature.attribute("CONVIS") == "1");
        QVERIFY(!ink(s.frame(), around(pos,14,14), black).isEmpty());
        auto settings = s.map.depthDisplaySettings();
        settings.displayCategory = 0;
        s.map.setDepthDisplaySettings(settings);
        QCOMPARE(indexOf(s.map.featuresAt(pos), "LNDMRK", 2), -1);
        QCOMPARE(s.frame().pixel(pos), land);
        settings.displayCategory = 1;
        s.map.setDepthDisplaySettings(settings);

        s.map.setView({10.141,10.120}, 12000);
        const auto named = s.pixel({10.13776,10.11633});
        const auto nameHits = s.map.featuresAt(named);
        const int namedIndex = indexOf(nameHits, "LNDMRK", 24);
        QVERIFY(namedIndex >= 0);
        const auto& feature = nameHits[namedIndex].feature;
        QVERIFY(feature.name == "5" && feature.attribute("FUNCTN") == "21");
        const auto* row = enc::qt::lookupEngine().find(feature, LookupTable::Simplified);
        QVERIFY(row);
        QCOMPARE(row->instruction, QStringLiteral("SY(BUIREL13)"));
        const auto image = s.frame();
        const auto middle = s.pixel({10.1443,10.121});
        const auto inside = s.map.featuresAt(middle);
        QVERIFY(indexOf(inside, "LNDMRK", 38) >= 0);
        QVERIFY(indexOf(inside, "LNDARE", 189) > indexOf(inside, "LNDMRK", 38));
        QCOMPARE(image.pixel(middle), brown);
        const auto side = s.pixel({10.14162,10.120795});
        QVERIFY(!ink(image, around(side,3,16), black, 90).isEmpty());
        const auto outside = s.pixel({10.1407,10.120795});
        QCOMPARE(image.pixel(outside), land);
        QCOMPARE(indexOf(s.map.featuresAt(outside), "LNDMRK", 38), -1);
    }

    // 普通塔的桌面查找行属于标准类别，在其他显示也保留。
    void ordinaryTower()
    {
        Scene s;
        s.load(root, "Other", "AA5OTHER");
        s.map.setView({10.1729379,10.107199}, 12000);
        const QPoint center(400,300);
        QVERIFY(indexOf(s.map.featuresAt(center), "LNDMRK", 135) >= 0);
        auto settings = s.map.depthDisplaySettings();
        settings.displayCategory = 0;
        s.map.setDepthDisplaySettings(settings);
        QCOMPARE(indexOf(s.map.featuresAt(center), "LNDMRK", 135), -1);
        settings.displayCategory = 2;
        s.map.setDepthDisplaySettings(settings);
        const auto hits = s.map.featuresAt(center);
        const int i = indexOf(hits, "LNDMRK", 135);
        QVERIFY(i >= 0);
        QVERIFY(hits[i].feature.attribute("CONVIS").empty());
        QVERIFY(hits[i].feature.attribute("CATLMK") == "17");
        QVERIFY(!ink(s.frame(), around(center,14,34), towerInk, 4).isEmpty());
    }

    // 在基本类别复验陆地点线、可开桥、相邻岸线及未编码净空的空标注。
    void landAndBridge()
    {
        Scene s;
        s.load(root, "Base", "AA5DBASE");
        auto settings = s.map.depthDisplaySettings();
        settings.displayCategory = 0;
        s.map.setDepthDisplaySettings(settings);
        s.map.setView({9.990,10.080}, 13000);
        const auto islet = s.pixel({9.9899484,10.081876});
        const auto coastLine = s.pixel({9.99024625,10.0779179});
        const auto image = s.frame();
        QVERIFY(indexOf(s.map.featuresAt(islet), "LNDARE", 61) >= 0);
        QVERIFY(!ink(image, around(islet,5,5), qRgb(83,89,93), 4).isEmpty());
        QVERIFY(indexOf(s.map.featuresAt(coastLine), "LNDARE", 58) >= 0);
        QVERIFY(!ink(image, around(coastLine,15,3), coast, 42).isEmpty());
        const auto clear = s.pixel({9.99024625,10.0770});
        QCOMPARE(indexOf(s.map.featuresAt(clear), "LNDARE", 58), -1);

        s.map.setView({9.931,10.1217}, 24000);
        const auto bridge = s.pixel({9.9309624,10.1174641});
        const auto line = s.pixel({9.928,10.1174641});
        const auto bridgeHits = s.map.featuresAt(bridge);
        const int i = indexOf(bridgeHits, "BRIDGE", 3);
        QVERIFY(i >= 0 && indexOf(bridgeHits, "LNDARE", 21) > i);
        QVERIFY(bridgeHits[i].feature.attribute("VERCCL").empty());
        const auto withText = s.frame();
        QVERIFY(!ink(withText, around(bridge,12,12), magenta, 55).isEmpty());
        QVERIFY(!ink(withText, around(line,4,3), grey).isEmpty());
        const double shorelineLat = 10.1284253 + (9.931-9.8333333)/(10.-9.8333333)*(10.127678-10.1284253);
        const auto shore = s.pixel({9.931,shorelineLat});
        QVERIFY(indexOf(s.map.featuresAt(shore), "COALNE", 26) >= 0);
        QVERIFY(!ink(withText, around(shore,8,3), coast, 65).isEmpty());
        settings.textGroups.clear();
        s.map.setDepthDisplaySettings(settings);
        QCOMPARE(s.frame().copy(around(bridge,40,30)), withText.copy(around(bridge,40,30)));
    }

    // 内部、边界、外侧控制点来自源多边形。灰色单箭头朝 92 度。
    void trafficAreas_data()
    {
        QTest::addColumn<QString>("object");
        QTest::addColumn<int>("rcid");
        QTest::addColumn<int>("water");
        QTest::addColumn<QPointF>("center");
        QTest::addColumn<QPointF>("interior");
        QTest::addColumn<QPointF>("edge");
        QTest::addColumn<QPointF>("exterior");
        QTest::newRow("one-way fairway") << QString("FAIRWY") << 43 << 188
            << QPointF(10.121545,10.153585) << QPointF(10.11755,10.153585)
            << QPointF(10.1137,10.153585) << QPointF(10.1126,10.153585);
        QTest::newRow("anchorage") << QString("ACHARE") << 197 << 188
            << QPointF(10.011455,10.15770502) << QPointF(10.0120,10.1584)
            << QPointF(10.00964,10.15998) << QPointF(10.00964,10.1613);
        QTest::newRow("restricted area") << QString("RESARE") << 161 << 62
            << QPointF(10.1314835,10.07057837) << QPointF(10.136,10.070)
            << QPointF(10.1226382,10.0690183) << QPointF(10.1212,10.0688);
    }

    // 与基本显示作同位对照，验证透明水面、边界切换和覆盖深度面的优先级。
    void trafficAreas()
    {
        QFETCH(QString, object);
        QFETCH(int, rcid);
        QFETCH(int, water);
        QFETCH(QPointF, center);
        QFETCH(QPointF, interior);
        QFETCH(QPointF, edge);
        QFETCH(QPointF, exterior);
        Scene s;
        s.load(root, "Standard", "AA5STNDR");
        auto px = [&](QPointF p) { return s.pixel({p.x(),p.y()}); };
        s.map.setView({center.x(),center.y()}, 15000);
        auto settings = s.map.depthDisplaySettings();
        settings.displayCategory = 0;
        s.map.setDepthDisplaySettings(settings);
        const auto base = s.frame();
        QCOMPARE(indexOf(s.map.featuresAt(px(center)), qPrintable(object), rcid), -1);
        settings.displayCategory = 1;
        settings.symbolizedBoundaries = false;
        s.map.setDepthDisplaySettings(settings);
        const auto plain = s.frame();
        const auto hits = s.map.featuresAt(px(center));
        const int i = indexOf(hits, qPrintable(object), rcid);
        QVERIFY(i >= 0 && indexOf(hits, "DEPARE", water) > i);
        QVERIFY(indexOf(s.map.featuresAt(px(edge)), qPrintable(object), rcid) >= 0);
        QCOMPARE(indexOf(s.map.featuresAt(px(exterior)), qPrintable(object), rcid), -1);
        QCOMPARE(plain.pixel(px(interior)), base.pixel(px(interior)));
        QCOMPARE(plain.pixel(px(exterior)), base.pixel(px(exterior)));
        const auto edgeBox = around(px(edge),22,22);
        QVERIFY(plain.copy(edgeBox) != base.copy(edgeBox));
        const auto centerBox = around(px(center),90,32);
        QVERIFY(plain.copy(centerBox) != base.copy(centerBox));
        if (object == "FAIRWY") {
            QVERIFY(hits[i].feature.attribute("TRAFIC") == "3");
            QCOMPARE(QString::fromStdString(std::string(hits[i].feature.attribute("ORIENT"))).toDouble(), 92.);
            // 箭头较宽的首部在标位以东，西端只有较窄的箭杆。
            const auto c = px(center);
            const auto head = ink(plain, QRect(c+QPoint(2,-16),c+QPoint(40,16)), grey, 30);
            const auto tail = ink(plain, QRect(c+QPoint(-40,-16),c+QPoint(-2,16)), grey, 30);
            QVERIFY(head.width() > 8 && tail.width() > 8);
            QVERIFY2(head.height() >= tail.height()+3,
                     qPrintable(QString("east height %1; west height %2").arg(head.height()).arg(tail.height())));
        }
        settings.symbolizedBoundaries = true;
        s.map.setDepthDisplaySettings(settings);
        const auto symbolized = s.frame();
        QVERIFY(symbolized.copy(edgeBox) != plain.copy(edgeBox));
        QCOMPARE(symbolized.pixel(px(interior)), base.pixel(px(interior)));
    }

    // 两个敏感海域的中心 SY 名均缺失，边界与中心分开选资源，点选仍应返回各自 ENC 身份。
    void sensitiveAreas()
    {
        Scene s;
        s.load(root, "Standard", "AA5STNDR");
        auto settings = s.map.depthDisplaySettings();
        settings.textGroups.clear();
        s.map.setDepthDisplaySettings(settings);
        const QPoint center(400,300);
        const auto box = around(center,40,34);
        for (int id : {85,86}) {
            s.map.setView(id == 85 ? enc::GeoPoint{10.019462,10.041089}
                                   : enc::GeoPoint{10.051854,10.041364}, 16000);
            const auto hits = s.map.featuresAt(center);
            const auto i = indexOf(hits, "RESARE", id);
            QVERIFY(i >= 0);
            QVERIFY(hits[i].feature.attribute("CATREA") == (id == 85 ? "27" : "28"));
            const auto frame = s.frame();
            const auto question=ink(frame,box,magenta,28);
            QVERIFY2(!question.isEmpty(),qPrintable(QString("RESARE %1").arg(id)));
            QVERIFY(question.width()<=18 && question.height()<=22);
            const auto* row=enc::qt::lookupEngine().find(hits[i].feature,LookupTable::Symbolized);
            QVERIFY(row && row->instruction.contains(id==85 ? "SY(ESSARE01)" : "SY(PSSARE01)"));

        }
    }

    // 独立枚举严重程度、附加限制、次级信息、禁渔及附加文字组的正反例。
    void conditionalRules()
    {
        enc::DepthDisplaySettings settings;
        settings.symbolizedBoundaries = true;
        enc::FeatureInfo f;
        f.objectClass = "RESARE";
        const auto check = [&](const char* restrictions, const char* categories,
                               const char* procedure, const char* expected, int expectedPriority) {
            f.attributes = {{"RESTRN",restrictions},{"CATREA",categories}};
            int priority = 3;
            const auto value = enc::qt::trafficProcedure(procedure, f, settings, priority);
            QVERIFY(value);
            QCOMPARE(*value, QString(expected));
            QCOMPARE(priority, expectedPriority);
        };
        check("8,1","", "RESARE02","LC(ENTRES51);SY(ENTRES61)",6);
        check("8,10","", "RESARE02","LC(ENTRES51);SY(ENTRES71)",6);
        check("2","", "RESARE02","LC(ACHRES51);SY(ACHRES51)",6);
        check("24","", "RESARE02","LC(FSHRES51);SY(FSHRES61)",6);
        check("17,10","", "RESARE02","LC(CTYARE51);SY(CTYARE71)",6);
        check("","4", "RESARE02","LC(CTYARE51);SY(INFARE51)",3);
        check("","", "RESARE02","LC(CTYARE51);SY(RSRDEF51)",3);
        check("8","9", "RESTRN01","SY(ENTRES51)",3);
        check("24","", "RESTRN01","SY(FSHRES51)",3);
        check("","9", "RESTRN01","",3);

        f.attributes = {{"CATREA","4"},{"OBJNAM","Sample reserve"}};
        const auto& library = enc::qt::lookupEngine();
        const auto* row = library.find(f, LookupTable::Plain);
        QVERIFY(row && row->instruction.contains("CHMGD,29)"));
        int priority = row->priority;
        auto commands = enc::qt::expandLookupInstructions(row->instruction, [&](const QString& name) {
            return enc::qt::trafficProcedure(name, f, settings, priority).value_or(QString());
        });
        const auto draw = [&](const QSet<int>& groups) {
            QImage image(300,150,QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            QPainterPath area;
            area.addRect(5,5,290,140);
            library.draw(painter, commands, f, area, {100,80}, image.rect(), 96.,
                         enc::ColorScheme::Day, groups);
            return image;
        };
        const auto without = draw({});
        QCOMPARE(draw({26}), without);
        QVERIFY(draw({29}) != without);
        f.attributes.pop_back();
        QCOMPARE(draw({29}), without);
    }
};

QTEST_MAIN(TrafficReferenceTest)
#include "traffic_reference_test.moc"
