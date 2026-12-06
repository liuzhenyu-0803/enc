// 可重复验证逐单元安全等深线、测深码位、三种配色、比例尺及覆盖裁剪。
#include "../sdk/qt/day_portrayal.h"
#include <enc/day_chart.h>

#include <QImage>
#include <QPainter>
#include <QtTest>
#include <algorithm>

namespace {

const QColor noData(163, 180, 183);
const QRectF extent(-10, -8, 20, 16);

// 将固定的验收像素转回测试海图坐标，使线条中心能够精确落在像素中心。
enc::GeoPoint location(double x, double y) { return {(x - 80) / 8, (64 - y) / 8}; }

// 在指定像素行创建独立等深线，比例尺和质量可参与测试。
enc::DayFeature contour(double depth, double row, int quality = 0)
{
    enc::DayFeature feature;
    feature.object = enc::DayObject::DepthContour;
    feature.contourDepth = depth;
    feature.positionQuality = quality;
    feature.scaleMinimum = 10000;
    feature.lines.push_back({location(8, row), location(152, row)});
    return feature;
}

// 各场景共用固定地理范围与像素密度，可以独立传入覆盖孔洞。
QImage render(const enc::qt::DayPortrayal& portrayal, const enc::DepthDisplaySettings& settings,
              double scale = 0, std::size_t* submitted = nullptr, const QPainterPath& coverage = {},
              enc::ColorScheme scheme = enc::ColorScheme::Day)
{
    QImage image(160, 128, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    image.setDotsPerMeterX(3780);
    image.setDotsPerMeterY(3780);
    QPainter painter(&image);
    painter.translate(80, 64);
    painter.scale(8, 8);
    auto mask = coverage;
    if (mask.isEmpty())
        mask.addRect(extent);
    const auto count = portrayal.paint(painter, mask, extent, settings, scale, scheme);
    if (submitted)
        *submitted = count;
    painter.end();
    return image;
}

// 在无面底色的场景中统计指定区域的笔迹。
int inkPixels(const QImage& image, const QRect& box)
{
    int count = 0;
    for (int y = box.top(); y <= box.bottom(); ++y)
        for (int x = box.left(); x <= box.right(); ++x)
            count += image.pixelColor(x, y) != noData;
    return count;
}

// 构造锚定在中央像素的测深点及其共享质量属性。
enc::DayChart pointChart(double depth, enc::SoundingGroup group = {})
{
    group.points.push_back({location(80, 64), depth});
    enc::DayChart chart;
    chart.soundings.push_back(std::move(group));
    return chart;
}

// 单独输出一个测深符号，便于核对相对码位和修饰记号。
QImage pointImage(double depth, enc::SoundingGroup group = {})
{
    return render(enc::qt::DayPortrayal(pointChart(depth, std::move(group)), 0), {});
}

// 创建可定位到固定像素的矩形海图面。
enc::DayFeature areaBox(int left, int top, int right, int bottom)
{
    enc::DayFeature area;
    area.areas.push_back({{location(left, top), location(right, top),
                           location(right, bottom), location(left, bottom)}, {}});
    return area;
}

// 一张图同时显示五种水域底色、陆地、两类等深线、雷达岸线、测深数字和缺测图案。
enc::DayChart paletteChart()
{
    enc::DayChart chart;
    const int lower[] = {-2, 0, 5, 15, 35};
    for (int i = 0; i < 5; ++i) {
        auto area = areaBox(25 * i, 0, 25 * (i + 1), 128);
        area.depthMin = lower[i];
        area.depthMax = lower[i] + 1;
        chart.features.push_back(std::move(area));
    }
    auto land = areaBox(125, 0, 145, 128);
    land.object = enc::DayObject::LandArea;
    chart.features.push_back(std::move(land));
    chart.features.push_back(areaBox(70, 58, 150, 124));
    chart.features.push_back(contour(5, 35.5));
    chart.features.push_back(contour(20, 42.5));
    enc::DayFeature radar;
    radar.object = enc::DayObject::Coastline;
    radar.radarConspicuous = 1;
    radar.lines.push_back({location(8, 50.5), location(152, 50.5)});
    chart.features.push_back(std::move(radar));
    enc::SoundingGroup soundings;
    soundings.points = {{location(24.1, 70), 1}, {location(48.1, 70), 11}};
    chart.soundings.push_back(std::move(soundings));
    return chart;
}

} // namespace

// 从 SDK 实际提交的几何与图像检查绘制规则。
class DepthPortrayalTest : public QObject {
    Q_OBJECT
private slots:
    // 未测水域与实际零米分开，缺少一端和无效上下界保持原来的水域分带。
    void portableDepthAreaBounds()
    {
        enc::DayFeature feature;
        QVERIFY(enc::prepareDepthArea(feature).unsurveyed);
        feature.depthMax = 0;
        auto range = enc::prepareDepthArea(feature);
        QVERIFY(!range.unsurveyed);
        QCOMPARE(range.lower, -1.0);
        QCOMPARE(range.upper, 0.0);

        feature.depthMin = 5;
        for (const std::optional<double> upper : {std::optional<double>{}, std::optional<double>{4},
                                                  std::optional<double>{5}, std::optional<double>{10}}) {
            feature.depthMax = upper;
            range = enc::prepareDepthArea(feature);
            QVERIFY(!range.unsurveyed);
            QCOMPARE(range.lower, 5.0);
            QCOMPARE(range.upper, upper == 10 ? 10.0 : 5.01);
        }
    }

