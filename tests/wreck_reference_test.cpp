// 使用真实交换集，在 Qt 视口中分别核对沉船笔迹、点选及航海员设置引起的变化。
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>
#include "../sdk/qt/day_portrayal.h"
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QPainter>
#include <QtTest>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {
using enc::qt::FeatureHit;
using enc::qt::MapView;
using Hits = std::vector<FeatureHit>;

constexpr enc::GeoPoint portWreck{-76.5779364, 39.2159234};
constexpr enc::GeoPoint dryWreck{9.8542193, 10.0117818};
constexpr enc::GeoPoint submerged{9.8469977, 10.0054839};
constexpr enc::GeoPoint areaInside{9.866, 10.013};
// ISODGR51 原图集内芯 alpha=115，在 AA5DBASE 的 10–30 米水色上产生此颜色。
constexpr QRgb dangerInk = qRgb(191, 148, 211), dryInk = qRgb(125, 137, 140);
constexpr QRgb brown = qRgb(177, 145, 57);
constexpr QRgb coastInk = qRgb(82, 90, 92);

// 地理控制点按实际相机投影成像素，避免把 DPI 或视口尺寸写死。
QPoint pixel(const MapView& map, enc::GeoPoint geo)
{
    const auto view = map.viewport();
    return {qRound((geo.lon - view.bounds.left()) * view.pixelsPerDegree),
            qRound((-geo.lat - view.bounds.top()) * view.pixelsPerDegree)};
}

// 从正常控件入口抓取最终合成的图像。
QImage frame(MapView& map)
{
    QImage result(map.size(), QImage::Format_RGB32);
    map.render(&result);
    return result;
}

// 核对局部色墨面积，并为抗锯齿边界预留指定的单通道容差。
int countInk(const QImage& image, QPoint center, int radius, QRgb expected, int tolerance = 4)
{
    int count = 0;
    const auto box = QRect(center, QSize(1, 1)).adjusted(-radius, -radius, radius, radius).intersected(image.rect());
    for (int y = box.top(); y <= box.bottom(); ++y) {
        for (int x = box.left(); x <= box.right(); ++x) {
            const auto actual = image.pixel(x, y);
            if (std::abs(qRed(actual) - qRed(expected)) <= tolerance &&
                std::abs(qGreen(actual) - qGreen(expected)) <= tolerance &&
                std::abs(qBlue(actual) - qBlue(expected)) <= tolerance)
                ++count;
        }
    }
    return count;
}

// 同一位置可能叠有水深、岸线、危险物，按对象类别和 RCID 定位返回顺序。
int order(const Hits& hits, std::string_view kind, int rcid)
{
    const auto found = std::find_if(hits.begin(), hits.end(), [&](const auto& item) {
        return item.feature.objectClass == kind && item.feature.recordId == rcid;
    });
    return found == hits.end() ? -1 : static_cast<int>(found - hits.begin());
}

// 背景对照只移除要核验的沉船，保留邻近危险物及其同组标注。
void removeWreck(enc::DayChart& chart, int rcid)
{
    chart.wrecks.erase(std::remove_if(chart.wrecks.begin(), chart.wrecks.end(), [&](const auto& wreck) {
        return chart.objects[wreck.objectIndex].recordId == rcid;
    }), chart.wrecks.end());
}

