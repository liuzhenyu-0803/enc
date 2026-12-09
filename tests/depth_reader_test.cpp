// 用固定 NOAA 原始交换集和等长修改的测试副本核对 SDK 的等深线及逐点测深解码。
#include <enc/day_chart.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <set>

namespace {

// 三个快照的交换目录由 CMake 解包。
std::filesystem::path fixture(const char* relative)
{
    return std::filesystem::u8path(ENC_QUILT_FIXTURE_DIR) / relative;
}

// 匹配 NOAA 输出的七位小数经纬度，避开浮点除法顺序造成的舍入差异。
bool matches(enc::GeoPoint point, double lon, double lat)
{
    return std::abs(point.lon - lon) < 1e-8 && std::abs(point.lat - lat) < 1e-8;
}

// 西幅 SOUNDG 1854 的首点和空间节点 124 直接来自独立的 ogrinfo 导出。
const enc::SoundingGroup* sounding1854(const enc::DayChart& chart)
{
    for (const auto& group : chart.soundings) {
        if (!group.points.empty() && matches(group.points.front().position, -76.5867314, 39.2139294))
            return &group;
    }
    return nullptr;
}

} // namespace

// 分别验证完整更新后的单元、带质量属性的边，以及样本中未覆盖的干出测深属性。
class DepthReaderTest : public QObject {
    Q_OBJECT
private slots:
    // 三幅图经 GDAL 独立导出的等深值、测深组数和逐点数。
    void realCells()
    {
        struct Sample {
            const char* path;
            std::size_t groups, points;
            std::set<double> contours;
        };
        const Sample samples[] = {
            {"ENC_ROOT/US5BALBA/US5BALBA.000", 16, 187, {0, 1.8, 3.6, 5.4, 9.1, 15.2}},
            {"US5BALBB/ENC_ROOT/US5BALBB/US5BALBB.000", 50, 1347, {0, 1.8, 3.6, 5.4, 9.1, 15.2}},
            {"US3MD1AA/ENC_ROOT/US3MD1AA/US3MD1AA.000", 17, 703, {0, 5.4, 9.1, 10.9}},
        };
        for (const auto& sample : samples) {
            const auto chart = enc::readDayChart(fixture(sample.path));
            QVERIFY2(chart.error.empty(), chart.error.c_str());
            QCOMPARE(chart.soundings.size(), sample.groups);
            std::size_t points = 0;
            for (const auto& group : chart.soundings)
                points += group.points.size();
            QCOMPARE(points, sample.points);
            std::set<double> depths;
            for (const auto& feature : chart.features) {
                if (feature.object == enc::DayObject::DepthContour && feature.contourDepth) {
                    QVERIFY(!feature.lines.empty());
                    depths.insert(*feature.contourDepth);
                }
            }
            QVERIFY(depths == sample.contours);
        }
    }

    // 检查 DEPCNT 480 所引用的低精度边 409，及 SOUNDG 1854 的不同点深度。
    void spatialControls()
    {
        const auto chart = enc::readDayChart(fixture("ENC_ROOT/US5BALBA/US5BALBA.000"));
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        bool edgeFound = false;
        for (const auto& feature : chart.features) {
            if (feature.object != enc::DayObject::DepthContour || feature.contourDepth != 1.8 ||
                feature.positionQuality != 0 || feature.scaleMinimum != 21999 ||
                chart.objects.at(feature.objectIndex).recordId!=480)
                continue;
            for (std::size_t i=0;i<feature.lines.size();++i) {
                const auto& line=feature.lines[i];
                std::size_t first=0;
                for (const auto& edge:feature.lineEdges[i]) {
                    if (edge.recordId==409 && edge.end==first+22) {
                        edgeFound=matches(line[first],-76.5879700,39.1864515) &&
                            matches(line[edge.end-1],-76.5906125,39.1832762) &&
                            matches(line[edge.end],-76.5909351,39.1832023);
                    }
                    first=edge.end;
                }
            }
        }
        QVERIFY(edgeFound);
        const auto* group = sounding1854(chart);
        QVERIFY(group);
        QCOMPARE(group->points.size(), std::size_t{26});
        QCOMPARE(group->points[0].depth, 1.2);
        QCOMPARE(group->points[1].depth, 1.2);
        QCOMPARE(group->points[2].depth, 3.3);
        QCOMPARE(group->scaleMinimum, 17999);
        QCOMPARE(group->positionQuality, 0);
        QVERIFY(group->quality.empty() && group->technique.empty() && group->status.empty());
        // 1877 不在基础文件中，.002 新增了包含 12.7 米控制点的六点记录。
        const auto updated = std::find_if(chart.soundings.begin(), chart.soundings.end(), [](const enc::SoundingGroup& g) {
            return g.points.size() == 6 && matches(g.points.front().position, -76.5761217, 39.2231669);
        });
        QVERIFY(updated != chart.soundings.end());
        QCOMPARE(updated->points.front().depth, 12.7);
    }