    // 相同的地理对象在任何后端都应选中同一填色、线宽与优先级。
    void portableDepthRules()
    {
        const std::vector<double> contours{5, 20};
        const auto selected = enc::selectSafetyContour(contours, 10);
        QVERIFY(selected && *selected == 20);
        const auto line = enc::depthContourStyle(enc::prepareDepthContour(contour(20, 32, 4)), 10, selected);
        QVERIFY(line.safety && line.lowAccuracy);
        QCOMPARE(line.color(), enc::ChartColor::DEPSC);
        QCOMPARE(line.width(), 2);
        QCOMPARE(line.priority(), 8);
        const auto water = enc::depthAreaStyle(10, 20, 10);
        QCOMPARE(water.color, enc::ChartColor::DEPMD);
        QVERIFY(water.priority < line.priority());
        QVERIFY(enc::showSeabedSafetyEdge(5, 20, 5, 10, selected));
        QVERIFY(!enc::showSeabedSafetyEdge(5, 20, 20, 10, selected));
    }

    // 固定阈值、几何、像素密度和相机，以对照色表的独立数值检查每种笔色。
    void colorsAtFixedViewport()
    {
        const enc::qt::DayPortrayal portrayal(paletteChart(), 0);
        const enc::DepthDisplaySettings settings{10, 10, true};
        const auto frame = [&](enc::ColorScheme scheme) {
            return render(portrayal, settings, 5000, nullptr, {}, scheme);
        };
        const auto day = frame(enc::ColorScheme::Day);
        const auto dusk = frame(enc::ColorScheme::Dusk);
        const auto night = frame(enc::ColorScheme::Night);
        // 各像素分别对应 OpenCPN 5.14.2 中 DAY_BRIGHT、DUSK、NIGHT 的 RGB。
        struct Probe { QPoint point; const char *day, *dusk, *night; };
        const Probe probes[] = {
            {{10, 12}, "#83b295", "#15251f", "#080b09"},  // DEPIT
            {{35, 12}, "#73b6ef", "#16232f", "#030413"},  // DEPVS
            {{60, 12}, "#98c5f2", "#151b21", "#030413"},  // DEPMS
            {{85, 12}, "#bad5e1", "#0c0e0f", "#070707"},  // DEPMD
            {{110,12}, "#d4eaee", "#070707", "#070707"},  // DEPDW
            {{135,12}, "#c9b97a", "#2c291b", "#0d0a08"},  // LANDA
            {{155,12}, "#a3b4b7", "#292e2e", "#070707"},  // NODTA 覆盖底色
            {{35, 35}, "#7d898c", "#292e2e", "#1f2223"},  // DEPCN
            {{35, 42}, "#525a5c", "#363c3d", "#252929"},  // DEPSC
            {{35, 50}, "#525a5c", "#363c3d", "#252929"},  // CSTLN
            {{35, 51}, "#d3a6e9", "#3a1439", "#341234"},  // CHMGF 雷达显著岸线铺底
            {{22, 70}, "#070707", "#474e4f", "#2b3030"},  // SNDG2
            {{46, 70}, "#7d898c", "#292e2e", "#1f2223"},  // SNDG1
            {{110,74}, "#a3b4b7", "#292e2e", "#070707"},  // NODTA 缺测面底色
            {{70, 75}, "#7d898c", "#363c3d", "#1f2223"},  // CHGRD 缺测面边框
            {{96, 96}, "#7d898c", "#363c3d", "#1f2223"}   // CHGRD 缺测面交错短横
        };
        for (const auto& probe : probes) {
            QCOMPARE(day.pixelColor(probe.point), QColor(probe.day));
            QCOMPARE(dusk.pixelColor(probe.point), QColor(probe.dusk));
            QCOMPARE(night.pixelColor(probe.point), QColor(probe.night));
        }
        QCOMPARE(frame(enc::ColorScheme::Day), day);
    }

