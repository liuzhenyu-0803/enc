// 从 Qt Demo 的参考场景入口读取 IHO 原图，核对对象、实际墨迹、邻近水域及参数切换。
#include "main_window.h"
#include "native_demo_window.h"
#include "../sdk/qt/depth_symbols.h"
#include "../sdk/qt/hazard_portrayal.h"
#include <enc/qt/map_view.h>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QLabel>
#include <QtTest>
#include <algorithm>
#include <cmath>

namespace {
using enc::qt::MapView;
using enc::qt::FeatureHit;
constexpr QRgb water = qRgb(185, 212, 224), magenta = qRgb(197, 69, 195);
// ISODGR51 的洋红色内芯按原图集 115/255 的不透明度合成到水域。
constexpr QRgb isolatedInk = qRgb(191, 148, 211);
constexpr QRgb landMark = qRgb(83, 89, 93), shallow = qRgb(115, 181, 238);

// 物理图元由地图按设备 DPI 绘制；投影控制点使用实际视口的逻辑像素。
QPoint pixel(const MapView& map, double lon, double lat)
{
    return enc::reference::demoPoint(map,{lon,lat});
}

// 在原生附件读取色值，并将设备 DPI 传给测试中的图集投影。
QImage frame(MapView& map)
{
    auto result=enc::reference::demoFrame(map);
    result.setDotsPerMeterX(qRound(map.logicalDpiX()/.0254));
    result.setDotsPerMeterY(qRound(map.logicalDpiY()/.0254));
    return result;
}

// 检查色名在局部是否有足够的内芯像素。
int ink(const QImage& image, QPoint center, QRgb color, int tolerance = 6)
{
    int count = 0;
    for (int y = center.y() - 16; y <= center.y() + 16; ++y) {
        for (int x = center.x() - 16; x <= center.x() + 16; ++x) {
            const auto actual = image.pixel(x, y);
            if (std::abs(qRed(actual) - qRed(color)) <= tolerance &&
                std::abs(qGreen(actual) - qGreen(color)) <= tolerance &&
                std::abs(qBlue(actual) - qBlue(color)) <= tolerance)
                ++count;
        }
    }
    return count;
}

// 依屏幕实际叠放次序返回原始记录的位置。
int order(const std::vector<FeatureHit>& hits, const char* name, int rcid)
{
    const auto it = std::find_if(hits.begin(), hits.end(), [&](const auto& hit) {
        return hit.cellId == "AA5DBASE" && hit.feature.objectClass == name && hit.feature.recordId == rcid;
    });
    return it == hits.end() ? -1 : int(it - hits.begin());
}

// 沿源几何的水平直边取样，分别要求多个有墨段和无墨间隙。
void checkDashes(const QImage& image, QPoint left, QPoint right)
{
    QVERIFY(image.rect().contains(left) && image.rect().contains(right));
    int runs = 0, gaps = 0;
    bool previous = false;
    for (int x = left.x(); x <= right.x(); ++x) {
        bool marked = false;
        for (int y = left.y() - 1; y <= left.y() + 1; ++y)
            marked |= qRed(image.pixel(x, y)) < qRed(water) - 14;
        if (marked && !previous)
            ++runs;
        if (!marked)
            ++gaps;
        previous = marked;
    }
    QVERIFY2(runs >= 3 && gaps >= 3, qPrintable(QString("ink runs %1, gap pixels %2").arg(runs).arg(gaps)));
}
}

// 每条记录独立从目录打开，以避开切场景时旧帧尚未撤销的影响。
class ObstructionReferenceTest final : public QObject {
    Q_OBJECT
private slots:
    // 以官方测试单元中四个任务对象及同页另一处已知水深的水下岩礁为控制点。
    void scenes_data()
    {
        QTest::addColumn<QString>("scene");
        QTest::addColumn<QString>("kind");
        QTest::addColumn<int>("rcid");
        QTest::addColumn<QPointF>("outside");
        QTest::newRow("point obstruction") << QString("obstruction89") << QString("OBSTRN") << 89 << QPointF(9.8407, 10.0120608);
        QTest::newRow("floating line") << QString("obstruction96") << QString("OBSTRN") << 96 << QPointF(9.879939, 10.0089);
        QTest::newRow("floating area") << QString("obstruction74") << QString("OBSTRN") << 74 << QPointF(9.8690743, 10.0044);
        QTest::newRow("dry rock") << QString("rock88") << QString("UWTROC") << 88 << QPointF(9.8454, 10.0120608);
        QTest::newRow("submerged rock") << QString("rock114") << QString("UWTROC") << 114 << QPointF(9.8405, 10.0050249);
    }

