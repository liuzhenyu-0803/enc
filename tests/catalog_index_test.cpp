// 用真实 NOAA 基础图及更新验证持久化目录索引的复用和失效。
#include <enc/day_chart.h>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <future>

namespace fs = std::filesystem;

namespace {

// Qt 临时目录与 SDK 的 UTF-8 文件系统路径互转。
fs::path nativePath(const QString& path)
{
    return fs::u8path(path.toUtf8().toStdString());
}

// 读取或覆写完整测试数据；写操作仅针对临时目录。
QByteArray bytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

// 替换整个副本以模拟生产者更新文件。
bool writeBytes(const QString& path, const QByteArray& value)
{
    QFile file(path);
    return !value.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(value) == value.size();
}

// 每个测试独立建立海图和缓存目录，连续调用使用从磁盘重新打开的索引。
struct CatalogCopy {
    QTemporaryDir charts, cache;
    const QString name = QStringLiteral("US5BALBA.000");
    const QDir fixture{QStringLiteral(ENC_UPDATE_FIXTURE_DIR)};
    // 将指定阶段的官方文件加入副本。
    bool add(const QString& filename) const
    {
        return QFile::copy(fixture.filePath(filename), charts.filePath(filename));
    }
    // 从全新的 SDK 调用扫描同一目录。
    enc::Catalog scan(const std::function<bool()>& cancelled = {}) const
    {
        return enc::readIndexedCatalog(nativePath(charts.path()), nativePath(cache.path()), cancelled);
    }
};

// 独立比较每个坐标、孔洞和次序，不允许索引序列化改变覆盖区域。
bool sameAreas(const std::vector<enc::Polygon>& a, const std::vector<enc::Polygon>& b)
{
    const auto sameRing = [](const enc::Ring& left, const enc::Ring& right) {
        return std::equal(left.begin(), left.end(), right.begin(), right.end(),
            [](const enc::GeoPoint& x, const enc::GeoPoint& y) { return x.lon == y.lon && x.lat == y.lat; });
    };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](const enc::Polygon& x, const enc::Polygon& y) {
        return sameRing(x.outer, y.outer) &&
               std::equal(x.holes.begin(), x.holes.end(), y.holes.begin(), y.holes.end(), sameRing);
    });
}

} // namespace

// 各场景断言实际重建数及内容，不依赖墙钟计时判断是否命中。
class CatalogIndexTest : public QObject {
    Q_OBJECT
private slots:
    // 新增、移除、同长度同时间替换和修复更新后，未变单元始终可以独立复用。
    void incrementalChanges()
    {
        CatalogCopy copy;
        QVERIFY(copy.add(copy.name));
        const auto cold = copy.scan();
        QCOMPARE(cold.cells.size(), std::size_t{1});
        QCOMPARE(cold.rebuiltCells, std::size_t{1});
        QCOMPARE(cold.cells[0].usage, 5);
        auto warm = copy.scan();
        QCOMPARE(warm.reusedCells, std::size_t{1});
        QCOMPARE(warm.rebuiltCells, std::size_t{0});
        QVERIFY(sameAreas(warm.cells[0].coverage, cold.cells[0].coverage));
        QVERIFY(sameAreas(warm.cells[0].exclusions, cold.cells[0].exclusions));
        QVERIFY(enc::readDayChart(warm.cells[0]).error.empty());

        const auto basePath = copy.charts.filePath(copy.name);
        auto base = bytes(basePath);
        const int nameAt = base.indexOf(copy.name.toLatin1());
        QVERIFY(nameAt > 0 && base[nameAt - 1] == char(5));
        const auto oldTime = fs::last_write_time(nativePath(basePath));
        base[nameAt - 1] = char(4); // DSID_INTU 在 DSNM 之前，文件名和长度保持原样。
        QVERIFY(writeBytes(basePath, base));
        fs::last_write_time(nativePath(basePath), oldTime);
        const auto changed = copy.scan();
        QCOMPARE(changed.rebuiltCells, std::size_t{1});
        QCOMPARE(changed.cells.size(), std::size_t{1});
        QCOMPARE(changed.cells[0].usage, 4);
        QVERIFY(!enc::readDayChart(warm.cells[0]).error.empty());

        const QString other = QStringLiteral("US5BALBX.000");
        base.replace(copy.name.toLatin1(), other.toLatin1());
        QVERIFY(writeBytes(copy.charts.filePath(other), base));
        const auto added = copy.scan();
        QCOMPARE(added.rebuiltCells, std::size_t{1});
        QCOMPARE(added.reusedCells, std::size_t{1});
        QCOMPARE(added.cells.size(), std::size_t{2});

        QVERIFY(copy.add("US5BALBA.002")); // 只有第二期时必须报告缺失一期。
        const auto broken = copy.scan();
        QCOMPARE(broken.cells.size(), std::size_t{1});
        QCOMPARE(broken.reusedCells, std::size_t{1});
        QCOMPARE(broken.errors.size(), std::size_t{1});
        QVERIFY(broken.errors[0].find("US5BALBA.001") != std::string::npos);
        QCOMPARE(copy.scan().rebuiltCells, std::size_t{1});
        QVERIFY(copy.add("US5BALBA.001"));
        const auto repaired = copy.scan();
        QCOMPARE(repaired.cells.size(), std::size_t{2});
        QCOMPARE(repaired.cells[0].update, 2);
        QCOMPARE(repaired.reusedCells, std::size_t{1});

        QVERIFY(QFile::remove(copy.charts.filePath(other)));
        QVERIFY(QFile::remove(copy.charts.filePath("US5BALBA.002")));
        const auto reduced = copy.scan();
        QCOMPARE(reduced.cells.size(), std::size_t{1});
        QCOMPARE(reduced.cells[0].update, 1);
        QCOMPARE(copy.scan().reusedCells, std::size_t{1});
    }

