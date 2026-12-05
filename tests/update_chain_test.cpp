// 用 NOAA 的巴尔的摩港交换集验证连续更新与目录、要素读取的一致性。
#include <enc/day_chart.h>

#include <QDir>
#include <QFile>
#include <QPolygonF>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

namespace {

// 用临时目录作为实际打开的海图目录，每个场景只安装自己要验证的文件。
class ExchangeCopy {
public:
    // 原始文件来自构建时解包的 NOAA 快照。
    static QByteArray source(int update)
    {
        QFile file(QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath(name(update)));
        if (!file.open(QIODevice::ReadOnly))
            return {};
        return file.readAll();
    }

    // 写入或替换一个完整文件，使同一个工作目录可以模拟重开和修复。
    bool write(int update, const QByteArray& data)
    {
        QFile file(directory.filePath(name(update)));
        return !data.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    }

    // 恢复某一期原始数据。
    bool install(int update) { return write(update, source(update)); }

    // 撤下某一期更新。
    bool remove(int update) { return QFile::remove(directory.filePath(name(update))); }

    // 从工作副本目录重新生成索引。
    enc::Catalog scan() const
    {
        return enc::readCatalog(std::filesystem::u8path(directory.path().toUtf8().toStdString()));
    }

    // 原始交换文件仅使用这一个基础名称。
    static QString name(int update)
    {
        return QStringLiteral("US5BALBA.%1").arg(update, 3, 10, QLatin1Char('0'));
    }

    QTemporaryDir directory;
};

// 测试只改一个等长标记，保持记录其余部分和字段边界有效。
QByteArray replaced(QByteArray input, const QByteArray& before, const QByteArray& after)
{
    if (before.size() != after.size() || input.count(before) != 1)
        return {};
    return input.replace(before, after);
}

// 仅用于原始 DSID 中的版次与更新号，两侧边界按 S-57 变长字段分隔符定位。
QByteArray versionFields(int edition, int update)
{
    const char unitSeparator = 0x1f;
    return QByteArray("US5BALBA.") + QByteArray::number(update).rightJustified(3, '0') +
        unitSeparator + QByteArray::number(edition) + unitSeparator + QByteArray::number(update) + unitSeparator;
}

// 控制点均在所测面的内部。用奇偶规则排除各内环。
bool contains(const enc::Polygon& area, const QPointF& point)
{
    const auto within = [&point](const enc::Ring& ring) {
        QPolygonF polygon;
        polygon.reserve(static_cast<int>(ring.size()));
        for (const auto& vertex : ring)
            polygon << QPointF(vertex.lon, vertex.lat);
        return polygon.containsPoint(point, Qt::OddEvenFill);
    };
    return within(area.outer) && std::none_of(area.holes.begin(), area.holes.end(), within);
}

// 确认控制点落在且只落在一个深度范围内，同时可发现删除要素残留导致的重叠。
QVector<double> depthAt(const enc::DayChart& chart, const QPointF& point)
{
    QVector<double> values;
    for (const auto& feature : chart.features) {
        if (feature.object != enc::DayObject::DepthArea)
            continue;
        for (const auto& area : feature.areas) {
            if (contains(area, point) && feature.depthMin && feature.depthMax)
                values << *feature.depthMin << *feature.depthMax;
        }
    }
    return values;
}

} // namespace

// 每张图单独读取 GDAL 的详细数据，预期值来自独立导出的 NOAA 各期空间范围和属性。
class UpdateChainTest final : public QObject {
    Q_OBJECT

private slots:
    // 按期安装并撤回更新，逐点核对删除、新增以及修改空间引用后的水深面。
    void realUpdatesAndWithdrawal()
    {
        ExchangeCopy copy;
        QVERIFY(copy.directory.isValid());
        for (int stage : {0, 1, 2, 3, 2, 1, 0}) {
            if (QFile::exists(copy.directory.filePath(ExchangeCopy::name(stage + 1))))
                QVERIFY(copy.remove(stage + 1));
            QVERIFY(copy.install(stage));
            const auto catalog = copy.scan();
            QVERIFY2(catalog.errors.empty(), catalog.errors.empty() ? "" : catalog.errors.front().c_str());
            QCOMPARE(catalog.cells.size(), std::size_t(1));
            const auto& cell = catalog.cells.front();
            QCOMPARE(cell.edition, 6);
            QCOMPARE(cell.update, stage);
            QCOMPARE(QString::fromStdString(cell.id), QStringLiteral("US5BALBA"));
            const auto chart = enc::readDayChart(cell);
            QVERIFY2(chart.error.empty(), chart.error.c_str());
            const auto depthCount = std::count_if(chart.features.begin(), chart.features.end(),
                [](const enc::DayFeature& f) { return f.object == enc::DayObject::DepthArea; });
            QCOMPARE(depthCount, 105);
            const bool changed = stage >= 2;
            QCOMPARE(depthAt(chart, {-76.575348, 39.223290}),
                     changed ? (QVector<double>{15.2, 18.2}) : (QVector<double>{9.1, 15.2}));
            QCOMPARE(depthAt(chart, {-76.575764, 39.222354}),
                     changed ? (QVector<double>{9.1, 15.2}) : (QVector<double>{15.2, 18.2}));
            QCOMPARE(depthAt(chart, {-76.576570, 39.221080}),
                     changed ? (QVector<double>{3.6, 5.4}) : (QVector<double>{5.4, 9.1}));
        }
    }