    // 固定快照无负深或测量质量标志。在独立副本中等长替换两笔 SG3D 与一个来源字段。
    void signedSoundingsAndAttributes()
    {
        QFile original(QString::fromStdWString(fixture("ENC_ROOT/US5BALBA/US5BALBA.000").wstring()));
        QVERIFY(original.open(QIODevice::ReadOnly));
        auto bytes = original.readAll();
        // 节点 124 的前两笔 (Y, X, Z) 均为小端整数，SOMF=10。
        const auto before = QByteArray::fromHex("1e925f17ceca59d20c00000024905f1739045ad20c000000");
        const auto after  = QByteArray::fromHex("1e925f17ceca59d2f4ffffff24905f1739045ad200000000");
        QCOMPARE(bytes.count(before), 1);
        bytes.replace(before, after);
        // 以 1854 的 FOID 和 SORDAT 锁定同一记录。保留 ATTF 总长度和后续 SCAMIN。
        const auto prefix = QByteArray::fromHex("2602435855375a121e9300") + "20000513" + char(0x1f);
        const auto originalSource = QByteArray::fromHex("9400") + "US,US,graph,Chart 12281" + char(0x1f);
        auto attrs = QByteArray::fromHex("7d00") + "3,4" + char(0x1f) +
                     QByteArray::fromHex("9c00") + "6,7" + char(0x1f) +
                     QByteArray::fromHex("9500") + "18" + char(0x1f) + QByteArray::fromHex("9400");
        attrs += QByteArray(originalSource.size() - attrs.size() - 1, 'X') + char(0x1f);
        QCOMPARE(bytes.count(prefix + originalSource), 1);
        bytes.replace(prefix + originalSource, prefix + attrs);
        // SENC keeps the geometry for MASK=1, including a depth point and a contour with a single edge.
        for (const auto& fspt : {QByteArray::fromHex("6e7c000000ffffff1e"),
                                 QByteArray::fromHex("82be02000002ff021e")}) {
            QCOMPARE(bytes.count(fspt), 1);
            bytes[bytes.indexOf(fspt) + fspt.size() - 2] = 1;
        }
        QTemporaryDir copy;
        QVERIFY(copy.isValid());
        QFile file(copy.filePath(QStringLiteral("US5BALBA.000")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), qint64(bytes.size()));
        file.close();
        const auto chart = enc::readDayChart(std::filesystem::path(file.fileName().toStdWString()));
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        const auto contour = std::find_if(chart.features.begin(),chart.features.end(),[&](const enc::DayFeature& f) {
            return f.object == enc::DayObject::DepthContour && f.objectIndex >= 0 &&
                   chart.objects[f.objectIndex].recordId == 572;
        });
        QVERIFY(contour != chart.features.end() && !contour->lines.empty());
        const auto* group = sounding1854(chart);
        QVERIFY(group);
        QCOMPARE(group->points[0].depth, -1.2);
        QCOMPARE(group->points[1].depth, 0.0);
        QVERIFY(group->quality == std::vector<int>({3, 4}));
        QVERIFY(group->technique == std::vector<int>({6, 7}));
        QVERIFY(group->status == std::vector<int>({18}));
    }

    // 可选的 NOAA 基础单元：固定文件指纹，独立核对三种会改变测深符号的属性。
    void externalSoundingAttributes_data()
    {
        QTest::addColumn<QString>("cell");
        QTest::addColumn<QByteArray>("digest");
        QTest::addColumn<QPointF>("position");
        QTest::addColumn<double>("depth");
        QTest::addColumn<QString>("attribute");
        QTest::addColumn<int>("code");
        QTest::newRow("swept") << QString("US2EC02M") << QByteArray("0a0664e16d5cabf53d34614bcf0b8102a37c0b36ae927bbecb6b1507515ce960")
            << QPointF(-77.5905699, 33.9513279) << 18.2 << QString("TECSOU") << 6;
        QTest::newRow("quality") << QString("US2EC01M") << QByteArray("e4149b378cd0585f292bfefb23ef5de89408e5ab6a2592c0cd122a2424c01a78")
            << QPointF(-75.3020040, 24.2110540) << 7.3 << QString("QUASOU") << 9;
        QTest::newRow("status") << QString("US1GC09M") << QByteArray("77f5ccb61b055964c696c0570d9aab20ed4fd1e41e17a26498f9bcb027713831")
            << QPointF(-96.9261152, 20.9182982) << 8.2 << QString("STATUS") << 18;
    }

    // 测试只打开临时目录中的固定基础文件，不受样本旁边后续更新的影响。
    void externalSoundingAttributes()
    {
        QFETCH(QString, cell);
        QFETCH(QByteArray, digest);
        QFETCH(QPointF, position);
        QFETCH(double, depth);
        QFETCH(QString, attribute);
        QFETCH(int, code);
        const auto directory = qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY");
        if (directory.isEmpty())
            QSKIP("Set ENC_TEST_CELL_DIRECTORY to check the external NOAA references.");
        const auto name = cell + ".000";
        QFile original(QDir(directory).filePath(name));
        if (!original.exists())
            QSKIP("The external NOAA reference is unavailable.");
        QVERIFY(original.open(QIODevice::ReadOnly));
        if (QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256).toHex() != digest)
            QSKIP("The external NOAA reference differs from the recorded edition.");
        original.close();
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto base = scratch.filePath(name);
        QVERIFY(original.copy(base));
        const auto chart = enc::readDayChart(std::filesystem::path(base.toStdWString()));
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        for (const auto& group : chart.soundings) {
            for (const auto& point : group.points) {
                if (matches(point.position, position.x(), position.y())) {
                    QCOMPARE(point.depth, depth);
                    const auto& codes = attribute == "TECSOU" ? group.technique :
                                        attribute == "QUASOU" ? group.quality : group.status;
                    QVERIFY(std::find(codes.begin(), codes.end(), code) != codes.end());
                    return;
                }
            }
        }
        QFAIL("Expected sounding was missing.");
    }
};

QTEST_APPLESS_MAIN(DepthReaderTest)
#include "depth_reader_test.moc"