    // 损坏索引从源文件重建；取消和并发发布不留下部分索引。
    void damagedIndexAndConcurrentReaders()
    {
        CatalogCopy copy;
        QVERIFY(copy.add(copy.name));
        std::vector<std::future<enc::Catalog>> scans;
        for (int i = 0; i < 4; ++i)
            scans.push_back(std::async(std::launch::async, [&copy] { return copy.scan(); }));
        for (auto& scan : scans)
            QCOMPARE(scan.get().cells.size(), std::size_t{1});
        QCOMPARE(copy.scan().reusedCells, std::size_t{1});

        const QDir cache(copy.cache.path());
        const auto entries = cache.entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
        QCOMPARE(entries.size(), 1);
        const auto path = cache.filePath(entries[0]);
        auto data = bytes(path);
        QVERIFY(data.size() > 32);
        data[data.size() - 1] = char(data.back() ^ 1);
        QVERIFY(writeBytes(path, data));
        QCOMPARE(copy.scan().rebuiltCells, std::size_t{1});
        QCOMPARE(copy.scan().reusedCells, std::size_t{1});
        const auto restored = bytes(path);
        QVERIFY(restored != data);
        int polls = 0;
        QVERIFY(copy.scan([&polls] { return ++polls >= 5; }).cells.empty());
        QCOMPARE(bytes(path), restored);
        // 缓存位置换成普通文件时仍可使用原图。
        const auto noCache = enc::readIndexedCatalog(nativePath(copy.charts.path()), nativePath(path));
        QCOMPARE(noCache.cells.size(), std::size_t{1});
        QVERIFY(noCache.errors.empty());
    }

    // 两个不同的海图目录共享缓存位置，同名的单元仍属于各自目录。
    void directoryIsolation()
    {
        CatalogCopy first, second;
        QVERIFY(first.add(first.name));
        QVERIFY(second.add(second.name));
        QVERIFY(second.add("US5BALBA.001"));
        const auto separate = [&] {
            return enc::readIndexedCatalog(nativePath(second.charts.path()), nativePath(first.cache.path()));
        };
        QCOMPARE(first.scan().rebuiltCells, std::size_t{1});
        const auto other = separate();
        QCOMPARE(other.rebuiltCells, std::size_t{1});
        QCOMPARE(other.cells.size(), std::size_t{1});
        QCOMPARE(other.cells[0].update, 1);
        QCOMPARE(first.scan().reusedCells, std::size_t{1});
        QCOMPARE(separate().reusedCells, std::size_t{1});
        QCOMPARE(QDir(first.cache.path()).entryList(QDir::Files).size(), 2);
    }

    // 真实多单元目录回放所有覆盖与除外区，记录冷索引和再次打开的实际耗时。
    void localCatalog()
    {
        const QString directory = qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY");
        if (directory.isEmpty())
            QSKIP("Set ENC_TEST_CELL_DIRECTORY to benchmark a local chart directory.");
        QTemporaryDir index;
        QVERIFY(index.isValid());
        QElapsedTimer timer;
        timer.start();
        const auto cold = enc::readIndexedCatalog(nativePath(directory), nativePath(index.path()));
        const auto coldMs = timer.restart();
        const auto warm = enc::readIndexedCatalog(nativePath(directory), nativePath(index.path()));
        const auto warmMs = timer.elapsed();
        QVERIFY(!cold.cells.empty());
        QVERIFY2(cold.errors.empty(), cold.errors.empty() ? "" : cold.errors.front().c_str());
        QVERIFY(warm.errors.empty());
        QCOMPARE(warm.reusedCells, cold.cells.size());
        QCOMPARE(warm.rebuiltCells, std::size_t{0});
        QCOMPARE(warm.cells.size(), cold.cells.size());
        for (std::size_t i = 0; i < cold.cells.size(); ++i) {
            const auto& old = cold.cells[i];
            const auto& hit = warm.cells[i];
            QVERIFY(hit.id == old.id && hit.usage == old.usage && hit.scale == old.scale);
            QVERIFY(hit.edition == old.edition && hit.update == old.update);
            QVERIFY(hit.sourcePath == old.sourcePath && hit.sourceFingerprints == old.sourceFingerprints);
            QVERIFY(sameAreas(hit.coverage, old.coverage));
            QVERIFY(sameAreas(hit.exclusions, old.exclusions));
        }
        QCOMPARE(enc::residentDatasetCount(), std::size_t{0});
        qInfo() << "cells:" << warm.reusedCells << "cold index (ms):" << coldMs
                << "reopened index (ms):" << warmMs;
    }
};

QTEST_GUILESS_MAIN(CatalogIndexTest)
#include "catalog_index_test.moc"
