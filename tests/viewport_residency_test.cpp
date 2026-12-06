// 用真实交换集核对视口选图、邻图预读、跨图幅复用与释放。
#include "main_window.h"
#include <enc/qt/map_view.h>
#include <enc/qt/viewport_charts.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>

using namespace enc::qt;
namespace fs = std::filesystem;

namespace {

// 两个港内视口和接缝西侧的一个视口。接缝仅落在第三个视口的预读带内。
const QuiltViewport west{QRectF(-76.610, -39.210, .004, .004), 12000, 25000};
const QuiltViewport east{QRectF(-76.550, -39.210, .004, .004), 12000, 25000};
const QuiltViewport nearSeam{QRectF(-76.5792, -39.210, .004, .004), 12000, 25000};

// Qt 临时目录与 SDK 的 Unicode 源文件路径互转。
fs::path pathOf(const QString& path)
{
    return fs::u8path(path.toUtf8().toStdString());
}

// 复制指定单元的基础文件和相邻更新，原始交换集始终只读。
bool copyCell(const fs::path& base, const QDir& destination)
{
    const QFileInfo file(QString::fromUtf8(base.u8string().c_str()));
    const auto names = file.dir().entryList({file.completeBaseName() + ".[0-9][0-9][0-9]"}, QDir::Files);
    if (!names.contains(file.fileName()))
        return false;
    for (const auto& name : names)
        if (!QFile::copy(file.dir().filePath(name), destination.filePath(name)))
            return false;
    return true;
}

// 比较实际发布的图幅身份，同时排除回补失败、空要素和空绘图对象。
bool showsOnly(const ViewportCharts& frame, const enc::Catalog& catalog, const std::string& id)
{
    return frame.errors.empty() && frame.hasDayFeatures && frame.layers.size() == 1 &&
           frame.layers.front().portrayal && catalog.cells.at(frame.layers.front().patch.index).id == id;
}

} // namespace