// 直接用 5.14.2 发布图集的像素框和定位点重建该处条件指令的输出。
void checkWreckAtlas(const QImage& image, const QImage& background, QPoint anchor, double dpi,
                     bool filled, int rcid)
{
    const QDir directory(qEnvironmentVariable("ENC_S52_DATA_DIR", QStringLiteral(ENC_S52_TEST_DATA_DIR)));
    const auto atlas = QImage(directory.filePath("rastersymbols-day.png")).convertToFormat(QImage::Format_RGBA8888);
    QVERIFY2(!atlas.isNull(), qPrintable(directory.absolutePath()));
    const double ratio = image.devicePixelRatioF();
    const double scale = dpi * ratio / 96.;
    QImage expected = background.copy();
    QPainter painter(&expected);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const auto draw = [&](QRect source, QPoint pivot) {
        // RenderRasterSymbol 将定位点及宽高分别截为物理整像素，Qt 画布随后使用逻辑坐标。
        const QPointF offset(int(pivot.x()*scale)/ratio,int(pivot.y()*scale)/ratio);
        const QSizeF size(int(source.width()*scale)/ratio,int(source.height()*scale)/ratio);
        const QRectF target(QPointF(anchor) - offset, size);
        // 在整幅已发布图集上取样，图块外的邻接纹素也会参与边缘插值。裁剪只限制目标笔迹。
        const auto sx = size.width()/source.width(), sy = size.height()/source.height();
        const QRectF atlasTarget(target.x()-source.x()*sx,target.y()-source.y()*sy,
                                 atlas.width()*sx,atlas.height()*sy);
        painter.save();
        painter.setClipRect(target,Qt::IntersectClip);
        painter.drawImage(atlasTarget,atlas);
        painter.restore();
        return target.toAlignedRect();
    };
    const auto box = draw({filled ? 443 : 482, 415, 29, 21}, {16, 10});
    if (rcid == 352) {
        draw({496,454,6,10}, {5,4});     // SOUNDS13，整数 3。
        draw({1098,454,4,10}, {-2,0});   // SOUNDS51，小数 1。
    } else {
        QCOMPARE(rcid, 113);
        draw({1022,415,4,10}, {11,4});   // SOUNDG21，十位 1。
        draw({848,415,6,10}, {5,4});     // SOUNDG10，个位 0。
    }
    painter.end();

    // 真图可能在沉船上叠画更高优先级的等深线。只核对删去该沉船后为均匀水色的像素。
    QHash<QRgb,int> histogram;
    for (int y = box.top(); y <= box.bottom(); ++y)
        for (int x = box.left(); x <= box.right(); ++x)
            ++histogram[background.pixel(x,y)];
    const auto water = std::max_element(histogram.constBegin(), histogram.constEnd()).key();
    int ink = 0, clear = 0, darkInk = 0;
    for (int y = box.top(); y <= box.bottom(); ++y) {
        for (int x = box.left(); x <= box.right(); ++x) {
            if (background.pixel(x,y) != water) continue;
            const auto color = expected.pixel(x,y);
            if (color == water) ++clear; else ++ink;
            if (qGray(color) <= 100 && qGray(water) - qGray(color) > 60) ++darkInk;
            const auto actual = image.pixel(x,y);
            const int delta = std::max({std::abs(qRed(actual) - qRed(color)),
                                        std::abs(qGreen(actual) - qGreen(color)),
                                        std::abs(qBlue(actual) - qBlue(color))});
            QVERIFY2(delta <= 2, qPrintable(QStringLiteral("WRECKS #%1 at (%2,%3), RGB %4 expected %5")
                .arg(rcid).arg(x - anchor.x()).arg(y - anchor.y())
                .arg(QColor(actual).name(), QColor(color).name())));
        }
    }
    QVERIFY2(ink >= 25 && clear >= 12, "Expected visible source ink and transparent water in this view");
    if (rcid == 352)
        QVERIFY2(darkInk > 6, "Expected dark atlas marks over the actual port chart background");
}

