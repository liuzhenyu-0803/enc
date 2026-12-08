// 以 IHO S-64 Display Base 的真实几何及水深区核对碍航物和岩礁的读取。
#include <enc/day_chart.h>
#include "../sdk/qt/geo_path.h"

#include <QDir>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

namespace {

// 用类别和 RCID 对照 OGR 导出；OGR 层内的行号不是源记录号。
const enc::Obstruction* lookup(const enc::DayChart& chart, const char* objectClass, int rcid)
{
    for (const auto& obstruction : chart.obstructions) {
        const auto& info = chart.objects.at(obstruction.objectIndex);
        if (info.objectClass == objectClass && info.recordId == rcid)
            return &obstruction;
    }
    return nullptr;
}

// 与官方单元中导出的十进制度坐标比较。
bool at(enc::GeoPoint point, double lon, double lat)
{
    return std::abs(point.lon - lon) < 1e-8 && std::abs(point.lat - lat) < 1e-8;
}

} // namespace

// 分开检查两个点、一条边及一个面的身份、拓扑、缺失值和相交水域。
class ObstructionReaderTest final : public QObject {
    Q_OBJECT
private slots:
    // Ferry Point 面的反向边保留要素次序；GL 点线的内部线段按原空间边方向读取。
    void ferryPointReversedEdge()
    {
        const auto chart = enc::readDayChart(std::filesystem::u8path(ENC_UPDATE_FIXTURE_DIR) / "US5BALBA.000");
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        const auto* area = lookup(chart, "OBSTRN", 328);
        QVERIFY(area);
        QCOMPARE(area->edges.size(), std::size_t{6});
        const enc::HazardEdge* reversed = nullptr;
        const enc::HazardEdge* shared = nullptr;
        for (const auto& edge : area->edges) {
            if (edge.recordId == 50) shared = &edge;
            if (edge.reversed) {
                QVERIFY(!reversed);
                reversed = &edge;
            }
        }
        // 岸线和碍航物反向使用同一空间边。只有内部段共用优先级，两端连接线各自判定。
        QVERIFY(shared && !shared->reversed && shared->startNode != shared->endNode);
        bool oppositeCoast = false;
        for (const auto& feature : chart.features) {
            if (feature.object != enc::DayObject::Coastline) continue;
            for (const auto& line : feature.lineEdges)
                for (const auto& edge : line)
                    if (edge.recordId == shared->recordId && edge.reversed &&
                        edge.startNode == shared->endNode && edge.endNode == shared->startNode)
                        oppositeCoast = true;
        }
        QVERIFY(oppositeCoast);
        QVERIFY(reversed);
        QCOMPARE(reversed->recordId, 907);
        const auto& points = reversed->points;
        QCOMPARE(points.size(), std::size_t{8});
        QVERIFY(at(points[1], -76.5798231, 39.2159029));
        QVERIFY(at(points[6], -76.5805681, 39.2160599));

        using namespace enc::qt;
        QPainterPath dashes;
        geo::appendDashEdge(dashes, points, reversed->reversed, OverlayProjection::Geographic, points[0].lon);
        const auto pieces = dashes.toSubpathPolygons();
        QCOMPARE(pieces.size(), 3);
        const auto projected = [&](int index) { return QPointF(points[index].lon, -points[index].lat); };
        QCOMPARE(pieces[0].size(), 2);
        QCOMPARE(pieces[0].front(), projected(0));
        QCOMPARE(pieces[0].back(), projected(1));
        QCOMPARE(pieces[1].size(), 6);
        for (int i = 0; i < pieces[1].size(); ++i)
            QCOMPARE(pieces[1][i], projected(6 - i));
        QCOMPARE(pieces[2].size(), 2);
        QCOMPARE(pieces[2].front(), projected(6));
        QCOMPARE(pieces[2].back(), projected(7));
    }