    // 为缺号、错误身份、物理和语义损坏分别准备数据。
    void rejectsDamagedChainAndRecovers_data()
    {
        QTest::addColumn<QString>("fault");
        for (const char* fault : {"gap", "edition", "number", "identity", "truncated", "wholeRecord", "record"})
            QTest::newRow(fault) << QString::fromLatin1(fault);
    }

    // 坏单元不发布部分要素；同目录其他单元可用，原样恢复后重开即可发布完整链。
    void rejectsDamagedChainAndRecovers()
    {
        QFETCH(QString, fault);
        ExchangeCopy copy;
        QVERIFY(copy.directory.isValid());
        QVERIFY(copy.install(0));
        QVERIFY(copy.install(1));
        QVERIFY(copy.install(2));
        const auto good = copy.scan();
        QCOMPARE(good.cells.size(), std::size_t(1));
        const auto& original = good.cells.front();
        QByteArray update = ExchangeCopy::source(2);
        if (fault == "gap") {
            QVERIFY(copy.remove(1));
        } else if (fault == "wholeRecord") {
            // .001 最后一条记录长 123 字节，拿掉后其余记录仍可读，但 DSSI 声明数目不符。
            auto first = ExchangeCopy::source(1);
            const auto last = first.size() - 123;
            QCOMPARE(first.mid(last, 5), QByteArray("00123"));
            QVERIFY(copy.write(1, first.left(last)));
        } else {
            const auto fields = versionFields(6, 2);
            if (fault == "edition")
                update = replaced(update, fields, versionFields(7, 2));
            else if (fault == "number")
                update = replaced(update, fields, fields.left(fields.size() - 2) + "7\x1f");
            else if (fault == "identity")
                update = replaced(update, "US5BALBA.002", "US5BALBX.002");
            else if (fault == "truncated")
                update.chop(5);
            else {
                // 将 RCID 366 的 DEPARE 删除操作改为删除不存在的要素记录号。
                const auto deletion = QByteArray::fromHex("646E01000003012A00020002");
                auto missing = deletion;
                missing[3] = char(0x7f);
                update = replaced(update, deletion, missing);
            }
            QVERIFY(copy.write(2, update));
        }

        // 同路径若输入变化，已扫描的版本也不能再次用于读取详细画面。
        const auto stale = enc::readDayChart(original);
        QVERIFY(!stale.error.empty());
        QVERIFY(stale.features.empty());
        const auto byPath = enc::readDayChart(original.sourcePath);
        QVERIFY(!byPath.error.empty());
        QVERIFY(byPath.features.empty());

        QByteArray other = ExchangeCopy::source(0);
        other = replaced(other, "US5BALBA.000", "US5BALBX.000");
        QFile sibling(copy.directory.filePath(QStringLiteral("US5BALBX.000")));
        QVERIFY(!other.isEmpty() && sibling.open(QIODevice::WriteOnly));
        QCOMPARE(sibling.write(other), qint64(other.size()));
        sibling.close();
        const auto bad = copy.scan();
        QCOMPARE(bad.cells.size(), std::size_t(1));
        QCOMPARE(QString::fromStdString(bad.cells.front().id), QStringLiteral("US5BALBX"));
        QCOMPARE(bad.errors.size(), std::size_t(1));
        const auto damaged = ExchangeCopy::name(fault == "gap" || fault == "wholeRecord" ? 1 : 2);
        QVERIFY2(QString::fromStdString(bad.errors.front()).contains(damaged), bad.errors.front().c_str());

        QVERIFY(copy.install(1));
        QVERIFY(copy.install(2));
        const auto fixed = copy.scan();
        QVERIFY(fixed.errors.empty());
        QCOMPARE(fixed.cells.size(), std::size_t(2));
        const auto& repaired = fixed.cells.front();
        QCOMPARE(QString::fromStdString(repaired.id), QStringLiteral("US5BALBA"));
        QCOMPARE(repaired.update, 2);
        const auto chart = enc::readDayChart(repaired);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        QCOMPARE(depthAt(chart, {-76.575348, 39.223290}), (QVector<double>{15.2, 18.2}));
    }

