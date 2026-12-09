// 以独立导出的 NOAA、IHO 源记录及可控的日期线水域核查沉船读取。
#include <enc/day_chart.h>
#include "../sdk/src/hazard_reader.h"
#include "../sdk/src/senc_coordinates.h"

#include <QDir>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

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
        QVERIFY(!previous.portrayalWaters.has_value());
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
        QVERIFY(w->portrayalWaters && w->portrayalWaters->size()==1);
        QCOMPARE(w->portrayalWaters->front().recordId,373);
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
            QVERIFY(w->portrayalWaters && w->portrayalWaters->size()==1);
            QCOMPARE(w->portrayalWaters->front().recordId,111);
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
        // 这个人为构造的面原始范围为 [-179,179]。原版的源框粗筛在建网前排除 -179.25。
        QVERIFY(chart.wrecks[0].portrayalWaters && chart.wrecks[0].portrayalWaters->empty());
        QVERIFY(chart.wrecks[1].portrayalWaters && chart.wrecks[1].portrayalWaters->empty());
        QVERIFY(chart.wrecks[4].portrayalWaters && chart.wrecks[4].portrayalWaters->empty());
        QVERIFY(hole.size() == 1 && hole[0].objectClass == "UNSARE" && !hole[0].depthMin);
        const auto& rim = chart.wrecks.at(2).waters;
        QVERIFY(rim.size() == 1 && rim[0].recordId == 17 && rim[0].underlying);
        QVERIFY(chart.wrecks.at(3).waters.empty());
        const auto& adjacent = chart.wrecks.at(4).waters;
        QVERIFY(adjacent.size() == 1 && adjacent[0].recordId == 17 && !adjacent[0].underlying);
    }

    // 逐条对照原版程序实际生成的 SENC 三角网，以全单元 FID 关联到双方的源对象。
    void realSencWaters_data()
    {
        QTest::addColumn<QString>("cell");
        QTest::addColumn<double>("density");
        for (const char* name:{"US5BALBA","AA5DBASE","AA5OTHER"}) {
            QTest::newRow(qPrintable(QString("%1-full").arg(name))) << QString(name) << 0.;
            QTest::newRow(qPrintable(QString("%1-screen").arg(name))) << QString(name) << (3072./312.);
        }
    }
    void realSencWaters()
    {
        QFETCH(QString,cell);
        QFETCH(double,density);
        const auto dir=qEnvironmentVariable("ENC_S64_DISPLAY_DIR",QStringLiteral(ENC_S64_DEFAULT_DIR));
        const auto file=cell=="US5BALBA" ? QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath(cell+".000") :
            QDir(dir).filePath((cell=="AA5DBASE"?"Base":"Other")+QString("/ENC_ROOT/")+cell+".000");
        if (cell!="US5BALBA" && !QFileInfo::exists(file) && !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL")!=1) QSKIP("未提供 IHO S-64 样本");
        const auto chart=enc::readDayChart(std::filesystem::u8path(file.toStdString()),{},{density});
        QVERIFY2(chart.error.empty(),chart.error.c_str());
        QFile input(QFINDTESTDATA("data/portrayal-reference/associated-waters.csv"));
        QVERIFY(input.open(QIODevice::ReadOnly));
        std::map<int,std::pair<std::string,int>> expected;
        while (!input.atEnd()) {
            const auto row=input.readLine().trimmed().split(',');
            if (row.size()==5 && row[0]==cell.toUtf8())
                expected[row[2].toInt()]={row[3].toStdString(),row[4].toInt()};
        }
        QCOMPARE(expected.size(),cell=="US5BALBA" ? std::size_t{36} : std::size_t{14});
        std::set<int> checked;
        const auto check=[&](const enc::UnderwaterHazard& item) {
            const int fid=int(chart.objects.at(item.objectIndex).sourceOrder);
            QVERIFY(expected.count(fid) && item.portrayalWaters.has_value());
            const auto& reference=expected.at(fid);
            QCOMPARE(item.portrayalWaters->size(),std::size_t(reference.second>=0));
            if (reference.second>=0) {
                const auto& chosen=item.portrayalWaters->front();
                QCOMPARE(chosen.objectClass,reference.first);
                const auto water=std::find_if(chart.objects.begin(),chart.objects.end(),[&](const auto& object) {
                    return object.objectClass==chosen.objectClass && object.recordId==chosen.recordId;
                });
                QVERIFY(water!=chart.objects.end());
                QCOMPARE(water->sourceOrder,std::int64_t(reference.second));
            }
            checked.insert(fid);
        };
        for (const auto& item:chart.wrecks) check(item);
        for (const auto& item:chart.obstructions) check(item);
        QCOMPARE(checked.size(),expected.size());
    }

    // 整条记录的参考点落在凹面缺口内。两个覆盖该点的水域里最早的 SENC 对象获选，
    // 与当前 GDAL 图层的遍历次序无关，完整交集仍只保留真正与凹面相交的水域。
    void concaveAssociationAndOrder()
    {
        enc::DayChart chart;
        enc::s57::HazardReader reader(chart);
        reader.append(*makeFeature("WRECKS",1,3,
            "POLYGON((0 0,4 0,4 1,1 1,1 3,4 3,4 4,0 4,0 0))"),enc::HazardKind::Wreck);
        reader.append(*makeFeature("UWTROC",2,1,"POINT(2 2)"),enc::HazardKind::Rock);
        reader.append(*makeFeature("OBSTRN",3,1,"POINT(9 9)"),enc::HazardKind::Obstruction);
        reader.index();
        auto water=[&](const char* layer,int id,int fid,const char* geometry) {
            auto feature=makeFeature(layer,id,3,geometry);
            feature->SetFID(fid);
            reader.associate(*feature);
        };
        const char* gap="POLYGON((1.5 1.5,2.5 1.5,2.5 2.5,1.5 2.5,1.5 1.5))";
        water("UNSARE",8,0,gap);
        water("DEPARE",9,3,"POLYGON((0 1,0.75 1,0.75 3,0 3,0 1))");
        water("DEPARE",10,30,gap);
        water("DRGARE",11,20,gap);
        water("DEPARE",12,40,gap);
        for (const auto* item:std::array<const enc::UnderwaterHazard*,2>{&chart.wrecks[0],&chart.obstructions[0]}) {
            QVERIFY(item->portrayalWaters && item->portrayalWaters->size()==1);
            QCOMPARE(item->portrayalWaters->front().objectClass,std::string("DRGARE"));
            QCOMPARE(item->portrayalWaters->front().recordId,11);
        }
        QCOMPARE(chart.wrecks.front().waters.size(),std::size_t{1});
        QCOMPARE(chart.wrecks.front().waters.front().recordId,9);
        QCOMPARE(chart.obstructions[0].waters.size(),std::size_t{4});
        QVERIFY(chart.obstructions[1].portrayalWaters && chart.obstructions[1].portrayalWaters->empty());
    }

    // 独立生成两档 SENC。用固定经纬度复验简化前后的真实水域，以及落在 S-64 顶点和边线的查询。
    void sencBoundaryDensity_data()
    {
        QTest::addColumn<QString>("cell");
        QTest::addColumn<int>("lod");
        for (const auto* name : {"US5BALBA", "AA5DBASE"})
            for (int lod : {0, 2})
                QTest::newRow(qPrintable(QString("%1-lod%2").arg(name).arg(lod))) << QString(name) << lod;
    }
    void sencBoundaryDensity()
    {
        QFETCH(QString,cell);
        QFETCH(int,lod);
        const bool baltimore=cell=="US5BALBA";
        const auto dir=qEnvironmentVariable("ENC_S64_DISPLAY_DIR",QStringLiteral(ENC_S64_DEFAULT_DIR));
        const auto path=baltimore ? QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath(cell+".000")
                                  : QDir(dir).filePath("Base/ENC_ROOT/AA5DBASE.000");
        if (!baltimore && !QFileInfo::exists(path) && !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL")!=1) QSKIP("未提供 IHO S-64 样本");
        const auto file=std::filesystem::u8path(path.toUtf8().toStdString());
        const enc::SencBuildSettings build{3072./312.,lod};
        auto chart=enc::readDayChart(file,{},build);
        QVERIFY2(chart.error.empty(),chart.error.c_str());
        enc::s57::HazardReader reader(chart,build);
        const auto first=chart.wrecks.size();
        // 期望值取原版缓存的 FID，和 GDAL 的全单元 FID 核对；RCID 另供物标查询使用。
        struct Probe { const char* wkt; int rawFid, defaultFid; };
        const std::vector<Probe> points=baltimore ? std::vector<Probe>{
            {"POINT(-76.5773321 39.2147716)",379,372}, {"POINT(-76.6008045 39.1518843)",463,-1},
            {"POINT(-76.5772638 39.2244433)",454,431}
        } : std::vector<Probe>{
            {"POINT(10 10)",-1,-1}, {"POINT(9.999999 10.000001)",110,110},
            {"POINT(9.999999 10)",-1,-1}, {"POINT(10 10.000001)",110,110},
            {"POINT(10.000001 10.000001)",-1,-1}
        };
        for (std::size_t i=0;i<points.size();++i)
            reader.append(*makeFeature("WRECKS",int(i)+1,1,points[i].wkt),enc::HazardKind::Wreck);
        reader.index();
        auto data=enc::s57::openCell(enc::s57::findCellFiles(file),true);
        std::map<int,int> waterFids;
        for (const auto name:{"DEPARE","DRGARE"}) {
            auto* layer=data.dataset->GetLayerByName(name);
            if (!layer) continue;
            layer->ResetReading();
            while (auto feature=OGRFeatureUniquePtr(layer->GetNextFeature())) {
                if (feature->GetFieldAsInteger("PRIM")!=3) continue;
                reader.associate(*feature);
                if (std::string_view(name)=="DEPARE")
                    waterFids.emplace(feature->GetFieldAsInteger("RCID"),int(feature->GetFID()));
            }
        }
        for (std::size_t i=0;i<points.size();++i) {
            const auto& selected=chart.wrecks[first+i].portrayalWaters;
            const auto expected=lod==0 ? points[i].rawFid : points[i].defaultFid;
            QVERIFY(selected.has_value());
            QCOMPARE(selected->size(),std::size_t(expected>=0));
            if (expected>=0) {
                QCOMPARE(selected->front().objectClass,std::string("DEPARE"));
                QCOMPARE(waterFids.at(selected->front().recordId),expected);
            }
        }
    }

    // 高纬外包框按墨卡托米取中点。跨日期线的多部件共用完整源范围，中心不必在任何部件内。
    void commonSourceReference()
    {
        enc::DayChart chart;
        enc::s57::HazardReader reader(chart);
        reader.append(*makeFeature("OBSTRN",1,2,"LINESTRING(-2 60,2 80)"),enc::HazardKind::Obstruction);
        reader.append(*makeFeature("OBSTRN",2,2,
            "MULTILINESTRING((179 0,179.2 1),(-179.2 0,-179 1))"),enc::HazardKind::Obstruction);
        reader.index();
        reader.associate(*makeFeature("DEPARE",12,3,
            "POLYGON((-0.1 72,0.1 72,0.1 73,-0.1 73,-0.1 72))"));
        reader.associate(*makeFeature("DEPARE",13,3,
            "POLYGON((179.8 0,-179.8 0,-179.8 1,179.8 1,179.8 0))"));
        QCOMPARE(chart.obstructions.size(),std::size_t{3});
        for (std::size_t i=0;i<chart.obstructions.size();++i) {
            const auto& item=chart.obstructions[i];
            QVERIFY(item.waters.empty());
            QVERIFY(item.portrayalWaters && item.portrayalWaters->size()==1);
            QCOMPARE(item.portrayalWaters->front().recordId,i==0?12:13);
        }
    }

    // 日期线两侧分别建库；仅原始经度确实跨线的单个面才使用两侧合并后的原始范围。
    void sourceDateLineBounds()
    {
        const auto coverage=[](double west,double east) {
            enc::DayChart chart;
            chart.objects.push_back({"M_COVR","",1,{{"CATCOV","1"}}});
            auto& shape=chart.lookupFeatures.emplace_back();
            shape.objectIndex=0;
            shape.areas.push_back({{{west,-1},{east,-1},{east,1},{west,1},{west,-1}},{}});
            return chart;
        };
        QCOMPARE(enc::senc::cellOrigin(coverage(179.75,180))->lon,179.5);
        QCOMPARE(enc::senc::cellOrigin(coverage(-180,-179.75))->lon,-179.5);
        auto chart=coverage(-180,180);
        QCOMPARE(enc::senc::cellOrigin(chart)->lon,0.);
        enc::s57::HazardReader reader(chart);
        for (const auto [id,wkt]:{std::pair{1,"POINT(179.75 0)"},{2,"POINT(-179.75 0)"},{3,"POINT(0 0)"}})
            reader.append(*makeFeature("WRECKS",id,1,wkt),enc::HazardKind::Wreck);
        reader.index();
        const enc::Ring east{{179.5,-1},{180,-1},{180,1},{179.5,1},{179.5,-1}};
        const enc::Ring west{{-180,-1},{-179.5,-1},{-179.5,1},{-180,1},{-180,-1}};
        const enc::Ring crossing{{179.5,-1},{-179.5,-1},{-179.5,1},{179.5,1},{179.5,-1}};
        reader.associate(*makeFeature("DEPARE",10,3,"POLYGON((179.5 -1,180 -1,180 1,179.5 1,179.5 -1))"),
                         [&](int) { return east; });
        reader.associate(*makeFeature("DEPARE",11,3,"POLYGON((-180 -1,-179.5 -1,-179.5 1,-180 1,-180 -1))"),
                         [&](int) { return west; });
        reader.associate(*makeFeature("DEPARE",12,3,"POLYGON((179.5 -1,-179.5 -1,-179.5 1,179.5 1,179.5 -1))"),
                         [&](int) { return crossing; });
        for (int i=0;i<3;++i) {
            const auto& match=chart.wrecks[i].portrayalWaters;
            QVERIFY(match && match->size()==1);
            QCOMPARE(match->front().recordId,10+i);
        }
    }

    // 源面几何足够做精确查询，但 SENC 源边不足以成面时不能把查询结果充作显示水域。
    void missingSencEdges()
    {
        enc::DayChart chart;
        enc::s57::HazardReader reader(chart);
        reader.append(*makeFeature("WRECKS",1,1,"POINT(0.5 0.5)"),enc::HazardKind::Wreck);
        reader.index();
        auto area=makeFeature("DEPARE",7,3,"POLYGON((0 0,1 0,1 1,0 1,0 0))");
        reader.associate(*area,[](int) { return enc::Ring{}; });
        const auto& item=chart.wrecks.front();
        QVERIFY(item.waters.size()==1 && item.portrayalWaters && item.portrayalWaters->empty());
        // 一条引用丢失时，仍保留其余源边能够闭合的轮廓。
        const int ids[]={701,702},order[]={1,1};
        area->SetField("NAME_RCID",2,ids);
        area->SetField("ORNT",2,order);
        reader.associate(*area,[](int id) {
            return id==701 ? enc::Ring{} : enc::Ring{{0,0},{1,0},{1,1},{0,1},{0,0}};
        });
        QVERIFY(item.portrayalWaters && item.portrayalWaters->size()==1);
        QCOMPARE(item.portrayalWaters->front().recordId,7);
    }

    // 直接读图遇到只有负覆盖的单元时，按原版用底层空间记录求参考点。
    void sourceExtentFallback()
    {
        GDALAllRegister();
        auto* driver=GetGDALDriverManager()->GetDriverByName("MEM");
        QVERIFY(driver);
        std::unique_ptr<GDALDataset,decltype(&GDALClose)> source(
            driver->Create("",0,0,0,GDT_Unknown,nullptr),GDALClose);
        QVERIFY(source);
        auto* layer=source->CreateLayer("ConnectedNode",nullptr,wkbPoint,nullptr);
        QVERIFY(layer);
        for (bool hasCoordinates:{false,true}) {
            if (hasCoordinates) {
                OGRFeature node(layer->GetLayerDefn());
                OGRPoint p(179.75,1.);
                node.SetGeometry(&p);
                QCOMPARE(layer->CreateFeature(&node),OGRERR_NONE);
            }
            enc::DayChart chart;
            enc::s57::HazardReader reader(chart);
            reader.append(*makeFeature("WRECKS",1,1,"POINT(179.75 1)"),enc::HazardKind::Wreck);
            reader.index(source.get());
            reader.associate(*makeFeature("DEPARE",7,3,"POLYGON((179.5 0,180 0,180 2,179.5 2,179.5 0))"));
            const auto& item=chart.wrecks.front();
            QVERIFY(item.waters.size()==1 && item.portrayalWaters);
            QCOMPARE(item.portrayalWaters->size(),std::size_t(hasCoordinates));
        }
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
        QVERIFY(reader.edgeRefs.count(12) == 1 && reader.edgeRefs.count(14) == 1);
        reader.appendEdge(14, {{-178, 6}, {-178, 7}}, 0, 104, 105);
        reader.appendEdge(12, {{-179, 0}, {-179, 5}}, 0, 101, 103);
        reader.appendEdge(11, {{-179, 0}, {179, 0}}, 3, 101, 102);
        reader.appendEdge(13, {{-179, 5}, {-178, 6}}, 0, 103, 104);
        reader.finishEdges();
        const auto& first = chart.obstructions[1];
        const auto& second = chart.obstructions[2];
        QCOMPARE(first.objectIndex, second.objectIndex);
        QVERIFY(first.edges.size() == 2 && second.edges.size() == 1);
        QCOMPARE(first.edges[1].recordId,12);
        QCOMPARE(chart.obstructions[3].edges.front().recordId,14);
        QCOMPARE(first.edges[0].points.front().lon, 179.0);
        QCOMPARE(first.edges[0].points.back().lon, -179.0);
        QCOMPARE(first.edges[0].positionQuality, 3);
        QCOMPARE(first.edges[0].startNode, 102);
        QCOMPARE(first.edges[0].endNode, 101);
        QCOMPARE(first.position.lon, -179.0);
        QCOMPARE(first.position.lat, 1.5);
        QCOMPARE(second.edges[0].positionQuality, 0);
        QCOMPARE(second.edges[0].startNode, 103);
        QCOMPARE(second.edges[0].endNode, 104);
        reader.index();
        reader.associate(*makeFeature("DEPARE", 20, 3, "POLYGON((-179.8 -1,-179.2 -1,-179.2 1,-179.8 1,-179.8 -1))"));
        QVERIFY(first.waters.size() == 1 && first.waters[0].underlying);
        QVERIFY(second.waters.empty() && chart.obstructions[0].waters.empty() && chart.wrecks[0].waters.empty());
        QCOMPARE(chart.obstructions.size(), std::size_t{4});
    }
};

QTEST_APPLESS_MAIN(WreckReaderTest)
#include "wreck_reader_test.moc"
