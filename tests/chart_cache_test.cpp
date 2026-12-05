// 核对按版本复用、预算淘汰与日间图元的二维视口查询。
#include <enc/day_chart.h>
#include <enc/qt/chart_cache.h>
#include "../sdk/qt/day_portrayal.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest>

namespace {

// 在不同路径下放置相同单元，用已知等大小的真实文件验证缓存次序。
class Copies {
public:
    // 工作目录由 Qt 在用例结束时回收。
    QTemporaryDir workspace;

    // 复制某一期原始文件；子目录模拟不同目录下独立的单元来源。
    bool add(const QString& folder, const QString& extension) const
    {
        const QDir target(workspace.filePath(folder));
        const QString name = "US5BALBA." + extension;
        return target.mkpath(".") && QFile::copy(QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath(name),
                                                 target.filePath(name));
    }

    // 通过正式的 SDK 扫描入口取得当前版本和内容指纹。
    enc::Cell scan(const QString& folder) const
    {
        const auto path = std::filesystem::u8path(workspace.filePath(folder).toUtf8().toStdString());
        const auto catalog = enc::readCatalog(path);
        return catalog.cells.size() == 1 ? catalog.cells.front() : enc::Cell{};
    }
};

// 为直线添加一个独立岸线对象，保留水平线或垂直线的零宽/零高包围盒。
void addLine(enc::DayChart& chart, enc::GeoPoint a, enc::GeoPoint b, bool radar = false)
{
    enc::DayFeature coast;
    coast.object = enc::DayObject::Coastline;
    coast.radarConspicuous = radar ? 1 : 0;
    coast.lines.push_back({a, b});
    chart.features.push_back(std::move(coast));
}

} // namespace

// 缓存与空间索引使用同一份正式绘图结果；测试不替换 GDAL 解码器。
class ChartCacheTest final : public QObject {
    Q_OBJECT

private slots:
    // 第一视口的单元仍在预算内时，平移离开再返回不触发重新解码。
    void reuseAndInvalidate()
    {
        Copies copies;
        QVERIFY(copies.add("A", "000"));
        QVERIFY(copies.add("B", "000"));
        auto a = copies.scan("A");
        const auto b = copies.scan("B");
        QCOMPARE(a.edition, 6);
        enc::qt::ChartCache cache;
        auto first = cache.load(a, -76.5);
        QVERIFY2(first.portrayal, first.error.c_str());
        QVERIFY(first.items > 100);
        cache.prefetch(b, -76.5);
        QCOMPARE(cache.stats().prefetchDecodes, std::size_t{1});
        QVERIFY(cache.load(b, -76.5).portrayal);
        QCOMPARE(cache.load(a, -76.5).portrayal.get(), first.portrayal.get());
        QCOMPARE(cache.stats().decodes, std::size_t{2});
        QCOMPARE(cache.stats().hits, std::size_t{2});
        QCOMPARE(cache.stats().entries, std::size_t{2});

        QVERIFY(copies.add("A", "001"));
        a = copies.scan("A");
        QCOMPARE(a.update, 1);
        enc::Catalog current;
        current.cells = {a}; // B 被移除，A 已更新，原始帧仍可画完。
        cache.retainCatalog(current);
        QCOMPARE(cache.stats().entries, std::size_t{0});
        QVERIFY(cache.stats().frameBytes > 0);
        auto revised = cache.load(a, -76.5);
        QVERIFY2(revised.portrayal, revised.error.c_str());
        QVERIFY(revised.portrayal.get() != first.portrayal.get());
        first = {};
        QCOMPARE(cache.stats().frameBytes, std::size_t{0});
        QCOMPARE(cache.stats().decodes, std::size_t{3});

        // 版次、更新号和文件长度相同，仅更改源注记，旧的编译数据也必须失效。
        QFile source(copies.workspace.filePath("A/US5BALBA.000"));
        QVERIFY(source.open(QIODevice::ReadWrite));
        const auto offset = source.readAll().indexOf("Produced by NOAA");
        QVERIFY(offset >= 0 && source.seek(offset));
        QCOMPARE(source.write("Produced by TEST"), qint64{16});
        source.close();
        const auto amended = copies.scan("A");
        QCOMPARE(amended.update, a.update);
        QCOMPARE(amended.edition, a.edition);
        auto changed = cache.load(amended, -76.5);
        QVERIFY2(changed.portrayal, changed.error.c_str());
        QVERIFY(changed.portrayal.get() != revised.portrayal.get());
        QVERIFY(!cache.load(b, -76.5, [] { return true; }).portrayal);
        QCOMPARE(cache.stats().decodes, std::size_t{4});
    }