    // NOAA 第 32 版的四个点通过 RCNM=120 取位置质量，四个节点均标为 QUAPOS=4。
    void connectedNodeObstructions()
    {
        const QDir samples(qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY"));
        QFile source(samples.filePath("US3WA03M.000"));
        if (qEnvironmentVariableIsEmpty("ENC_TEST_CELL_DIRECTORY") || !source.open(QIODevice::ReadOnly))
            QSKIP("未提供 NOAA US3WA03M 测试单元");
        if (QCryptographicHash::hash(source.readAll(), QCryptographicHash::Sha256).toHex()
                != "b46d137000be5bf9f7c468a4534a7d9e28066b3b4b23b3a48bad8524101d69e1")
            QSKIP("源记录以第 32 版核对");
        source.close();
        QTemporaryDir isolated;
        QVERIFY(isolated.isValid());
        const auto base = QDir(isolated.path()).filePath("US3WA03M.000");
        QVERIFY(source.copy(base));
        const auto chart = enc::readDayChart(std::filesystem::u8path(base.toUtf8().toStdString()));
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        const enc::GeoPoint positions[] = {{-124.5308611, 46.5618333}, {-124.0795, 46.5708611},
                                           {-124.1977222, 46.5681389}, {-124.2084444, 46.5681111}};
        for (int i = 0; i < 4; ++i) {
            const auto* item = lookup(chart, "OBSTRN", 61 + i);
            QVERIFY(item);
            QVERIFY(at(item->position, positions[i].lon, positions[i].lat));
            QCOMPARE(item->positionQuality, 4);
        }
    }

    // 四处实物均在同一片 10 至 30 米水深区，邻近水域没有误关联。
    void displayBase()
    {
        const auto dir = qEnvironmentVariable("ENC_S64_DISPLAY_DIR", QStringLiteral(ENC_S64_DEFAULT_DIR));
        const auto file = QDir(dir).filePath("Base/ENC_ROOT/AA5DBASE.000");
        if (!QFileInfo::exists(file) && !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") != 1)
            QSKIP("未提供 IHO S-64 Display Base 样本");
        const auto chart = enc::readDayChart(std::filesystem::u8path(file.toUtf8().toStdString()));
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        QCOMPARE(chart.obstructions.size(), std::size_t{11});
        const auto* point = lookup(chart, "OBSTRN", 89);
        const auto* rock = lookup(chart, "UWTROC", 88);
        const auto* line = lookup(chart, "OBSTRN", 96);
        const auto* area = lookup(chart, "OBSTRN", 74);
        for (const auto* item : {point, rock, line, area}) {
            QVERIFY(item);
            QCOMPARE(item->waters.size(), std::size_t{1});
            const auto& water = item->waters.front();
            QVERIFY(water.objectClass == "DEPARE" && water.recordId == 111 && water.underlying);
            QVERIFY(water.depthMin == 10 && water.depthMax == 30);
            QVERIFY(item->kind == (item == rock ? enc::HazardKind::Rock : enc::HazardKind::Obstruction));
        }
        QVERIFY(point->geometry == enc::HazardGeometry::Point && point->areas.empty() && point->edges.empty());
        QVERIFY(at(point->position, 9.8392347, 10.0120608));
        QVERIFY(point->depth == 10 && point->waterLevel == 1 && point->scaleMinimum == 200000);
        QVERIFY(rock->geometry == enc::HazardGeometry::Point && rock->areas.empty() && rock->edges.empty());
        QVERIFY(at(rock->position, 9.8466215, 10.0120608));
        QVERIFY(!rock->depth && rock->waterLevel == 2 && rock->scaleMinimum == 200000);
        QVERIFY(line->geometry == enc::HazardGeometry::Line && line->areas.empty());
        QVERIFY(!line->depth && line->waterLevel == 7 && line->scaleMinimum == 0);
        QCOMPARE(line->edges.size(), std::size_t{1});
        const auto& edge = line->edges.front();
        QCOMPARE(edge.points.size(), std::size_t{2});
        QVERIFY(at(edge.points.front(), 9.8762943, 10.0102573));
        QVERIFY(at(edge.points.back(), 9.8835837, 10.0102573));
        QVERIFY(at(line->position, 9.8799390, 10.0102573));
        QVERIFY(area->geometry == enc::HazardGeometry::Area && area->category == 10);
        QVERIFY(!area->depth && area->waterLevel == 0 && area->scaleMinimum == 0);
        QCOMPARE(area->areas.size(), std::size_t{1});
        QCOMPARE(area->areas.front().outer.size(), std::size_t{5});
        QCOMPARE(area->edges.size(), std::size_t{1});
        const auto& boundary = area->edges.front().points;
        QCOMPARE(boundary.size(), std::size_t{5});
        QVERIFY(at(boundary.front(), 9.8661585, 10.0064019));
        QVERIFY(at(boundary.back(), 9.8661585, 10.0064019));
    }
};

QTEST_APPLESS_MAIN(ObstructionReaderTest)
#include "obstruction_reader_test.moc"
