// 用独立的 DAY_BRIGHT 参考像素验证真实 S-57 单元的首组 S-52 绘制。
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>

namespace {

// 固定绘图目标为 800 × 600 个逻辑像素，使真值与显示器缩放比例无关。
QImage renderDay(enc::qt::MapView& view, const enc::Catalog& catalog, const enc::DayChart& chart)
{
    view.resize(800, 600);
    view.setCatalog(&catalog);
    view.focusCell(0);
    // 复现任务 02 的四档水色，独立于 Demo 当前的 30 米默认值。
    auto settings = view.depthDisplaySettings();
    settings.safetyContour = 10;
    settings.showSoundings = false;
    view.setDepthDisplaySettings(settings);
    view.setDayChart(0, &chart);
    QImage image(view.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    view.render(&image);
    return image;
}

// 在抗锯齿线的相邻像素内查找足够接近线色的像素，各通道允许少量背景混合。
bool hasStroke(const QImage& image, QPoint point, const QColor& stroke, int radius, int tolerance)
{
    const QRect sample = QRect(point - QPoint(radius, radius), point + QPoint(radius, radius)).intersected(image.rect());
    for (int y = sample.top(); y <= sample.bottom(); ++y) {
        for (int x = sample.left(); x <= sample.right(); ++x) {
            const auto pixel = image.pixelColor(x, y);
            if (std::abs(pixel.red() - stroke.red()) <= tolerance &&
                std::abs(pixel.green() - stroke.green()) <= tolerance &&
                std::abs(pixel.blue() - stroke.blue()) <= tolerance)
                return true;
        }
    }
    return false;
}

// 一像素岸线在亚像素位置会与背景混色。由已知色反算覆盖率，再核对各通道残差。
bool hasAntialiasedCoast(const QImage& day, const QImage& background, QPoint point)
{
    const int expected[3] = {82, 90, 92};
    for (int y = point.y() - 2; y <= point.y() + 2; ++y) {
        for (int x = point.x() - 2; x <= point.x() + 2; ++x) {
            const auto before = background.pixelColor(x, y);
            const auto after = day.pixelColor(x, y);
            const int base[3] = {before.red(), before.green(), before.blue()};
            const int actual[3] = {after.red(), after.green(), after.blue()};
            double dot = 0, norm = 0;
            for (int c = 0; c < 3; ++c) {
                const int delta = expected[c] - base[c];
                dot += delta * (actual[c] - base[c]);
                norm += delta * delta;
            }
            if (norm == 0)
                continue;
            const double alpha = dot / norm;
            if (alpha < 0.35 || alpha > 1.02)
                continue;
            bool matches = true;
            for (int c = 0; c < 3; ++c) {
                const double blended = base[c] + alpha * (expected[c] - base[c]);
                matches &= std::abs(actual[c] - blended) <= 3.0;
            }
            if (matches)
                return true;
        }
    }
    return false;
}

// 用独立指定的经纬度构造测试用矩形面。
enc::Polygon rectangle(double west, double east, double south, double north)
{
    return {{{west, south}, {east, south}, {east, north}, {west, north}, {west, south}}, {}};
}

// 为同一场景创建具有独立属性的水深面。
enc::DayFeature depth(double west, double east, double lower, double upper)
{
    enc::DayFeature result{};
    result.object = enc::DayObject::DepthArea;
    result.areas.push_back(rectangle(west, east, 0, 8));
    result.depthMin = lower;
    result.depthMax = upper;
    return result;
}

// 测试单元范围 [0,10]×[0,8]，四边留白 10%，每度 67.5 个像素。
QPoint syntheticPixel(double lon, double lat)
{
    return {static_cast<int>(400 + (lon - 5) * 67.5), static_cast<int>(300 - (lat - 4) * 67.5)};
}

} // namespace

// 规则测试可单独运行；真实单元校验使用外部提供的 ENC 样本。
class DayChartTest final : public QObject {
    Q_OBJECT

private slots:
    // 反转图层输入顺序，覆盖阈值、孔洞、图层叠放以及单元覆盖裁剪。
    void dayColoursAndDrawingOrder()
    {
        enc::Catalog catalog;
        enc::Cell cell{};
        cell.id = "DAY";
        cell.scale = 20000;
        cell.coverage.push_back(rectangle(0, 10, 0, 8));
        cell.exclusions.push_back(rectangle(8.6, 9.4, 5.6, 6.4));
        catalog.cells.push_back(cell);

        enc::DayChart chart;
        enc::DayFeature coast{};
        coast.object = enc::DayObject::Coastline;
        const double coastY = 4.0 - 0.5 / 67.5;
        coast.lines.push_back({{1, coastY}, {9, coastY}});
        chart.features.push_back(coast);

        enc::DayFeature land{};
        land.object = enc::DayObject::LandArea;
        auto mainland = rectangle(3.5, 6.5, 3, 6);
        mainland.holes.push_back(rectangle(4.5, 5.5, 4.6, 5.4).outer);
        land.areas.push_back(mainland);
        chart.features.push_back(land);
        chart.features.push_back(depth(0, 2, -2, 0));
        chart.features.push_back(depth(2, 4, 0, 2));
        chart.features.push_back(depth(4, 6, 2, 10));
        chart.features.push_back(depth(6, 8, 10, 30));
        chart.features.push_back(depth(8, 10, 30, 200));

        enc::qt::MapView view;
        const auto actual = renderDay(view, catalog, chart);
        QCOMPARE(actual.pixelColor(syntheticPixel(1, 1)), QColor(131, 178, 149));
        QCOMPARE(actual.pixelColor(syntheticPixel(3, 1)), QColor(115, 182, 239));
        QCOMPARE(actual.pixelColor(syntheticPixel(5, 1)), QColor(152, 197, 242));
        QCOMPARE(actual.pixelColor(syntheticPixel(7, 1)), QColor(186, 213, 225));
        QCOMPARE(actual.pixelColor(syntheticPixel(9, 1)), QColor(212, 234, 238));
        QCOMPARE(actual.pixelColor(syntheticPixel(4, 5)), QColor(201, 185, 122));
        QCOMPARE(actual.pixelColor(syntheticPixel(5, 5)), QColor(152, 197, 242));
        QVERIFY(hasStroke(actual, syntheticPixel(5, coastY), QColor(82, 90, 92), 2, 18));

        // 详图的覆盖孔使用 NODTA 和 NODATA03，且不能命中下方水深面。
        const auto hole = syntheticPixel(9, 6);
        QCOMPARE(actual.pixelColor(hole), QColor(163,180,183));
        QVERIFY(view.featuresAt(hole).empty());
        int hatch = 0;
        for (int y = -15; y <= 15; ++y)
            for (int x = -15; x <= 15; ++x) {
                const auto color = actual.pixelColor(hole + QPoint(x,y));
                if (color.red() < 158 && color.red() >= 125 && color.green() < 180) ++hatch;
            }
        QVERIFY(hatch > 0);
        view.setDayChart(-1, nullptr);
        QImage overview(view.size(), QImage::Format_ARGB32_Premultiplied);
        overview.fill(Qt::transparent);
        view.render(&overview);
        QVERIFY(actual.pixelColor(hole) != overview.pixelColor(hole));
    }