    // 用单单元的实测分配估算设置两档预算，分别覆盖 LRU 和超大可见单元。
    void budgetAndPinnedFrames()
    {
        Copies copies;
        QVERIFY(copies.add("A", "000"));
        QVERIFY(copies.add("B", "000"));
        QVERIFY(copies.add("C", "000"));
        const auto a = copies.scan("A"), b = copies.scan("B"), c = copies.scan("C");
        enc::qt::ChartCache measuring;
        QVERIFY(measuring.load(a, -76.5).portrayal);
        const auto one = measuring.stats().bytes;
        QVERIFY(one > 0);
        enc::qt::ChartCache cache(2 * one);
        QVERIFY(cache.load(a, -76.5).portrayal);
        QVERIFY(cache.load(b, -76.5).portrayal);
        auto active = cache.load(a, -76.5);
        QVERIFY(active.portrayal);
        cache.prefetch(c, -76.5);
        QCOMPARE(cache.stats().prefetchDecodes, std::size_t{0});
        QVERIFY(cache.load(c, -76.5).portrayal);
        QCOMPARE(cache.stats().evictions, std::size_t{1});
        QCOMPARE(cache.load(a, -76.5).portrayal.get(), active.portrayal.get());
        QCOMPARE(cache.stats().decodes, std::size_t{3});
        QVERIFY(cache.load(b, -76.5).portrayal);
        QCOMPARE(cache.stats().decodes, std::size_t{4});
        QVERIFY(cache.stats().bytes <= cache.stats().budgetBytes);

        // 两个帧短暂并存。旧帧释放后，刚显示的新帧可直接转为缓存，无须再读一次。
        enc::qt::ChartCache single(one);
        auto oldFrame = single.load(a, -76.5);
        auto newFrame = single.load(b, -76.5);
        QVERIFY(newFrame.portrayal);
        QCOMPARE(single.stats().entries, std::size_t{1});
        QVERIFY(single.stats().frameBytes >= one);
        oldFrame = {};
        QCOMPARE(single.load(b, -76.5).portrayal.get(), newFrame.portrayal.get());
        QCOMPARE(single.stats().decodes, std::size_t{2});
        QCOMPARE(single.stats().frameBytes, std::size_t{0});

        enc::qt::ChartCache tiny(one - 1);
        auto oversized = tiny.load(a, -76.5);
        QVERIFY(oversized.portrayal);
        QCOMPARE(tiny.stats().entries, std::size_t{0});
        QVERIFY(tiny.stats().frameBytes >= one);
        tiny.prefetch(c, -76.5);
        QCOMPARE(tiny.stats().prefetchDecodes, std::size_t{0});
        QCOMPARE(tiny.load(a, -76.5).portrayal.get(), oversized.portrayal.get());
        QCOMPARE(tiny.stats().decodes, std::size_t{1});
        oversized = {};
        QCOMPARE(tiny.stats().frameBytes, std::size_t{0});
        QVERIFY(tiny.load(a, -76.5).portrayal);
        QCOMPARE(tiny.stats().decodes, std::size_t{2});
    }

    // 同经度远纬度的岸线应被筛掉，穿越小视口、包围视口以及仅笔宽进入的要素均应出图。
    void spatialIndexAndScreenMargin()
    {
        enc::DayChart chart;
        enc::DayFeature land;
        land.object = enc::DayObject::LandArea;
        land.areas.push_back({{{-8, -8}, {8, -8}, {8, 8}, {-8, 8}, {-8, -8}}, {}});
        chart.features.push_back(std::move(land));
        addLine(chart, {-5, 0}, {5, 0});
        addLine(chart, {0, -5}, {0, 5});
        addLine(chart, {1.005, -5}, {1.005, 5}, true);
        for (int i = 0; i < 256; ++i) {
            const double latitude = 5 + i * 0.1;
            addLine(chart, {-4, latitude}, {4, latitude});
        }
        const enc::qt::DayPortrayal portrayal(chart, 0);
        QCOMPARE(portrayal.itemCount(), std::size_t{260});
        QImage first;
        for (int copy : {0, 1}) {
            const auto center = copy * 360.0;
            const QRectF bounds(center - 1, -1, 2, 2);
            QPainterPath mask;
            mask.addRect(bounds);
            QImage image(100, 100, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.translate(50, 50);
            painter.scale(50, 50);
            painter.translate(-center, 0);
            QCOMPARE(portrayal.paint(painter, mask, bounds), std::size_t{4});
            painter.end();
            const auto landColor = QColor(201, 185, 122);
            QCOMPARE(image.pixelColor(20, 20), landColor);
            QVERIFY(image.pixelColor(50, 20) != landColor);
            QVERIFY(image.pixelColor(20, 50) != landColor);
            QVERIFY(image.pixelColor(99, 25) != landColor);
            if (copy == 0)
                first = image;
            else
                QCOMPARE(image, first);
        }
    }
};

QTEST_GUILESS_MAIN(ChartCacheTest)
#include "chart_cache_test.moc"
