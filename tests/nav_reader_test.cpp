// 使用巴尔的摩港原始交换集核对实际航标、灯质及更新后的源要素身份。
#include <enc/day_chart.h>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <cmath>
#include <set>

namespace {

// 取固定 NOAA 港图，正式 SDK 会应用同目录的全部连续更新。
QString westCell()
{
    return QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath("US5BALBA.000");
}

// 正式 SDK 接受本地路径，保留测试临时文件夹可能包含的非 ASCII 字符。
enc::DayChart read(const QString& path)
{
    return enc::readDayChart(std::filesystem::u8path(path.toUtf8().toStdString()));
}

// 以独立 ogrinfo 确定的类别和记录号定位，不假定 SDK 的遍历顺序。
int indexOf(const enc::DayChart& chart, std::string_view type, int record)
{
    const auto it = std::find_if(chart.objects.begin(), chart.objects.end(), [&](const auto& item) {
        return item.objectClass == type && item.recordId == record;
    });
    return it == chart.objects.end() ? -1 : static_cast<int>(it - chart.objects.begin());
}

// 只覆盖临时测试文件，源交换集始终只读。
bool writeCopy(const QString& path, const QByteArray& bytes)
{
    QFile output(path);
    return output.open(QIODevice::WriteOnly | QIODevice::Truncate) && output.write(bytes) == bytes.size();
}

} // namespace

// 核对 GDAL 层、实际要素属性、同位点和逐段几何索引之间的映射。
class NavReaderTest final : public QObject {
    Q_OBJECT
private slots:
    // 保留同位浮标与灯光的不同身份、原始灯质及图幅限定的显示比例尺。
    void buoyAndLightSharePosition()
    {
        const auto chart = read(westCell());
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        QCOMPARE(chart.navPoints.size(), std::size_t{36});
        const int buoy = indexOf(chart, "BOYLAT", 13);
        const int light = indexOf(chart, "LIGHTS", 32);
        const int sector = indexOf(chart, "LIGHTS", 22);
        QVERIFY(buoy >= 0 && light >= 0 && sector >= 0 && light != buoy);
        const auto& mark = chart.objects.at(buoy);
        QVERIFY(mark.name == "Curtis Bay Channel Lighted Buoy 13");
        QVERIFY(mark.attribute("BOYSHP") == "4");
        QVERIFY(mark.attribute("CATLAM") == "1");
        QVERIFY(mark.attribute("COLOUR") == "4");
        const auto& lamp = chart.objects.at(light);
        QVERIFY(lamp.name.empty() && lamp.attribute("CATLIT").empty());
        QVERIFY(lamp.attribute("LITCHR") == "4");
        QVERIFY(lamp.attribute("SIGGRP") == "(1)");
        QVERIFY(lamp.attribute("SIGPER") == "1");
        QVERIFY(lamp.attribute("SIGSEQ") == "00.3+(00.7)");
        QVERIFY(chart.objects.at(sector).attribute("COLOUR") == "1,4");
        QVERIFY(chart.objects.at(sector).attribute("SECTR1") == "268.7");
        QVERIFY(chart.objects.at(sector).attribute("SECTR2") == "269.4");
        for (const int index : {buoy, light}) {
            const auto it = std::find_if(chart.navPoints.begin(), chart.navPoints.end(),
                                         [=](const auto& point) { return point.objectIndex == index; });
            QVERIFY(it != chart.navPoints.end());
            QVERIFY(std::abs(it->position.lon + 76.5797746) < 1e-8);
            QVERIFY(std::abs(it->position.lat - 39.2089213) < 1e-8);
            QCOMPARE(it->scaleMinimum, 29999);
        }
    }