    // 同一请求在两个单元可选中不同实线，超过本单元最大值则恢复普通线。
    void selectPerCell()
    {
        enc::DayChart chart;
        chart.features = {contour(20, 65.5), contour(5, 40.5), contour(20, 80.5)};
        auto empty = contour(10, 0);
        empty.lines.clear();
        chart.features.push_back(empty);
        const enc::qt::DayPortrayal first(chart, 0);
        QCOMPARE(first.effectiveSafetyContour(5).value(), 5.0);
        QCOMPARE(first.effectiveSafetyContour(10).value(), 20.0);
        QCOMPARE(first.effectiveSafetyContour(20).value(), 20.0);
        QVERIFY(!first.effectiveSafetyContour(30));
        chart.features.push_back(contour(12, 14.5));
        const enc::qt::DayPortrayal second(chart, 0);
        QCOMPARE(second.effectiveSafetyContour(10).value(), 12.0);
        enc::DepthDisplaySettings settings;
        settings.safetyContour = 10;
        const auto image = render(first, settings);
        QCOMPARE(image.pixelColor(60, 40), QColor(125, 137, 140));
        QCOMPARE(image.pixelColor(60, 65), QColor(82, 90, 92));
        QCOMPARE(image.pixelColor(60, 80), QColor(82, 90, 92));
        QVERIFY(image.pixelColor(60, 64) != noData);
        settings.safetyContour = 30;
        const auto ordinary = render(first, settings);
        QCOMPARE(ordinary.pixelColor(60, 65), QColor(125, 137, 140));
        QCOMPARE(ordinary.pixelColor(60, 64), noData);
    }

    // 验证低质量虚线及选中安全线的比例尺豁免。
    void contourQualityAndScale()
    {
        enc::DayChart chart;
        chart.features = {contour(5, 40.5, 4), contour(20, 80.5, 9)};
        enc::SoundingGroup sounding;
        sounding.scaleMinimum = 10000;
        sounding.points.push_back({location(80, 64), 7});
        chart.soundings.push_back(sounding);
        const enc::qt::DayPortrayal portrayal(chart, 0);
        enc::DepthDisplaySettings settings;
        settings.safetyContour = 10;
        std::size_t submitted = 0;
        const auto close = render(portrayal, settings, 10000, &submitted);
        QCOMPARE(submitted, std::size_t{3});
        for (int y : {40, 80}) {
            const auto ink = inkPixels(close, {25, y, 100, 1});
            QVERIFY(ink > 25 && ink < 99);
        }
        const auto far = render(portrayal, settings, 10001, &submitted);
        QCOMPARE(submitted, std::size_t{1});
        QCOMPARE(inkPixels(far, {25, 40, 100, 1}), 0);
        QVERIFY(inkPixels(far, {25, 80, 100, 1}) > 25);
        QCOMPARE(inkPixels(far, {65, 50, 30, 26}), 0);
    }

    // 原始线状水深区可在真实水深区间内描边；未知深度不能被当成零米实测值。
    void encodedDepthAreaLine()
    {
        enc::DayChart chart;
        auto boundary = contour(0, 40.5);
        boundary.contourDepth.reset();
        auto unknown = boundary;
        unknown.lines = {{location(8, 70.5), location(152, 70.5)}};
        boundary.depthMin = 7;
        boundary.depthMax = 12;
        chart.features = {boundary, unknown};
        const enc::qt::DayPortrayal portrayal(chart, 0);
        QVERIFY(!portrayal.effectiveSafetyContour(10));
        const auto inRange = render(portrayal, {10, 30, true});
        QCOMPARE(inRange.pixelColor(60, 40), QColor(82, 90, 92));
        const auto atZero = render(portrayal, {0, 30, true});
        QCOMPARE(atZero.pixelColor(60, 70), QColor(125, 137, 140));
        QCOMPARE(atZero.pixelColor(60, 40), QColor(125, 137, 140));
    }

