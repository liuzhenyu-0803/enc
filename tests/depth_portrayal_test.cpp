// 可重复验证逐单元安全等深线、日间测深码位、比例尺及覆盖裁剪。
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
              double scale = 0, std::size_t* submitted = nullptr, const QPainterPath& coverage = {})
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
    const auto count = portrayal.paint(painter, mask, extent, settings, scale);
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

} // namespace

// 从 SDK 实际提交的几何与图像检查绘制规则。
class DepthPortrayalTest : public QObject {
    Q_OBJECT
private slots:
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