    // 沿岸图内同一孤立节点上有安全水域浮标、球形顶标和摩尔斯灯三个要素。
    void safeWaterBuoyWithTopmark()
    {
        const auto path = QDir(QStringLiteral(ENC_QUILT_FIXTURE_DIR))
                              .filePath("US3MD1AA/ENC_ROOT/US3MD1AA/US3MD1AA.000");
        const auto chart = read(path);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        const int buoy = indexOf(chart, "BOYSAW", 256);
        const int top = indexOf(chart, "TOPMAR", 578);
        const int light = indexOf(chart, "LIGHTS", 310);
        QVERIFY(buoy >= 0 && top >= 0 && light >= 0);
        QVERIFY(chart.objects.at(buoy).name == "Chesapeake Channel Lighted Buoy CR");
        QVERIFY(chart.objects.at(buoy).attribute("COLOUR") == "3,1");
        QVERIFY(chart.objects.at(top).attribute("TOPSHP") == "3");
        QVERIFY(chart.objects.at(light).attribute("SIGGRP") == "(A)");
        QVERIFY(chart.objects.at(light).attribute("LITCHR") == "12");
        QVERIFY(chart.objects.at(light).attribute("SIGPER") == "8");
        std::set<int> colocated;
        for (const auto& point : chart.navPoints) {
            if (std::abs(point.position.lon + 76.4149556) < 1e-8 &&
                std::abs(point.position.lat - 38.6492945) < 1e-8)
                colocated.insert(point.objectIndex);
        }
        const std::set<int> expected{buoy, top, light};
        QVERIFY(colocated == expected);
    }

    // 验证几何片段均有唯一可追溯的源记录，且更新删除的面不再出现在查询数据中。
    void updatedGeometriesReferenceSource()
    {
        const auto chart = read(westCell());
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        std::set<std::pair<std::string, int>> seen;
        for (const auto& obj : chart.objects)
            QVERIFY(seen.emplace(obj.objectClass, obj.recordId).second);
        for (const auto& item : chart.features)
            QVERIFY(item.objectIndex >= 0 && static_cast<std::size_t>(item.objectIndex) < chart.objects.size());
        for (const auto& group : chart.soundings)
            QVERIFY(group.objectIndex >= 0 && chart.objects.at(group.objectIndex).objectClass == "SOUNDG");
        const int contour = indexOf(chart, "DEPCNT", 480);
        const int area = indexOf(chart, "DEPARE", 1876);
        const int depth = indexOf(chart, "SOUNDG", 1877);
        QVERIFY(contour >= 0 && area >= 0 && depth >= 0);
        QVERIFY(indexOf(chart, "DEPARE", 366) == -1);
        QVERIFY(chart.objects.at(area).attribute("DRVAL1") == "15.2");
        QVERIFY(chart.objects.at(area).attribute("DRVAL2") == "18.2");
        QVERIFY(chart.objects.at(depth).attribute("SORIND") == "US,US,graph,DD-42806");
        QVERIFY(std::any_of(chart.features.begin(), chart.features.end(), [=](const auto& part) {
            return part.objectIndex == contour && part.positionQuality == 4 && part.contourDepth == 1.8;
        }));
    }

    // S-57 DSSI_AALL=1 对应 Latin-1；改写副本中的单个字符和 FSPT 掩码检查编码及可见性。
    void lexicalLevelAndMask()
    {
        QFile source(westCell());
        QVERIFY(source.open(QIODevice::ReadOnly));
        auto bytes = source.readAll();
        const QByteArray name("Curtis Bay Channel Lighted Buoy 13");
        QCOMPARE(bytes.count(name), 1);
        bytes[bytes.indexOf(name)] = char(0xc9);
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const auto filename = scratch.filePath("US5BALBA.000");
        QVERIFY(writeCopy(filename, bytes));
        auto chart = read(filename);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        const int index = indexOf(chart, "BOYLAT", 13);
        QVERIFY(index >= 0);
        QVERIFY(chart.objects.at(index).name == u8"Éurtis Bay Channel Lighted Buoy 13");
        // 指向灯 32 的 FFPT 后紧跟浮标 13 的唯一 FSPT，将 MASK 从 255 改为 1。
        const auto end = QByteArray::fromHex("260270a60f001ffb021f1e6e0d000000ffffff1e");
        QCOMPARE(bytes.count(end), 1);
        bytes[bytes.indexOf(end) + end.size() - 2] = 1;
        QVERIFY(writeCopy(filename, bytes));
        chart = read(filename);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        QVERIFY(indexOf(chart, "BOYLAT", 13) == -1);
        QVERIFY(indexOf(chart, "LIGHTS", 32) >= 0);
    }
};

QTEST_APPLESS_MAIN(NavReaderTest)
#include "nav_reader_test.moc"
