// 以独立导出的 NOAA、IHO 源记录及可控的日期线水域核查沉船读取。
#include <enc/day_chart.h>
#include "../sdk/src/hazard_reader.h"

#include <QDir>
#include <QtTest>

#include <algorithm>
#include <cmath>

namespace {

// 按源记录号匹配，避免将 GDAL 层序号或容器次序当成 RCID。
const enc::Wreck* findWreck(const enc::DayChart& chart, int id)
{
    for (const auto& wreck : chart.wrecks) {
        const auto& obj = chart.objects.at(wreck.objectIndex);
        if (obj.objectClass == "WRECKS" && obj.recordId == id)
            return &wreck;
    }
    return nullptr;
}

// 构造空间关系测试使用的少量 S-57 字段，保留 OGR 的真实几何运算。
OGRFeatureUniquePtr makeFeature(const char* name, int id, int primitive, const char* wkt)
{
    auto* definition = new OGRFeatureDefn(name);
    for (const auto key : {"RCID","PRIM","CATWRK","CATOBS","WATLEV","EXPSOU","SCAMIN"}) {
        OGRFieldDefn field(key, OFTInteger);
        definition->AddFieldDefn(&field);
    }
    for (const auto key : {"NAME_RCID","NAME_RCNM","MASK","ORNT"}) {
        OGRFieldDefn field(key, OFTIntegerList);
        definition->AddFieldDefn(&field);
    }
    OGRFieldDefn depth("VALSOU", OFTReal);
    definition->AddFieldDefn(&depth);
    OGRFeatureUniquePtr f(OGRFeature::CreateFeature(definition));
    f->SetField("RCID", id);
    f->SetField("PRIM", primitive);
    const int kind = primitive == 1 ? 110 : 130, visible = 2, forward = 1;
    f->SetField("NAME_RCID", 1, &id);
    f->SetField("NAME_RCNM", 1, &kind);
    f->SetField("MASK", 1, &visible);
    f->SetField("ORNT", 1, &forward);
    OGRGeometry* geometry = nullptr;
    if (OGRGeometryFactory::createFromWkt(wkt, nullptr, &geometry) != OGRERR_NONE ||
        !geometry || f->SetGeometryDirectly(geometry) != OGRERR_NONE)
        throw std::runtime_error("无法构造测试几何");
    return f;
}

} // namespace

// 核对属性的缺失和零值、空间边归属以及邻接水域的来源。
class WreckReaderTest final : public QObject {
    Q_OBJECT
private slots:
    // 扩展前 SDK 调用方可按字段顺序构造沉船，并省略新增字段。
    void existingAggregate()
    {
        enc::Wreck previous{{9.5, 10.2}, {}, {}, 3.5, 1, 2, 3, 4, 500, 6, {7}, {8}, {9}, {}};
        QVERIFY(previous.kind == enc::HazardKind::Wreck && previous.geometry == enc::HazardGeometry::Point);
        QVERIFY(previous.depth == 3.5 && previous.position.lon == 9.5 && previous.objectIndex == 6);
        QVERIFY(enc::Obstruction{}.kind == enc::HazardKind::Obstruction);
    }

    // 港图更新 3 后，3.1 米沉船落在 1.8 至 3.6 米水域；不应吸附到附近更深航道。
    void baltimore()
    {
        const auto chart = enc::readDayChart(std::filesystem::u8path(ENC_UPDATE_FIXTURE_DIR) / "US5BALBA.000");
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        const auto* w = findWreck(chart, 352);
        QVERIFY(w && w->areas.empty() && w->edges.empty());
        QVERIFY(std::abs(w->position.lon + 76.5779364) < 1e-8);
        QVERIFY(std::abs(w->position.lat - 39.2159234) < 1e-8);
        QVERIFY(w->depth == 3.1 && w->category == 1 && w->waterLevel == 3 && w->exposition == 1);
        QVERIFY(w->quality == std::vector<int>{6} && w->technique == std::vector<int>{3});
        QCOMPARE(w->scaleMinimum, 29999);
        QCOMPARE(w->waters.size(), std::size_t{1});
        const auto& water = w->waters.front();
        QVERIFY(water.objectClass == "DEPARE" && water.recordId == 373 && water.underlying);
        QVERIFY(water.depthMin == 1.8 && water.depthMax == 3.6);
    }