    // 基础图恰好截掉最后一整条 FRID 时，单独打开或带正确更新打开均不能发布。
    void baseMissingWholeRecord()
    {
        ExchangeCopy copy;
        const auto source = ExchangeCopy::source(0);
        const auto last = source.size() - 221;
        QCOMPARE(source.mid(last, 5), QByteArray("00221"));
        QVERIFY(copy.write(0, source.left(last)));
        for (int stage : {0, 1}) {
            if (stage)
                QVERIFY(copy.install(stage));
            const auto bad = copy.scan();
            QVERIFY(bad.cells.empty());
            QCOMPARE(bad.errors.size(), std::size_t(1));
            QVERIFY(QString::fromStdString(bad.errors.front()).contains("US5BALBA.000"));
            const auto path = copy.directory.filePath(ExchangeCopy::name(0));
            const auto chart = enc::readDayChart(std::filesystem::u8path(path.toUtf8().toStdString()));
            QVERIFY(!chart.error.empty());
            QVERIFY(chart.features.empty());
        }
        QVERIFY(copy.install(0));
        const auto repaired = copy.scan();
        QCOMPARE(repaired.cells.size(), std::size_t(1));
        QCOMPARE(repaired.cells.front().update, 1);
    }

    // 新版基础替换原文件后，上一版目录必须失效；内容变更即使同版同号也应触发重读。
    void baseReplacementInvalidatesDetails()
    {
        ExchangeCopy copy;
        QVERIFY(copy.install(0));
        const auto previous = copy.scan();
        QCOMPARE(previous.cells.size(), std::size_t(1));
        const auto base = ExchangeCopy::source(0);
        const auto newer = replaced(base, versionFields(6, 0), versionFields(7, 0));
        QVERIFY(copy.write(0, newer));
        QVERIFY(!enc::readDayChart(previous.cells.front()).error.empty());
        const auto next = copy.scan();
        QCOMPARE(next.cells.size(), std::size_t(1));
        QCOMPARE(next.cells.front().edition, 7);
        QCOMPARE(next.cells.front().update, 0);
        QVERIFY(enc::readDayChart(next.cells.front()).error.empty());
        // 同一版次、同一更新号、同一文件长度下，头部注释改变也代表不同输入。
        QVERIFY(copy.write(0, replaced(newer, "\x02Produced by NOAA", "\x02Produced by TEST")));
        QVERIFY(!enc::readDayChart(next.cells.front()).error.empty());
        const auto fresh = copy.scan();
        QCOMPARE(fresh.cells.size(), std::size_t(1));
        QVERIFY(enc::readDayChart(fresh.cells.front()).error.empty());
    }

    // 已含更新 1 的再发行基图应从更新 2 开始应用，兼容目录中仍留有旧更新的情况。
    void reissueAndCancellation()
    {
        ExchangeCopy copy;
        auto reissue = versionFields(6, 0);
        reissue[reissue.size() - 2] = '1';
        QVERIFY(copy.write(0, replaced(ExchangeCopy::source(0), versionFields(6, 0), reissue)));
        const auto base = copy.scan();
        QCOMPARE(base.cells.size(), std::size_t(1));
        QCOMPARE(base.cells.front().update, 1);

        // 保留原 .002 的 DDR 和 DSID/DSSI 记录，构成无要素操作的测试更新。
        const auto original = ExchangeCopy::source(2);
        const auto ddrLength = original.left(5).toInt();
        const auto idLength = original.mid(ddrLength, 5).toInt();
        QVERIFY(ddrLength > 24 && idLength > 24 && ddrLength + idLength < original.size());
        auto header = original.left(ddrLength + idLength);
        // DSID/DSSI 是头记录的最后一个字段。保留 DSTR、AALL、NALL 和字段结束符，
        // 将八个记录数置零，使空更新与声明相符。
        const auto counts = QByteArray::fromHex("0c00000000000000110000000000000004000000050000000d00000000000000");
        header = replaced(header, counts, QByteArray(32, '\0'));
        QVERIFY(copy.write(2, header));
        for (bool withHistory : {false, true}) {
            if (withHistory)
                QVERIFY(copy.install(1));
            const auto result = copy.scan();
            QVERIFY2(result.errors.empty(), result.errors.empty() ? "" : result.errors.front().c_str());
            QCOMPARE(result.cells.size(), std::size_t(1));
            QCOMPARE(result.cells.front().update, 2);
            QVERIFY(enc::readDayChart(result.cells.front()).error.empty());
        }
        QVERIFY(copy.write(2, replaced(header, versionFields(6, 2), versionFields(0, 2))));
        const auto cancelled = copy.scan();
        QVERIFY(cancelled.cells.empty());
        QCOMPARE(cancelled.errors.size(), std::size_t(1));
        QVERIFY(QString::fromStdString(cancelled.errors.front()).contains(QStringLiteral("撤销")));
    }
};

QTEST_GUILESS_MAIN(UpdateChainTest)
#include "update_chain_test.moc"
