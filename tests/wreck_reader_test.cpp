// 以独立导出的 NOAA、IHO 源记录及可控的日期线水域核查沉船读取。
#include <enc/day_chart.h>
#include "../sdk/src/wreck_reader.h"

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
    for (const auto key : {"RCID","PRIM","CATWRK","WATLEV","EXPSOU","SCAMIN"}) {
        OGRFieldDefn field(key, OFTInteger);
        definition->AddFieldDefn(&field);
    }
    for (const auto key : {"NAME_RCID","NAME_RCNM","MASK","ORNT"}) {
        OGRFieldDefn field(key, OFTIntegerList);
        definition->AddFieldDefn(&field);
    }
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
        enc::s57::WreckReader reader(chart);
        reader.append(*makeFeature("WRECKS", 1, 1, "POINT(-179.25 0)"));
        reader.append(*makeFeature("WRECKS", 2, 1, "POINT(179.9 0)"));
        reader.append(*makeFeature("WRECKS", 3, 1, "POINT(179.5 0)"));
        reader.append(*makeFeature("WRECKS", 4, 1, "POINT(0 0)"));
        reader.append(*makeFeature("WRECKS", 5, 3, "POLYGON((178 -1,179 -1,179 1,178 1,178 -1))"));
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
};

QTEST_APPLESS_MAIN(WreckReaderTest)
#include "wreck_reader_test.moc"