    // IHO Base 的两点和一面独立核对未知水深、十米水深、几何边与源身份。
    void displayBase()
    {
        const auto dir = qEnvironmentVariable("ENC_S64_DISPLAY_DIR", QStringLiteral(ENC_S64_DEFAULT_DIR));
        const auto file = QDir(dir).filePath("Base/ENC_ROOT/AA5DBASE.000");
        if (!QFileInfo::exists(file) && !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") != 1)
            QSKIP("未提供 IHO S-64 Display Base 样本");
        const auto chart = enc::readDayChart(std::filesystem::u8path(file.toUtf8().toStdString()));
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        QCOMPARE(chart.wrecks.size(), std::size_t{3});
        for (int id : {77,112,113}) {
            const auto* w = findWreck(chart, id);
            QVERIFY(w);
            QCOMPARE(w->scaleMinimum, 200000);
            QCOMPARE(w->waters.size(), std::size_t{1});
            const auto& water = w->waters.front();
            QVERIFY(water.objectClass == "DEPARE" && water.recordId == 111 && water.underlying);
            QVERIFY(water.depthMin == 10 && water.depthMax == 30);
            if (id == 113) {
                QVERIFY(w->waterLevel == 3 && w->depth == 10 && w->areas.empty());
            } else {
                QVERIFY(w->waterLevel == 2 && w->category == 2 && !w->depth);
                QVERIFY(w->areas.empty() == (id == 112));
            }
        }
        const auto& area = *findWreck(chart, 77);
        QCOMPARE(area.areas.size(), std::size_t{1});
        QCOMPARE(area.areas.front().outer.size(), std::size_t{5});
        QCOMPARE(area.edges.size(), std::size_t{1});
        QCOMPARE(area.edges.front().points.size(), std::size_t{5});
        QVERIFY(area.position.lon > 9.8613 && area.position.lon < 9.8712);
        QVERIFY(area.position.lat > 10.0117 && area.position.lat < 10.0147);
    }

    // 跨日界线的疏浚区包含洞；验证洞内、洞边、远方和面贴边四种空间关系。
    void preciseWaterIntersections()
    {
        enc::DayChart chart;
        enc::s57::HazardReader reader(chart);
        reader.append(*makeFeature("WRECKS", 1, 1, "POINT(-179.25 0)"), enc::HazardKind::Wreck);
        reader.append(*makeFeature("WRECKS", 2, 1, "POINT(179.9 0)"), enc::HazardKind::Wreck);
        reader.append(*makeFeature("WRECKS", 3, 1, "POINT(179.5 0)"), enc::HazardKind::Wreck);
        reader.append(*makeFeature("WRECKS", 4, 1, "POINT(0 0)"), enc::HazardKind::Wreck);
        reader.append(*makeFeature("WRECKS", 5, 3, "POLYGON((178 -1,179 -1,179 1,178 1,178 -1))"), enc::HazardKind::Wreck);
        reader.index();
        reader.associate(*makeFeature("DRGARE", 17, 3,
            "POLYGON((179 -2,-179 -2,-179 2,179 2,179 -2),"
            "(179.5 -0.5,179.5 0.5,-179.5 0.5,-179.5 -0.5,179.5 -0.5))"));
        reader.associate(*makeFeature("UNSARE", 23, 3, "POLYGON((179.7 -1,180 -1,180 1,179.7 1,179.7 -1))"));
        const auto& wet = chart.wrecks.at(0).waters;
        QVERIFY(wet.size() == 1 && wet[0].objectClass == "DRGARE" && wet[0].underlying);
        const auto& hole = chart.wrecks.at(1).waters;
        QVERIFY(hole.size() == 1 && hole[0].objectClass == "UNSARE" && !hole[0].depthMin);
        const auto& rim = chart.wrecks.at(2).waters;
        QVERIFY(rim.size() == 1 && rim[0].recordId == 17 && rim[0].underlying);
        QVERIFY(chart.wrecks.at(3).waters.empty());
        const auto& adjacent = chart.wrecks.at(4).waters;
        QVERIFY(adjacent.size() == 1 && adjacent[0].recordId == 17 && !adjacent[0].underlying);
    }

    // 三类障碍共用节点和水域索引；多条线在日界线和共享端点附近仍各取自己的可见边。
    void sharedHazardTopology()
    {
        enc::DayChart chart;
        enc::s57::HazardReader reader(chart);
        reader.append(*makeFeature("WRECKS", 1, 1, "POINT(179 0)"), enc::HazardKind::Wreck);
        auto rock = makeFeature("UWTROC", 2, 1, "POINT(179 0)");
        const int sharedNode = 1;
        rock->SetField("NAME_RCID", 1, &sharedNode);
        rock->SetField("VALSOU", 0.0);
        reader.append(*rock, enc::HazardKind::Rock);
        auto connected = makeFeature("WRECKS", 4, 1, "POINT(10 10)");
        const int connectedKind = 120;
        connected->SetField("NAME_RCID", 1, &sharedNode);
        connected->SetField("NAME_RCNM", 1, &connectedKind);
        reader.append(*connected, enc::HazardKind::Wreck);
        reader.setPointQuality(enc::s57::PointNode::Isolated, sharedNode, 5);
        QVERIFY(!reader.hasPendingPoints(enc::s57::PointNode::Isolated));
        QVERIFY(reader.hasPendingPoints(enc::s57::PointNode::Connected));
        reader.setPointQuality(enc::s57::PointNode::Connected, sharedNode, 4);
        QVERIFY(!reader.hasPendingPoints(enc::s57::PointNode::Connected));
        QCOMPARE(chart.wrecks[0].positionQuality, 5);
        QCOMPARE(chart.obstructions[0].positionQuality, 5);
        QCOMPARE(chart.wrecks[1].positionQuality, 4);
        QVERIFY(chart.obstructions[0].depth == 0.0 && !chart.wrecks[0].depth);

        auto line = makeFeature("OBSTRN", 3, 2,
            "MULTILINESTRING((179 0,-179 0,-179 5),(-179 5,-178 6),(-178 6,-178 7))");
        const int ids[] = {11, 12, 13, 14}, kinds[] = {130, 130, 130, 130};
        const int masks[] = {2, 1, 2, 1}, orientations[] = {2, 1, 1, 1};
        line->SetField("NAME_RCID", 4, ids);
        line->SetField("NAME_RCNM", 4, kinds);
        line->SetField("MASK", 4, masks);
        line->SetField("ORNT", 4, orientations);
        reader.append(*line, enc::HazardKind::Obstruction);
        QCOMPARE(chart.obstructions.size(), std::size_t{4});
        QVERIFY(reader.edgeRefs.count(12) == 0 && reader.edgeRefs.count(14) == 0);
        reader.appendEdge(11, {{-179, 0}, {179, 0}}, 3, 101, 102);
        reader.appendEdge(13, {{-179, 5}, {-178, 6}}, 0, 103, 104);
        const auto& first = chart.obstructions[1];
        const auto& second = chart.obstructions[2];
        QCOMPARE(first.objectIndex, second.objectIndex);
        QVERIFY(first.edges.size() == 1 && second.edges.size() == 1);
        QCOMPARE(first.edges[0].points.front().lon, 179.0);
        QCOMPARE(first.edges[0].points.back().lon, -179.0);
        QCOMPARE(first.edges[0].positionQuality, 3);
        QCOMPARE(first.edges[0].startNode, 102);
        QCOMPARE(first.edges[0].endNode, 101);
        QCOMPARE(std::abs(first.position.lon), 180.0);
        QCOMPARE(first.position.lat, 0.0);
        QCOMPARE(second.edges[0].positionQuality, 0);
        QCOMPARE(second.edges[0].startNode, 103);
        QCOMPARE(second.edges[0].endNode, 104);
        reader.index();
        reader.associate(*makeFeature("DEPARE", 20, 3, "POLYGON((-179.8 -1,-179.2 -1,-179.2 1,-179.8 1,-179.8 -1))"));
        QVERIFY(first.waters.size() == 1 && first.waters[0].underlying);
        QVERIFY(second.waters.empty() && chart.obstructions[0].waters.empty() && chart.wrecks[0].waters.empty());
        reader.discardMaskedLines();
        QCOMPARE(chart.obstructions.size(), std::size_t{3});
    }
};

QTEST_APPLESS_MAIN(WreckReaderTest)
#include "wreck_reader_test.moc"