    // 岸线类别优先于缺省条件规则，雷达显著岸线有双色轮廓，低定位精度使用重复符号。
    void coastlineStylesAndUnknownDepth()
    {
        enc::Catalog catalog;
        enc::Cell cell{};
        cell.scale = 20000;
        cell.coverage.push_back(rectangle(0, 10, 0, 8));
        catalog.cells.push_back(cell);

        enc::DayChart chart;
        auto water = depth(0, 10, 30, 100);
        chart.features.push_back(water);
        enc::DayFeature unknown{};
        unknown.object = enc::DayObject::DepthArea;
        unknown.areas.push_back(rectangle(7.5, 9.5, 0.3, 1.7));
        chart.features.push_back(unknown);
        const auto lineAt = [](double y, int category, int radar, int quality) {
            enc::DayFeature line{};
            line.object = enc::DayObject::Coastline;
            line.coastCategory = category;
            line.radarConspicuous = radar;
            line.positionQuality = quality;
            const double lat = y - 0.5 / 67.5;
            line.lines.push_back({{1, lat}, {9, lat}});
            return line;
        };
        chart.features.push_back(lineAt(6, 8, 1, 4));
        chart.features.push_back(lineAt(4, 0, 1, 0));
        chart.features.push_back(lineAt(2, 0, 0, 4));
        enc::qt::MapView view;
        const auto image = renderDay(view, catalog, chart);
        const QColor coast(82, 90, 92), radar(211, 166, 233), deep(212, 234, 238);
        int coastPixels = 0, gapPixels = 0, symbolPixels = 0;
        for (int x = 200; x < 600; ++x) {
            const int y = syntheticPixel(5, 6).y();
            const auto dashed = image.pixelColor(x, y);
            coastPixels += dashed == coast;
            gapPixels += dashed == deep;
            for (int dy = -5; dy <= 5; ++dy) {
                if (std::abs(dy) >= 2 && image.pixelColor(x, syntheticPixel(5, 2).y() + dy) != deep)
                    ++symbolPixels;
            }
        }
        QVERIFY(coastPixels > 50 && gapPixels > 50);
        QVERIFY(symbolPixels > 20);
        QVERIFY(hasStroke(image, syntheticPixel(5, 4), coast, 1, 15));
        QVERIFY(hasStroke(image, syntheticPixel(5, 4), radar, 2, 15));

        // PRTSUR01 在 NODTA 底色之上布置 CHGRD 短横。
        int noDataPixels = 0, patternedPixels = 0;
        for (int y = syntheticPixel(8, 1.6).y(); y < syntheticPixel(8, 0.4).y(); ++y) {
            for (int x = syntheticPixel(7.6, 1).x(); x < syntheticPixel(9.4, 1).x(); ++x) {
                const auto pixel = image.pixelColor(x, y);
                noDataPixels += pixel == QColor(163, 180, 183);
                patternedPixels += pixel == QColor(125, 137, 140);
            }
        }
        QVERIFY(noDataPixels > 100 && patternedPixels > 5);
    }