    // 同一视口对照源属性、邻水、直接查找虚线及两项安全设置引起的实际变化。
    void scenes()
    {
        QFETCH(QString, scene);
        QFETCH(QString, kind);
        QFETCH(int, rcid);
        QFETCH(QPointF, outside);
        const QDir root(qEnvironmentVariable("ENC_S64_DISPLAY_DIR", QStringLiteral(ENC_S64_DEFAULT_DIR)));
        const auto dir = root.filePath("Base/ENC_ROOT");
        if (!QFileInfo::exists(QDir(dir).filePath("AA5DBASE.000")) &&
            !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") != 1)
            QSKIP("Provide the S-64 3.1 ENC Display dataset to replay AA5DBASE");
        QVERIFY(QFileInfo::exists(QDir(dir).filePath("AA5DBASE.000")));
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* depth = window.findChild<QDoubleSpinBox*>("safetyDepthInput");
        auto* contour = window.findChild<QDoubleSpinBox*>("safetyContourInput");
        QVERIFY(map && status && depth && contour);
        map->setFixedSize(800, 600);
        window.show();
        window.openDirectory(dir, scene);
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("正在显示 AA5DBASE 的海图。"), 15000);
        QCOMPARE(contour->value(), 10.);
        QCOMPARE(depth->value(), 10.);
        const QPoint center(400, 300);
        auto hits=map->featuresAt(center);
        int at=order(hits,qPrintable(kind),rcid);
        // 虚线或透明中心可能没有笔迹，从锚点附近实际像素查找该记录。
        for (int dy=-12;dy<=12 && at<0;++dy)
            for (int dx=-12;dx<=12 && at<0;++dx) {
                hits=map->featuresAt(center+QPoint(dx,dy));
                at=order(hits,qPrintable(kind),rcid);
            }
        QVERIFY2(at>=0,qPrintable(QString("Missing %1 #%2 near scene centre").arg(kind).arg(rcid)));
        QVERIFY(order(hits,"DEPARE",111)>at);
        const auto& feature = hits[at].feature;
        const auto original = frame(*map);
        const auto adjacent = pixel(*map, outside.x(), outside.y());
        const auto adjacentHits = map->featuresAt(adjacent);
        QVERIFY(order(adjacentHits, qPrintable(kind), rcid) < 0 && order(adjacentHits, "DEPARE", 111) >= 0);
        QCOMPARE(original.pixel(adjacent), water);

        if (rcid == 96 || rcid == 74) {
            QVERIFY(feature.attribute("VALSOU").empty());
            if (rcid == 96) {
                QVERIFY(feature.attribute("WATLEV") == "7");
                checkDashes(original, pixel(*map, 9.8766, 10.0102573), pixel(*map, 9.8832, 10.0102573));
            } else {
                QVERIFY(feature.attribute("CATOBS") == "10");
                // 问号细笔画在原生 GL 中会混合图集和水色，验证实际颜色沿该混合区间分布。
                int questionInk=0;
                for (int y=center.y()-16;y<=center.y()+16;++y)
                    for (int x=center.x()-16;x<=center.x()+16;++x) {
                        const auto c=original.pixel(x,y);
                        const double opacity=double(qGreen(water)-qGreen(c))/(qGreen(water)-qGreen(magenta));
                        if (opacity<.28 || opacity>1) continue;
                        const double red=qRed(water)+(qRed(magenta)-qRed(water))*opacity;
                        const double blue=qBlue(water)+(qBlue(magenta)-qBlue(water))*opacity;
                        if (std::abs(qRed(c)-red)<=2 && std::abs(qBlue(c)-blue)<=2) ++questionInk;
                    }
                QVERIFY(questionInk>2);
                QCOMPARE(original.pixel(pixel(*map, 9.86735, 10.00575)), water);
                checkDashes(original, pixel(*map, 9.8666, 10.0051167), pixel(*map, 9.8715, 10.0051167));
            }
        } else if (rcid == 114) {
            QVERIFY(feature.attribute("VALSOU") == "10" && feature.attribute("WATLEV") == "3");
            QVERIFY(ink(original, center, isolatedInk) > 10);
            contour->setValue(5);
            const auto ordinary = frame(*map);
            QCOMPARE(ink(ordinary, center, isolatedInk), 0);
            // DANGER51 的浅色半透明中心取自图集。安全水深只改变 SNDFRM02 数字。
            depth->setValue(9);
            const auto atNine = frame(*map);
            // 上游比较 10.01 米与安全水深，11 米才切换为浅水码位。
            depth->setValue(11);
            const auto changedDigits = frame(*map);
            // 在图集投影后的透明度掩膜中挑出有墨迹且不可能触及数字的像素，比较所有这些像素。
            const auto anchor = pixel(*map,9.8393611,10.0050249);
            const double dpi = ordinary.logicalDpiX(), ratio = ordinary.devicePixelRatioF();
            const auto* danger = enc::qt::hazardBitmap(enc::HazardGlyph::DANGER51,enc::ColorScheme::Day);
            QVERIFY(danger);
            const auto body = enc::qt::hazardBitmapBounds(danger->bounds96,dpi,ratio).translated(anchor);
            QRegion number;
            for (double threshold : {9.,10.,11.}) {
                for (const auto* digit : enc::qt::wreckSoundingGlyphs(10.,threshold,false,false,enc::ColorScheme::Day)) {
                    const auto box = enc::qt::hazardBitmapBounds(digit->bounds96,dpi,ratio).translated(anchor);
                    number += box.adjusted(-2,-2,2,2).toAlignedRect();
                }
            }
            int outsideDigits = 0, changedFromIsolated = 0;
            for (int y=qCeil(body.top()); y<body.bottom(); ++y) {
                for (int x=qCeil(body.left()); x<body.right(); ++x) {
                    const QPoint pt(x,y);
                    const int i = int((x+.5-body.x()) * danger->image.width()/body.width());
                    const int j = int((y+.5-body.y()) * danger->image.height()/body.height());
                    if (number.contains(pt) || !danger->image.rect().contains(i,j) || danger->image.pixelColor(i,j).alpha() < 100)
                        continue;
                    ++outsideDigits;
                    changedFromIsolated += ordinary.pixel(pt) != original.pixel(pt);
                    QCOMPARE(atNine.pixel(pt),ordinary.pixel(pt));
                    QCOMPARE(changedDigits.pixel(pt),ordinary.pixel(pt));
                }
            }
            QVERIFY(outsideDigits > 10 && changedFromIsolated > 0);
            QVERIFY(changedDigits.copy(number.boundingRect()) != ordinary.copy(number.boundingRect()));
            depth->setValue(10);
            contour->setValue(15);
            QCOMPARE(ink(frame(*map), center, isolatedInk), 0);
        } else {
            QCOMPARE(ink(original, center, magenta), 0);
            if (rcid == 89) {
                QVERIFY(feature.attribute("VALSOU") == "10" && feature.attribute("WATLEV") == "1");
                QVERIFY(ink(original, center, landMark, 8) > 2);
                depth->setValue(9);
                QCOMPARE(frame(*map).copy(QRect(center-QPoint(6,6),QSize(13,13))),
                         original.copy(QRect(center-QPoint(6,6),QSize(13,13))));
            } else {
                QVERIFY(feature.attribute("VALSOU").empty() && feature.attribute("WATLEV") == "2");
                QVERIFY(ink(original, center, landMark, 8) > 2);
            }
        }
        depth->setValue(10);
        contour->setValue(10);
        QCOMPARE(frame(*map), original);
        if (rcid == 89) {
            // 在同一张官方图、同一帧内同时看到 10 米等深线两侧的真实水深面。
            map->setView({9.844, 10.017}, 60000);
            const auto deepSide = pixel(*map, 9.8407, 10.0120608);
            const auto shallowSide = pixel(*map, 9.8400, 10.0240);
            QTRY_VERIFY_WITH_TIMEOUT(order(map->featuresAt(shallowSide), "DEPARE", 117) >= 0, 15000);
            QVERIFY(order(map->featuresAt(deepSide), "DEPARE", 111) >= 0);
            const auto both = frame(*map);
            QCOMPARE(both.pixel(shallowSide), shallow);
            QCOMPARE(both.pixel(deepSide), water);
        }
    }
};

QTEST_MAIN(ObstructionReferenceTest)
#include "obstruction_reference_test.moc"