// 固定局部投影，仅改变传给 SDK 的显示比例，隔离 SCAMIN 条件与附近其他图元。
void checkScaleLimit(const enc::DayChart& chart)
{
    enc::qt::DayPortrayal portrayal(chart, submerged.lon);
    const QRectF view(submerged.lon - .002, -submerged.lat - .002, .004, .004);
    const QPoint center(64, 64);
    QPainterPath mask;
    mask.addRect(view);
    QTransform transform;
    transform.scale(32000, 32000);
    transform.translate(-view.left(), -view.top());
    const auto draw = [&](const enc::DepthDisplaySettings& settings, double scale) {
        QImage image(128, 128, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.setWorldTransform(transform);
        portrayal.paint(painter, mask, view, settings, scale);
        painter.end();
        return image;
    };
    const auto picked = [&](const enc::DepthDisplaySettings& settings, double scale) {
        return order(portrayal.hitTest(center, transform, mask, view, settings, scale, 96),
                     "WRECKS", 113) >= 0;
    };
    const enc::DepthDisplaySettings ordinary{5, 10, false}, isolated{10, 10, false};
    QVERIFY(picked(ordinary, 200000));
    const auto before = draw(ordinary, 200000);
    QVERIFY(!picked(ordinary, 200001));
    const auto after = draw(ordinary, 200001);
    QVERIFY(before.copy(QRect(50,52,28,24)) != after.copy(QRect(50,52,28,24)));
    QVERIFY(picked(isolated, 200000));
    QVERIFY(countInk(draw(isolated, 200000), center, 12, dangerInk, 12) >= 5);
    QVERIFY(!picked(isolated, 200001));
    QCOMPARE(countInk(draw(isolated, 200001), center, 12, dangerInk, 12), 0);
}

// 加载清单、版本链及实际可绘制几何；测试针对单一参考单元，防止误用同名数据。
void openMap(const QString& dir, const char* id, int edition, int update, enc::DayChart& chart, MapView& map)
{
    const auto catalog = enc::readCatalog(std::filesystem::u8path(dir.toUtf8().toStdString()));
    QCOMPARE(catalog.cells.size(), std::size_t(1));
    const auto& cell = catalog.cells.front();
    QVERIFY(cell.id == id);
    QCOMPARE(cell.edition, edition);
    QCOMPARE(cell.update, update);
    chart = enc::readDayChart(cell);
    QVERIFY2(chart.error.empty(), chart.error.c_str());
    map.resize(640, 480);
    map.setCatalog(&catalog);
    map.setDayChart(0, &chart);
    map.setDepthDisplaySettings({10, 10, false});
}
}

// 检查任务 08.1 的四个真实源对象，并用一条明示的合成岸线验证条件优先级。
class WreckReferenceTest final : public QObject {
    Q_OBJECT
private slots:
    // 港图原场景中只移除沉船作对照，剩余测深和等深线不能使断言误通过。
    void baltimore()
    {
        enc::DayChart chart;
        MapView map;
        openMap(QStringLiteral(ENC_UPDATE_FIXTURE_DIR), "US5BALBA", 6, 3, chart, map);
        QVERIFY(!QTest::currentTestFailed());
        map.setView(portWreck, 12000);
        map.setDepthDisplaySettings({10, 10, true});
        const auto at = pixel(map, portWreck);
        const auto hits = map.featuresAt(at);
        const auto target = order(hits, "WRECKS", 352);
        QVERIFY(target >= 0 && order(hits, "DEPARE", 373) > target);
        const auto& info = hits[target].feature;
        QVERIFY(hits[target].cellId == "US5BALBA" && info.attribute("WATLEV") == "3");
        QVERIFY(info.attribute("VALSOU") == "3.1" && info.attribute("QUASOU") == "6");
        const auto complete = frame(map);
        QCOMPARE(countInk(complete, at, 15, dangerInk), 0);
        // 关闭独立 SOUNDG 图层应保留带最浅水深的沉船符号。
        map.setDepthDisplaySettings({10, 10, false});
        QVERIFY(order(map.featuresAt(at), "WRECKS", 352) >= 0);
        enc::DepthDisplaySettings settings{10, 10, false};
        settings.textGroups = {21};
        map.setDepthDisplaySettings(settings);
        const auto withLabel = frame(map);
        settings.textGroups.clear();
        map.setDepthDisplaySettings(settings);
        const auto wreckOnly = frame(map);
        const auto factor = map.logicalDpiX() / 96.;
        // 组 21 的 Wk 位于标深右方，单独关掉文字后仍应能点到沉船、看见标深。
        const QRect label(at + QPoint(qRound(15 * factor), -qRound(24 * factor)),
                          QSize(qRound(64 * factor), qRound(40 * factor)));
        QVERIFY(order(map.featuresAt(at), "WRECKS", 352) >= 0);
        // 只在内存副本中去掉 0.1 米，小数位的下降笔迹必须随之消失，其余符号保留。
        auto altered = chart;
        auto wreck = std::find_if(altered.wrecks.begin(), altered.wrecks.end(), [&](const auto& w) {
            return altered.objects[w.objectIndex].recordId == 352;
        });
        QVERIFY(wreck != altered.wrecks.end());
        wreck->depth = 3.0;
        map.setDayChart(0, &altered);
        const auto integer = frame(map);
        const QRect decimal(at + QPoint(qRound(2 * factor), qRound(1 * factor)),
                            QSize(int(std::ceil(6 * factor)), int(std::ceil(10 * factor))));
        QVERIFY(wreckOnly.copy(decimal) != integer.copy(decimal));
        removeWreck(chart, 352);
        map.setDayChart(0, &chart);
        const auto background = frame(map);
        checkWreckAtlas(wreckOnly, background, at, map.logicalDpiX(), true, 352);
        QVERIFY(!QTest::currentTestFailed());
        settings.textGroups = {21};
        map.setDepthDisplaySettings(settings);
        const auto backgroundWithLabel = frame(map);
        int labelInk = 0;
        for (int y = label.top(); y <= label.bottom(); ++y)
            for (int x = label.left(); x <= label.right(); ++x) {
                const auto marked = withLabel.pixel(x,y);
                if (qGray(marked) < 100 && qGray(wreckOnly.pixel(x,y)) > qGray(marked) + 35 &&
                    backgroundWithLabel.pixel(x,y) == background.pixel(x,y))
                    ++labelInk;
            }
        QVERIFY2(labelInk > 5, "Missing text group 21 ink for WRECKS #352");
        QVERIFY(order(map.featuresAt(at), "WRECKS", 352) < 0);
    }