    // 文件指纹锁定版次32更新0；控制点直接从独立导出的地理几何计算。
    void realChartReferencePixels()
    {
        const QString directory = qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY");
        if (directory.isEmpty())
            QSKIP("Set ENC_TEST_CELL_DIRECTORY to run the US3WA03M reference.");
        const QString name = QStringLiteral("US3WA03M.000");
        QFile source(QDir(directory).filePath(name));
        if (!source.exists())
            QSKIP("Reference US3WA03M.000 is unavailable in the supplied directory.");
        QVERIFY(source.open(QIODevice::ReadOnly));
        if (QCryptographicHash::hash(source.readAll(), QCryptographicHash::Sha256).toHex() !=
            "b46d137000be5bf9f7c468a4534a7d9e28066b3b4b23b3a48bad8524101d69e1")
            QSKIP("This reference is for edition 32, update 0.");
        source.close();

        // 隔离基础文件，避免样本目录中后来加入的更新改变已知地理控制点。
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto single = QDir(scratch.path()).filePath(name);
        QVERIFY(source.copy(single));
        const auto catalog = enc::readCatalog(std::filesystem::u8path(scratch.path().toUtf8().toStdString()));
        QVERIFY(catalog.errors.empty());
        QCOMPARE(catalog.cells.size(), std::size_t{1});
        auto chart = enc::readDayChart(catalog.cells.front().sourcePath);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        // 原有参考图仅包含岸线、陆地和水深面；水深标注和航标叠加分别有独立验收。
        chart.navPoints.clear();
        chart.lookupFeatures.clear();
        chart.seabedEdges.clear();
        chart.features.erase(std::remove_if(chart.features.begin(), chart.features.end(), [](const auto& feature) {
            return feature.object == enc::DayObject::DepthContour;
        }), chart.features.end());
        enc::qt::MapView view;
        const auto frame = renderDay(view, catalog, chart);
        const QString preview = qEnvironmentVariable("ENC_DAY_PREVIEW_PATH");
        if (!preview.isEmpty())
            QVERIFY2(frame.save(preview, "PNG"), qPrintable(preview));

        // RCID 和每个像素中心的经纬度见 day-portrayal.md；此处直接核对画面。
        QCOMPARE(frame.pixelColor(676, 220), QColor(131, 178, 149));
        QCOMPARE(frame.pixelColor(711, 269), QColor(115, 182, 239));
        QCOMPARE(frame.pixelColor(648, 232), QColor(152, 197, 242));
        QCOMPARE(frame.pixelColor(638, 303), QColor(186, 213, 225));
        QCOMPARE(frame.pixelColor(172, 273), QColor(212, 234, 238));
        QCOMPARE(frame.pixelColor(734, 332), QColor(201, 185, 122));
        auto background = chart;
        auto& features = background.features;
        features.erase(std::remove_if(features.begin(), features.end(), [](const enc::DayFeature& f) {
            return f.object == enc::DayObject::Coastline;
        }), features.end());
        const auto fills = renderDay(view, catalog, background);
        QVERIFY(hasAntialiasedCoast(frame, fills, {722, 310}));
        QVERIFY(hasAntialiasedCoast(frame, fills, {689, 260}));
        QVERIFY(hasAntialiasedCoast(frame, fills, {736, 251}));
    }
};

QTEST_MAIN(DayChartTest)
#include "day_chart_test.moc"