// 固定视口下区分目录摘要、可见单元、缓冲带预读和已离开视口的活动帧。
class ViewportResidencyTest final : public QObject {
    Q_OBJECT
private slots:
    // 在同一真实目录逐批加入相邻及远图，保留原文件路径与缓存身份。
    void fixedViewAndDistantIndex()
    {
        const QDir fixtures(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        QTemporaryDir charts, index;
        QVERIFY(charts.isValid() && index.isValid());
        const auto scan = [&] { return enc::readIndexedCatalog(pathOf(charts.path()), pathOf(index.path())); };
        const QDir destination(charts.path());
        QVERIFY(copyCell(pathOf(fixtures.filePath("ENC_ROOT/US5BALBA/US5BALBA.000")), destination));
        const auto first = scan();
        QCOMPARE(first.cells.size(), std::size_t{1});
        QCOMPARE(first.rebuiltCells, std::size_t{1});
        ChartCache cache;
        const auto initial = readViewportCharts(first, ChartQuilt(first), west, cache);
        QVERIFY(showsOnly(initial, first, "US5BALBA"));
        QCOMPARE(initial.stats.decodes, std::size_t{1});
        QCOMPARE(initial.stats.entries, std::size_t{1});
        QVERIFY(copyCell(pathOf(fixtures.filePath("US5BALBB/ENC_ROOT/US5BALBB/US5BALBB.000")), destination));
        QVERIFY(copyCell(pathOf(fixtures.filePath("US3MD1AA/ENC_ROOT/US3MD1AA/US3MD1AA.000")), destination));

        // 可选本地样本只取覆盖包围盒与巴尔的摩港不相交的单元，同时检查经度副本。
        std::size_t distant = 0;
        const QString local = qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY");
        if (!local.isEmpty()) {
            const auto source = enc::readCatalog(pathOf(local));
            QVERIFY2(source.errors.empty(), source.errors.empty() ? "" : source.errors.front().c_str());
            const ChartQuilt sourceQuilt(source);
            const QRectF harbor(-77, -40, 1, 2);
            for (std::size_t i = 0; i < source.cells.size(); ++i) {
                const auto box = sourceQuilt.paths().at(i).boundingRect();
                const double shift = 360 * std::round((harbor.center().x() - box.center().x()) / 360);
                if (box.isEmpty() || harbor.intersects(box.translated(shift, 0)))
                    continue;
                QVERIFY(copyCell(source.cells[i].sourcePath, destination));
                ++distant;
            }
        }

        const auto expanded = scan();
        QVERIFY2(expanded.errors.empty(), expanded.errors.empty() ? "" : expanded.errors.front().c_str());
        QCOMPARE(expanded.cells.size(), 3 + distant);
        QCOMPARE(expanded.reusedCells, std::size_t{1});
        QCOMPARE(expanded.rebuiltCells, 2 + distant);
        const auto reopened = scan();
        QCOMPARE(reopened.reusedCells, expanded.cells.size());
        QCOMPARE(reopened.rebuiltCells, std::size_t{0});
        const ChartQuilt quilt(reopened);
        cache.retainCatalog(reopened);
        const auto same = readViewportCharts(reopened, quilt, west, cache);
        QVERIFY(showsOnly(same, reopened, "US5BALBA"));
        QVERIFY(same.prefetch.empty());
        QVERIFY(same.layers.front().portrayal == initial.layers.front().portrayal);
        QCOMPARE(same.layers.front().patch.mask, initial.layers.front().patch.mask);
        QCOMPARE(same.stats.decodes, std::size_t{1});
        QCOMPARE(same.stats.hits, std::size_t{1});
        QCOMPARE(same.stats.entries, std::size_t{1});
        QCOMPARE(same.stats.bytes, initial.stats.bytes);
        // 新缓存再跑一次，排除仅因复用旧对象而掩盖新目录误选图幅。
        ChartCache fresh;
        const auto fromEmpty = readViewportCharts(reopened, quilt, west, fresh);
        QVERIFY(showsOnly(fromEmpty, reopened, "US5BALBA"));
        QVERIFY(fromEmpty.prefetch.empty());
        QCOMPARE(fromEmpty.stats.entries, std::size_t{1});
        QCOMPARE(fromEmpty.stats.decodes, std::size_t{1});
        QCOMPARE(fromEmpty.stats.prefetchDecodes, std::size_t{0});
        QCOMPARE(enc::residentDatasetCount(), std::size_t{0});
        qInfo() << "catalog cells" << reopened.cells.size() << "additional distant" << distant
                << "detail decodes" << same.stats.decodes << "cached cells" << same.stats.entries
                << "cached bytes" << same.stats.bytes;
    }

    // 真实港图往返先复用预读结果，再缩小预算，观察旧帧的弱引用在正确时机失效。
    void prefetchReturnAndRelease()
    {
        const auto catalog = enc::readCatalog(pathOf(QStringLiteral(ENC_QUILT_FIXTURE_DIR)));
        QCOMPARE(catalog.cells.size(), std::size_t{3});
        const ChartQuilt quilt(catalog);
        ChartCache cache;
        const auto approach = readViewportCharts(catalog, quilt, nearSeam, cache);
        QVERIFY(showsOnly(approach, catalog, "US5BALBA"));
        QCOMPARE(approach.prefetch.size(), std::size_t{1});
        const int near = approach.prefetch.front();
        QCOMPARE(QString::fromStdString(catalog.cells.at(near).id), QStringLiteral("US5BALBB"));
        QCOMPARE(approach.stats.decodes, std::size_t{1});
        QCOMPARE(approach.stats.entries, std::size_t{1});
        QCOMPARE(approach.stats.prefetchDecodes, std::size_t{0});
        cache.prefetch(catalog.cells.at(near), quilt.referenceLongitude(near));
        QCOMPARE(cache.stats().prefetchDecodes, std::size_t{1});
        QCOMPARE(cache.stats().entries, std::size_t{2});
        const auto cross = readViewportCharts(catalog, quilt, east, cache);
        const auto back = readViewportCharts(catalog, quilt, west, cache);
        QVERIFY(showsOnly(cross, catalog, "US5BALBB"));
        QVERIFY(showsOnly(back, catalog, "US5BALBA"));
        QCOMPARE(back.stats.hits, std::size_t{2});
        QCOMPARE(back.stats.decodes, std::size_t{2});
        QVERIFY(back.layers.front().portrayal == approach.layers.front().portrayal);

        // 预算足以保存任意一幅，但不能同时保存两幅。替换帧时允许新旧帧短暂并存。
        const auto westBytes = approach.stats.bytes;
        const auto eastBytes = back.stats.bytes - westBytes;
        QVERIFY(westBytes > 0 && eastBytes > 0);
        ChartCache limited(std::max(westBytes, eastBytes));
        auto old = readViewportCharts(catalog, quilt, west, limited);
        QVERIFY(showsOnly(old, catalog, "US5BALBA"));
        std::weak_ptr<const DayPortrayal> oldObject = old.layers.front().portrayal;
        auto next = readViewportCharts(catalog, quilt, east, limited);
        QVERIFY(showsOnly(next, catalog, "US5BALBB"));
        QCOMPARE(next.stats.frameBytes, eastBytes);
        QVERIFY(!oldObject.expired());
        old.layers.clear();
        auto settled = readViewportCharts(catalog, quilt, east, limited);
        QVERIFY(showsOnly(settled, catalog, "US5BALBB"));
        QVERIFY(oldObject.expired());
        QCOMPARE(settled.stats.decodes, std::size_t{2});
        QCOMPARE(settled.stats.evictions, std::size_t{1});
        QCOMPARE(settled.stats.entries, std::size_t{1});
        QCOMPARE(settled.stats.frameBytes, std::size_t{0});
        QCOMPARE(settled.stats.bytes, eastBytes);
        std::weak_ptr<const DayPortrayal> eastObject = settled.layers.front().portrayal;
        auto returned = readViewportCharts(catalog, quilt, west, limited);
        QVERIFY(showsOnly(returned, catalog, "US5BALBA"));
        QCOMPARE(returned.stats.decodes, std::size_t{3});
        settled.layers.clear();
        next.layers.clear();
        const auto finalWest = readViewportCharts(catalog, quilt, west, limited);
        QVERIFY(showsOnly(finalWest, catalog, "US5BALBA"));
        QVERIFY(eastObject.expired());
        QCOMPARE(finalWest.stats.evictions, std::size_t{2});
        QCOMPARE(finalWest.stats.decodes, std::size_t{3});
        QCOMPARE(finalWest.stats.bytes, westBytes);
        QCOMPARE(finalWest.stats.frameBytes, std::size_t{0});
        QCOMPARE(enc::residentDatasetCount(), std::size_t{0});
        qInfo() << "west/east estimated bytes" << westBytes << eastBytes << "single-cell budget"
                << finalWest.stats.budgetBytes << "returned decodes" << finalWest.stats.decodes
                << "evictions" << finalWest.stats.evictions << "frame-only bytes" << finalWest.stats.frameBytes;
    }

    // 在真实窗口靠近接缝，等待 Demo 自动预读东幅，再过缝、回港核对状态栏计数。
    void windowPrefetchAtSeam()
    {
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        const auto* status = window.findChild<QLabel*>("dayChartStatus");
        const auto* stats = window.findChild<QLabel*>("viewportStats");
        QVERIFY(map && status && stats);
        map->setFixedSize(640, 480);
        window.show();
        window.openDirectory(QStringLiteral(ENC_QUILT_FIXTURE_DIR));
        const auto only = [&](const QString& id) {
            return status->text() == QStringLiteral("正在显示 %1 的海图。").arg(id);
        };
        const QRegularExpression counts(QStringLiteral("解码 (\\d+) 次（含预读 (\\d+)）"));
        const auto count = [&](int group) {
            const auto match = counts.match(stats->text());
            return match.hasMatch() ? match.captured(group).toInt() : -1;
        };
        QTRY_VERIFY_WITH_TIMEOUT(only("US3MD1AA"), 15000);
        map->setView({-76.608, 39.208}, 6000);
        QTRY_VERIFY_WITH_TIMEOUT(only("US5BALBA"), 15000);
        const int before = count(1);
        QVERIFY(before >= 2);
        QCOMPARE(count(2), 0);
        // 在不同 DPI 下都让接缝位于右边框外 1/16 个视口宽，仍在 1/8 预读带内。
        const double width = map->viewport().bounds.width();
        map->setView({-76.575 - width * (0.5 + 1.0 / 16), 39.208}, 6000);
        QTRY_VERIFY_WITH_TIMEOUT(only("US5BALBA") && count(2) == 1, 15000);
        QCOMPARE(count(1), before + 1);
        map->setView({-76.548, 39.208}, 6000);
        QTRY_VERIFY_WITH_TIMEOUT(only("US5BALBB"), 15000);
        QCOMPARE(count(1), before + 1);
        map->setView({-76.608, 39.208}, 6000);
        QTRY_VERIFY_WITH_TIMEOUT(only("US5BALBA"), 15000);
        QCOMPARE(count(1), before + 1);
        QCOMPARE(count(2), 1);
    }
};

QTEST_MAIN(ViewportResidencyTest)
#include "viewport_residency_test.moc"