    // 在 IHO 的同一水深面比较三种几何，在不重新读取数据时验证两项安全设置。
    void displayBase()
    {
        const QDir root(qEnvironmentVariable("ENC_S64_DISPLAY_DIR", QStringLiteral(ENC_S64_DEFAULT_DIR)));
        const auto dir = root.filePath("Base/ENC_ROOT");
        if (!QFileInfo::exists(QDir(dir).filePath("AA5DBASE.000")) &&
            !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") != 1)
            QSKIP("Set ENC_S64_DISPLAY_DIR to the S-64 3.1 ENC Display directory.");
        enc::DayChart chart;
        MapView map;
        openMap(dir, "AA5DBASE", 1, 0, chart, map);
        QVERIFY(!QTest::currentTestFailed());
        map.setView(dryWreck, 60000);
        auto at = pixel(map, dryWreck);
        const auto dryHits = map.featuresAt(at);
        const int dry = order(dryHits, "WRECKS", 112);
        QVERIFY(dry >= 0 && order(dryHits, "DEPARE", 111) > dry);
        QVERIFY(dryHits[dry].feature.attribute("WATLEV") == "2" &&
                dryHits[dry].feature.attribute("VALSOU").empty());
        const auto exposed = frame(map);
        QVERIFY(countInk(exposed, at, 15, dryInk, 12) >= 4);
        QCOMPARE(countInk(exposed, at, 15, dangerInk), 0);

        map.setView(areaInside, 12000);
        at = pixel(map, areaInside);
        const auto area = frame(map);
        const auto areaHits = map.featuresAt(at);
        const int filled = order(areaHits, "WRECKS", 77);
        QVERIFY(filled >= 0 && order(areaHits, "DEPARE", 111) > filled);
        QVERIFY(areaHits[filled].feature.attribute("CATWRK") == "2");
        QCOMPARE(area.pixel(at), brown);
        // 从原始多边形南侧边的两个端点取三个插值位置，逐处验证实线及附近面外对照。
        for (const double t : {0.2, 0.5, 0.8}) {
            const auto boundary = pixel(map, {9.8611841 + t * (9.8713146 - 9.8611841),
                                              10.0116422 + t * (10.0115027 - 10.0116422)});
            QVERIFY(countInk(area, boundary, 2, coastInk, 45) > 0);
        }
        const auto outside = pixel(map, {9.866, 10.0108});
        QVERIFY(area.pixel(outside) != brown);
        QVERIFY(order(map.featuresAt(outside), "WRECKS", 77) < 0);

        map.setView(submerged, 60000);
        at = pixel(map, submerged);
        const auto underwater = map.featuresAt(at);
        const int wreck = order(underwater, "WRECKS", 113);
        QVERIFY(wreck >= 0 && order(underwater, "DEPARE", 111) > wreck);
        QVERIFY(underwater[wreck].feature.attribute("VALSOU") == "10");
        const auto isolated = frame(map);
        QVERIFY(countInk(isolated, at, 12, dangerInk, 12) >= 5);
        // 5 米、10 米都选择图中的 10 米线；只有请求 10 米时同时满足两侧等号。
        const auto selected = map.frameSafetyContours();
        QVERIFY(selected.size() == 1 && selected[0].second == 10.);
        // 独立图集对照仅含圈和数字；文字组 21 的 Wk 墨迹在港图单独检验。
        enc::DepthDisplaySettings atlasSettings{5, 10, false};
        atlasSettings.textGroups.clear();
        map.setDepthDisplaySettings(atlasSettings);
        QVERIFY(map.frameSafetyContours() == selected);
        const auto deepSymbol = frame(map);
        QCOMPARE(countInk(deepSymbol, at, 15, dangerInk), 0);
        // VALSOU=10 高于请求的 5 米安全等深线，普通符号的左半部须透出水域。
        auto noWreck = chart;
        removeWreck(noWreck, 113);
        map.setDayChart(0, &noWreck);
        checkWreckAtlas(deepSymbol, frame(map), at, map.logicalDpiX(), false, 113);
        QVERIFY(!QTest::currentTestFailed());
        map.setDayChart(0, &chart);
        atlasSettings.safetyDepth = 9;
        map.setDepthDisplaySettings(atlasSettings);
        const auto deeperSymbol = frame(map);
        map.setDayChart(0, &noWreck);
        checkWreckAtlas(deeperSymbol, frame(map), at, map.logicalDpiX(), false, 113);
        QVERIFY(!QTest::currentTestFailed());
        map.setDayChart(0, &chart);
        atlasSettings.safetyContour = 15;
        atlasSettings.safetyDepth = 10;
        map.setDepthDisplaySettings(atlasSettings);
        const auto shallowSymbol = frame(map);
        QCOMPARE(countInk(shallowSymbol, at, 15, dangerInk), 0);
        map.setDayChart(0, &noWreck);
        checkWreckAtlas(shallowSymbol, frame(map), at, map.logicalDpiX(), true, 113);
        QVERIFY(!QTest::currentTestFailed());
        map.setDayChart(0, &chart);
        map.setDepthDisplaySettings({10, 10, false});
        QCOMPARE(frame(map), isolated);
        checkScaleLimit(chart);
        QVERIFY(!QTest::currentTestFailed());

        // 栅格视图中的 7 级试验岸线在 4 级危险点上方，两组安全设置都使用该顺序。
        enc::DayFeature cross;
        cross.object = enc::DayObject::Coastline;
        cross.lines = {{{submerged.lon - 0.015, submerged.lat}, {submerged.lon + 0.015, submerged.lat}}};
        cross.objectIndex = static_cast<int>(chart.objects.size());
        chart.objects.push_back({"COALNE", "priority control", 0, {}});
        chart.features.push_back(std::move(cross));
        map.setDayChart(0, &chart);
        const auto raised = map.featuresAt(at);
        QVERIFY(order(raised, "COALNE", 0) >= 0 && order(raised, "COALNE", 0) < order(raised, "WRECKS", 113));
        map.setDepthDisplaySettings({5, 10, false});
        const auto ordinary = map.featuresAt(at);
        QVERIFY(order(ordinary, "COALNE", 0) >= 0 && order(ordinary, "COALNE", 0) < order(ordinary, "WRECKS", 113));
    }
};

QTEST_MAIN(WreckReferenceTest)
#include "wreck_reference_test.moc"