    // 独立改变两个参数，观察面填充和测深颜色。
    void depthAreaAndSoundingSettings()
    {
        auto chart = pointChart(10);
        enc::DayFeature area;
        area.depthMin = 12;
        area.depthMax = 20;
        area.areas.push_back({{{-10,-8}, {10,-8}, {10,8}, {-10,8}}, {}});
        chart.features.push_back(area);
        const enc::qt::DayPortrayal portrayal(chart, 0);
        enc::DepthDisplaySettings settings{10, 10, true};
        const auto shallowInk = render(portrayal, settings);
        QCOMPARE(shallowInk.pixelColor(25, 25), QColor(186, 213, 225));
        settings.safetyDepth = 9;
        const auto deepInk = render(portrayal, settings);
        QCOMPARE(deepInk.pixelColor(25, 25), shallowInk.pixelColor(25, 25));
        int minShallow = 255, minDeep = 255;
        for (int x = 63; x <= 95; ++x)
            for (int y = 52; y <= 75; ++y) {
                minShallow = std::min(minShallow, shallowInk.pixelColor(x, y).red());
                minDeep = std::min(minDeep, deepInk.pixelColor(x, y).red());
            }
        QVERIFY(minShallow < 35);
        QVERIFY(minDeep >= 125 && minDeep < 145);
        settings.safetyContour = 15;
        settings.showSoundings = false;
        const auto higher = render(portrayal, settings);
        QCOMPARE(higher.pixelColor(25, 25), QColor(152, 197, 242));
        QCOMPARE(higher.pixelColor(76, 64), higher.pixelColor(25, 25));
    }

    // 检查下沉码位、整数深度、干出线、扫海括号及低质量圈。
    void digitsAndQuality()
    {
        const auto base = pointImage(1);
        QCOMPARE(inkPixels(base, {82, 63, 7, 12}), 0);
        QVERIFY(inkPixels(pointImage(1.2), {82, 64, 7, 10}) > 0);
        QCOMPARE(pointImage(31.9), pointImage(31));
        QVERIFY(pointImage(30.9) != pointImage(30));
        QCOMPARE(inkPixels(pointImage(99), {67, 59, 7, 12}), 0);
        QVERIFY(inkPixels(pointImage(100), {67, 59, 7, 12}) > 0);
        QVERIFY(inkPixels(pointImage(1000), {89, 59, 7, 12}) > 0);
        QVERIFY(inkPixels(pointImage(10000), {60, 59, 7, 12}) > 0);
        QCOMPARE(inkPixels(base, {72, 71, 11, 2}), 0);
        QVERIFY(inkPixels(pointImage(-1), {72, 71, 11, 2}) > 4);
        for (int value : {3, 4, 5, 8, 9}) {
            enc::SoundingGroup low;
            low.quality = {1, value};
            QVERIFY(inkPixels(pointImage(1, low), {64, 60, 4, 9}) > 0);
        }
        enc::SoundingGroup low;
        low.positionQuality = 4;
        const auto ring = pointImage(1, low);
        low.positionQuality = 0;
        low.status = {18};
        QCOMPARE(pointImage(1, low), ring);
        low.status = {1};
        low.quality = {1};
        QCOMPARE(pointImage(1, low), base);
        low.technique = {6};
        QVERIFY(inkPixels(pointImage(1, low), {67, 75, 25, 3}) > 10);
    }

    // 视口之外的锚点仍可贡献符号边缘，单元覆盖孔内不能留下像素。
    void soundingEntersViewportAndCoverageClips()
    {
        enc::DayChart chart;
        enc::SoundingGroup group;
        group.points = {{location(-3, 30), 1.2}, {location(80, 64), 9.5},
                        {location(-55, 30), 9.5}};
        chart.soundings.push_back(group);
        const enc::qt::DayPortrayal portrayal(chart, 0);
        QPainterPath coverage;
        coverage.addRect(extent);
        coverage.addRect(QRectF(-2, -2, 4, 4));
        std::size_t submitted = 0;
        const auto image = render(portrayal, {}, 0, &submitted, coverage);
        QCOMPARE(submitted, std::size_t{2});
        QVERIFY(inkPixels(image, {0, 30, 6, 11}) > 0);
        for (int y = 50; y <= 77; ++y)
            for (int x = 66; x <= 93; ++x)
                QCOMPARE(image.pixelColor(x, y).alpha(), 0);
        enc::DepthDisplaySettings hidden;
        hidden.showSoundings = false;
        render(portrayal, hidden, 0, &submitted);
        QCOMPARE(submitted, std::size_t{0});
    }
};

QTEST_MAIN(DepthPortrayalTest)
#include "depth_portrayal_test.moc"
