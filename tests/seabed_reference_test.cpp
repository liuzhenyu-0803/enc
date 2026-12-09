// 用 AA5DBASE、AA5OTHER 和 NOAA 原始更新链验证成图、标位及源要素身份。
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>
#include "../sdk/src/seabed_edges.h"
#include "../sdk/src/lookup_reader.h"
#include <gdal_priv.h>
#include <ogrsf_frmts.h>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <cmath>

namespace {
using enc::qt::MapView;

// 用正常控件入口绘制当前视口，保留控件实际使用的投影、物理尺寸及颜色。
QImage snapshot(MapView& map)
{
    QImage image(map.size(), QImage::Format_RGB32);
    map.render(&image);
    return image;
}

// 取同一局部区域的着墨像素，允许抗锯齿的小量取整误差。
int ink(const QImage& image, QPoint p, int radius, QRgb color, int tolerance = 0)
{
    int count = 0;
    const auto region = QRect(p, QSize(1, 1)).adjusted(-radius,-radius,radius,radius).intersected(image.rect());
    for (int y = region.top(); y <= region.bottom(); ++y) {
        for (int x = region.left(); x <= region.right(); ++x) {
            const auto pixel = image.pixel(x,y);
            if (std::abs(qRed(pixel) - qRed(color)) <= tolerance &&
                std::abs(qGreen(pixel) - qGreen(color)) <= tolerance &&
                std::abs(qBlue(pixel) - qBlue(color)) <= tolerance) ++count;
        }
    }
    return count;
}

// 由当前投影将源坐标还原为实际控件像素。
QPoint pixel(const MapView& map, enc::GeoPoint position)
{
    const auto view = map.viewport();
    return {qRound((position.lon - view.bounds.left()) * view.pixelsPerDegree),
            qRound((-position.lat - view.bounds.top()) * view.pixelsPerDegree)};
}

// 查询所有叠加对象，核对原始 RCID 和来自同一条记录的属性。
std::optional<enc::FeatureInfo> hit(const MapView& map, enc::GeoPoint point, const char* kind, int record)
{
    for (const auto& item : map.featuresAt(pixel(map, point)))
        if (item.feature.objectClass == kind && item.feature.recordId == record) return item.feature;
    return std::nullopt;
}

// 复制同一单元特定更新号，GDAL 由相邻同名文件确定版本。
void copyUpdates(const QDir& source, const QDir& target, int number)
{
    for (int i = 0; i <= number; ++i) {
        const auto name = QStringLiteral("US5BALBA.%1").arg(i, 3, 10, QLatin1Char('0'));
        QVERIFY2(QFile::copy(source.filePath(name), target.filePath(name)), qPrintable(name));
    }
}

// 对单一交换集从正式目录入口打开，确保加载的版本与断言一致。
void open(MapView& map, enc::DayChart& chart, const QString& folder, int edition, int update)
{
    const auto catalog = enc::readCatalog(std::filesystem::u8path(folder.toUtf8().toStdString()));
    QCOMPARE(catalog.cells.size(), size_t(1));
    const auto& cell = catalog.cells.front();
    QCOMPARE(cell.edition, edition);
    QCOMPARE(cell.update, update);
    chart = enc::readDayChart(cell);
    QVERIFY2(chart.error.empty(), chart.error.c_str());
    map.resize(640,480);
    map.setCatalog(&catalog);
    map.setDayChart(0, &chart);
}

// 明确要求真实海图时，测试数据缺失必须判失败。
QString ihoFolder(const char* group)
{
    QDir root(qEnvironmentVariable("ENC_S64_DISPLAY_DIR", QStringLiteral(ENC_S64_DEFAULT_DIR)));
    return root.filePath(QString::fromLatin1(group) + QStringLiteral("/ENC_ROOT"));
}

bool optionalDataMissing(const QString& folder)
{
    return !QDir(folder).exists() && !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
        qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") != 1;
}
}

class SeabedReferenceTest final : public QObject {
    Q_OBJECT
private slots:
    // 在两侧共边、单侧掩蔽和全掩蔽三个受控空间记录上检查读入分支。
    void topology()
    {
        GDALAllRegister();
        auto* driver = GetGDALDriverManager()->GetDriverByName("MEM");
        QVERIFY(driver);
        std::unique_ptr<GDALDataset> dataset(driver->Create("",0,0,0,GDT_Unknown,nullptr));
        QVERIFY(dataset);
        QVERIFY(enc::s57::readSeabedEdges(*dataset,{},{}).empty());
        const auto addFields = [](OGRLayer& layer, std::initializer_list<const char*> names, OGRFieldType type) {
            for (const char* name : names) {
                OGRFieldDefn field(name,type);
                QCOMPARE(layer.CreateField(&field),OGRERR_NONE);
            }
        };
        auto& areas = *dataset->CreateLayer("DEPARE",nullptr,wkbNone);
        addFields(areas,{"RCID","PRIM"},OFTInteger);
        addFields(areas,{"DRVAL1"},OFTReal);
        addFields(areas,{"NAME_RCID","NAME_RCNM","MASK"},OFTIntegerList);
        const int ids[]{42,43,44}, kinds[]{130,130,130};
        std::vector<enc::FeatureInfo> objects;
        for (const int record : {1,2}) {
            OGRFeature feature(areas.GetLayerDefn());
            feature.SetField("RCID",record);
            feature.SetField("PRIM",3);
            feature.SetField("DRVAL1",record == 1 ? 0. : 10.);
            feature.SetField("NAME_RCID",3,ids);
            feature.SetField("NAME_RCNM",3,kinds);
            const int mask[]{2,record == 1 ? 1 : 2,1};
            feature.SetField("MASK",3,mask);
            QCOMPARE(areas.CreateFeature(&feature),OGRERR_NONE);
            objects.push_back({"DEPARE","",record,{}});
        }
        auto& edges = *dataset->CreateLayer("Edge",nullptr,wkbLineString);
        addFields(edges,{"RCID","NAME_RCID_0","NAME_RCID_1","QUAPOS"},OFTInteger);
        OGRFeature edge(edges.GetLayerDefn());
        edge.SetField("RCID",42);
        edge.SetField("NAME_RCID_0",1);
        edge.SetField("NAME_RCID_1",2);
        edge.SetField("QUAPOS",4);
        QCOMPARE(edges.CreateFeature(&edge),OGRERR_NONE);
        auto& nodes = *dataset->CreateLayer("ConnectedNode",nullptr,wkbPoint);
        addFields(nodes,{"RCID"},OFTInteger);
        for (int id : {1,2}) {
            OGRFeature node(nodes.GetLayerDefn());
            node.SetField("RCID",id);
            OGRPoint point(3.,id);
            node.SetGeometry(&point);
            QCOMPARE(nodes.CreateFeature(&node),OGRERR_NONE);
        }
        const auto result = enc::s57::readSeabedEdges(*dataset,objects,{});
        QCOMPARE(result.size(),size_t(1));
        const auto& line = result.front();
        QCOMPARE(line.edgeId,42);
        QCOMPARE(line.objectIndex,1);
        QCOMPARE(line.shallowLimit,0.);
        QCOMPARE(line.deepLimit,10.);
        QCOMPARE(line.positionQuality,4);
        QCOMPARE(line.points.size(),size_t(2));
        QCOMPARE(line.points[0].lat,1.);
        QCOMPARE(line.points[1].lat,2.);
        QVERIFY(enc::s57::readSeabedEdges(*dataset,objects,[]{return true;}).empty());

        // 另一条边只在深水侧可见。补上非航行水道的陆地下垫面后，应仅在敞口处补线。
        edge.SetFID(OGRNullFID);
        edge.SetField("RCID",43);
        QCOMPARE(edges.CreateFeature(&edge),OGRERR_NONE);
        const auto adjacent = [&](const char* kind,int primitive) {
            auto& layer = *dataset->CreateLayer(kind,nullptr,wkbNone);
            addFields(layer,{"PRIM"},OFTInteger);
            addFields(layer,{"NAME_RCID","NAME_RCNM","MASK"},OFTIntegerList);
            OGRFeature feature(layer.GetLayerDefn());
            const int id=43, type=130, mask=2;
            feature.SetField("PRIM",primitive);
            feature.SetField("NAME_RCID",1,&id);
            feature.SetField("NAME_RCNM",1,&type);
            feature.SetField("MASK",1,&mask);
            QCOMPARE(layer.CreateFeature(&feature),OGRERR_NONE);
        };
        adjacent("LNDARE",3);
        adjacent("CANALS",3);
        const auto mouth = enc::s57::readSeabedEdges(*dataset,objects,{});
        QCOMPARE(mouth.size(),size_t(2));
        QCOMPARE(mouth.back().edgeId,43);
        adjacent("GATCON",2);
        QCOMPARE(enc::s57::readSeabedEdges(*dataset,objects,{}).size(),size_t(1));
    }

    // 故意按 RCID 倒序返回包含一个倒向引用的岸工边，检查质量仍与原边一一对应。
    void coastlineQualityOrder()
    {
        GDALAllRegister();
        auto* driver = GetGDALDriverManager()->GetDriverByName("MEM");
        QVERIFY(driver);
        std::unique_ptr<GDALDataset> dataset(driver->Create("",0,0,0,GDT_Unknown,nullptr));
        QVERIFY(dataset);
        auto& layer = *dataset->CreateLayer("SLCONS",nullptr,wkbLineString);
        for (const char* key : {"RCID","PRIM","NAME_RCID","NAME_RCNM","MASK","ORNT"}) {
            const bool scalar = std::string_view(key) == "RCID" || std::string_view(key) == "PRIM";
            OGRFieldDefn field(key,scalar ? OFTInteger : OFTIntegerList);
            QCOMPARE(layer.CreateField(&field),OGRERR_NONE);
        }
        OGRFeature feature(layer.GetLayerDefn());
        feature.SetField("RCID",8);
        feature.SetField("PRIM",2);
        int ids[]{112,113}, kinds[]{130,130}, masks[]{2,2}, directions[]{2,1};
        feature.SetField("NAME_RCID",2,ids);
        feature.SetField("NAME_RCNM",2,kinds);
        feature.SetField("MASK",2,masks);
        feature.SetField("ORNT",2,directions);
        OGRLineString line;
        line.addPoint(1.,1.);
        line.addPoint(2.,2.);
        line.addPoint(4.,4.);
        feature.SetGeometry(&line);
        enc::DayChart chart;
        enc::s57::LookupReader lookup(chart);
        lookup.append(feature);
        lookup.attachEdge(113,{{2.,2.},{4.,4.}},1);
        lookup.attachEdge(112,{{2.,2.},{1.,1.}},5);
        QCOMPARE(chart.lookupFeatures.size(),size_t(1));
        const auto& shape = chart.lookupFeatures.front();
        QVERIFY(shape.separateBoundary);
        QCOMPARE(shape.visibleEdges.size(),size_t(2));
        QCOMPARE(shape.visibleEdgeQualities.size(),size_t(2));
        QCOMPARE(shape.visibleEdgeQualities[0],5);
        QCOMPARE(shape.visibleEdgeQualities[1],1);
        QVERIFY(shape.visibleEdgeReversed == std::vector<bool>({true,false}));
        QCOMPARE(shape.visibleEdges[0][0].lon,1.);
        QCOMPARE(shape.visibleEdges[1][1].lon,4.);
    }

    // 核对疏浚区面色、点纹、相邻水深共边以及已编码的 10 米等深线。
    void baseSeabed()
    {
        const auto folder = ihoFolder("Base");
        if (optionalDataMissing(folder)) QSKIP("Set ENC_S64_DISPLAY_DIR to S-64 3.1 ENC Display.");
        enc::DayChart chart;
        MapView map;
        open(map, chart, folder, 1, 0);
        QVERIFY(!QTest::currentTestFailed());
        const auto findEdge = [&](int id) {
            return std::find_if(chart.seabedEdges.begin(), chart.seabedEdges.end(),
                                [id](const auto& edge){ return edge.edgeId == id; });
        };
        const auto edge = findEdge(72);
        QVERIFY(edge != chart.seabedEdges.end());
        QCOMPARE(edge->shallowLimit, 0.);
        QCOMPARE(edge->deepLimit, 50.);
        QCOMPARE(chart.objects.at(edge->objectIndex).recordId, 57);
        QVERIFY(!edge->contourDepth.has_value());
        const auto contour = findEdge(103);
        QVERIFY(contour != chart.seabedEdges.end());
        QVERIFY(contour->contourDepth == 10.);

        enc::DepthDisplaySettings settings{10,10,false};
        settings.displayCategory = 1;
        map.setDepthDisplaySettings(settings);
        constexpr enc::GeoPoint inside{9.913,10.074};
        map.setView(inside,12000);
        const auto p = pixel(map, inside);
        const auto dredged = hit(map, inside, "DRGARE", 57);
        QVERIFY(dredged && dredged->attribute("DRVAL1") == "50");
        auto image = snapshot(map);
        const int fill = ink(image,p,24,qRgb(212,234,238));
        QVERIFY(fill > 1200 && fill < 49*49); // 面底色与交错点纹同时出现。
        settings.safetyContour = 60;
        map.setDepthDisplaySettings(settings);
        // 固定配置的深水分界仍是 30 米。DEPARE01 最后检查深水档，50 米疏浚区仍为 DEPDW。
        QVERIFY(ink(snapshot(map),p,20,qRgb(212,234,238)) > 800);

        constexpr enc::GeoPoint boundary{(9.8961696+9.9255199)/2., (10.0798458+10.0795967)/2.};
        map.setView(boundary, 10000);
        settings.safetyContour = 10;
        settings.displayCategory = 0;
        map.setDepthDisplaySettings(settings);
        // #72 仅为相邻面的空间边，DisplayBase 不凭邻接关系添加安全线或命中项。
        QVERIFY(!hit(map,boundary,"DRGARE",57));
        const auto bp=pixel(map,boundary);
        const auto before=snapshot(map).copy(bp.x()-12,bp.y()-12,25,25);
        settings.safetyContour=60;
        map.setDepthDisplaySettings(settings);
        QVERIFY(!hit(map,boundary,"DRGARE",57));
        QCOMPARE(snapshot(map).copy(bp.x()-12,bp.y()-12,25,25),before);

        constexpr enc::GeoPoint unsurveyed{9.99,10.160};
        settings.displayCategory = 1;
        map.setDepthDisplaySettings(settings);
        map.setView(unsurveyed, 15000);
        QVERIFY(hit(map,unsurveyed,"UNSARE",1));
        image = snapshot(map);
        const int noData = ink(image,pixel(map,unsurveyed),24,qRgb(163,180,183));
        QVERIFY(noData > 800 && noData < 49*49); // NODTA 加 NODATA03。
        QVERIFY(!hit(map,{9.971,10.160},"UNSARE",1));

        constexpr enc::GeoPoint ten{9.8581064,10.0222077};
        settings.safetyContour = 10;
        map.setDepthDisplaySettings(settings);
        map.setView(ten, 12000);
        const auto depthLine = hit(map,ten,"DEPCNT",97);
        QVERIFY(depthLine && depthLine->attribute("VALDCO") == "10");
        const auto lineImage = snapshot(map);
        QVERIFY(ink(lineImage,pixel(map,ten),10,qRgb(82,90,92),30) > 8);
        chart.seabedEdges.erase(contour);
        map.setDayChart(0,&chart);
        QCOMPARE(snapshot(map),lineImage); // 已有的安全 DEPCNT 足以产生完全相同的一帧。
    }

    // M_NSYS 的第一个 FSPT 反向引用边 343，从节点 900 出发。GDAL 面环则从其末端开始。
    void maritimeSystemBoundaryOrder()
    {
        MapView map;
        enc::DayChart chart;
        open(map,chart,QStringLiteral(ENC_UPDATE_FIXTURE_DIR),6,3);
        QVERIFY(!QTest::currentTestFailed());
        for (const auto& data : chart.lookupFeatures) {
            const auto& object = chart.objects.at(data.objectIndex);
            if (object.objectClass != "M_NSYS" || object.recordId != 588) continue;
            QCOMPARE(data.visibleEdges.size(),size_t(94));
            const auto& first = data.visibleEdges.front();
            QVERIFY(first.size() >= 3);
            QCOMPARE(first.front().lon,-76.575);
            QCOMPARE(first.front().lat,39.1771116);
            QCOMPARE(first.back().lon,-76.5900628);
            QCOMPARE(first.back().lat,39.15);
            return;
        }
        QFAIL("Missing US5BALBA M_NSYS record 588");
    }

    // US5BALBA 的海域名与底质使用独立标位。放大裁掉整个名称后，面仍覆盖视口。
    void curtisBayLabels()
    {
        MapView map;
        enc::DayChart source;
        open(map,source,QStringLiteral(ENC_UPDATE_FIXTURE_DIR),6,3);
        QVERIFY(!QTest::currentTestFailed());
        enc::DayChart labels;
        for (auto feature : source.lookupFeatures) {
            const auto& object = source.objects.at(feature.objectIndex);
            if (object.objectClass == "SEAARE" && object.recordId == 673) {
                QCOMPARE(QString::fromStdString(object.name),QStringLiteral("Curtis Bay"));
            } else if (object.objectClass == "SBDARE" && object.recordId == 1851) {
                QVERIFY(object.attribute("NATSUR") == "1");
            } else continue;
            feature.objectIndex = int(labels.objects.size());
            labels.objects.push_back(object);
            labels.lookupFeatures.push_back(std::move(feature));
        }
        QCOMPARE(labels.objects.size(),size_t(2));
        map.setDayChart(0,&labels);
        enc::DepthDisplaySettings settings;
        const auto changed = [&](enc::GeoPoint center, int group) {
            map.setView(center,1000);
            settings.textGroups.clear();
            map.setDepthDisplaySettings(settings);
            const QImage background = snapshot(map);
            settings.textGroups = {group};
            map.setDepthDisplaySettings(settings);
            const QImage shown = snapshot(map);
            QRect bounds;
            for (int y=0; y<shown.height(); ++y)
                for (int x=0; x<shown.width(); ++x)
                    if (shown.pixel(x,y) != background.pixel(x,y)) bounds |= QRect(x,y,1,1);
            return bounds;
        };
        // 原始几何范围来自独立的 OGR 查询。锚点取墨卡托投影下两个对角点的中点。
        constexpr enc::GeoPoint area{-76.579941,39.21602147};
        constexpr enc::GeoPoint bed{-76.5773289,39.2163684};
        const auto name = changed(area,26);
        QVERIFY(!name.isEmpty());
        QVERIFY((name.center() - map.rect().center()).manhattanLength() < 15);
        QVERIFY(name.width() > name.height() * 3);
        const auto mud = changed(bed,25);
        QVERIFY(!mud.isEmpty());
        QVERIFY((mud.center() - map.rect().center()).manhattanLength() < 15);
        QVERIFY(changed(bed,26).isEmpty());
        settings.showAnchorInfo = false;
        QVERIFY(changed(bed,25).isEmpty());
        QVERIFY(!changed(area,26).isEmpty());
        settings.showAnchorInfo = true;
        QVERIFY(!changed(bed,25).isEmpty());
    }

    // 同一疏浚航道的深度跨过指定分界时，源属性与面色随更新一起变化。
    void updatedChannel()
    {
        const QDir source(QStringLiteral(ENC_UPDATE_FIXTURE_DIR));
        // UTM 18N 中将 #472 向内缓冲 30m 再取面内点。标位距该面边界 44.3m，
        // 整个 25×25 像素取样区域都在该疏浚面内，两版均避开相邻 #474 和 DEPCNT #504。
        constexpr enc::GeoPoint inside{-76.576288,39.195778};
        for (const int update : {0,3}) {
            QTemporaryDir copy;
            QVERIFY(copy.isValid());
            copyUpdates(source,QDir(copy.path()),update);
            QVERIFY(!QTest::currentTestFailed());
            MapView map;
            enc::DayChart chart;
            open(map,chart,copy.path(),6,update);
            QVERIFY(!QTest::currentTestFailed());
            enc::DepthDisplaySettings settings{3.85,10,false};
            settings.textGroups.clear();
            map.setDepthDisplaySettings(settings);
            map.setView(inside,6000);
            const auto info = hit(map,inside,"DRGARE",472);
            QVERIFY(info && info->attribute("DRVAL1") == (update ? "3.8" : "3.9"));
            QVERIFY(ink(snapshot(map),pixel(map,inside),12,
                        update ? qRgb(152,197,242) : qRgb(186,213,225)) > 120);
        }
    }

    // 在同一渲染器上开关海藻、海床文字及测深，并核对面内外和点符号的拾取。
    void otherSeabed()
    {
        const auto folder = ihoFolder("Other");
        if (optionalDataMissing(folder)) QSKIP("Set ENC_S64_DISPLAY_DIR to S-64 3.1 ENC Display.");
        MapView map;
        enc::DayChart chart;
        open(map, chart, folder, 1, 0);
        QVERIFY(!QTest::currentTestFailed());
        enc::DepthDisplaySettings settings{10,10,true};
        constexpr enc::GeoPoint kelpPoint{10.3113588,10.0229631};
        constexpr enc::GeoPoint kelpArea{10.30009,10.021985};
        for (const auto& sample : {std::make_pair(kelpPoint,64),std::make_pair(kelpArea,70)}) {
            map.setView(sample.first,20000);
            settings.displayCategory = 2;
            map.setDepthDisplaySettings(settings);
            QVERIFY(hit(map,sample.first,"WEDKLP",sample.second));
            const auto at = pixel(map,sample.first);
            const auto other = snapshot(map);
            QVERIFY(ink(other,at,18,qRgb(125,137,140),32) >= 8);
            settings.displayCategory = 1;
            map.setDepthDisplaySettings(settings);
            QVERIFY(!hit(map,sample.first,"WEDKLP",sample.second));
            QVERIFY(other.copy(at.x()-18,at.y()-10,37,21) != snapshot(map).copy(at.x()-18,at.y()-10,37,21));
        }
        settings.displayCategory = 2;
        map.setDepthDisplaySettings(settings);
        const enc::GeoPoint edge{(10.297894+10.2970111)*.5,(10.0183991+10.0244844)*.5};
        map.setView(edge,12000);
        QVERIFY(hit(map,edge,"WEDKLP",70));
        QVERIFY(!hit(map,{edge.lon-.0008,edge.lat},"WEDKLP",70));
        const auto ep = pixel(map,edge);
        const QRect box(ep-QPoint(14,22), QSize(29,45));
        const auto outline = snapshot(map).copy(box);
        settings.displayCategory = 1;
        map.setDepthDisplaySettings(settings);
        QVERIFY(outline != snapshot(map).copy(box));

        constexpr enc::GeoPoint bed{10.1858595,10.0948445};
        settings.displayCategory = 2;
        settings.textGroups = {25};
        map.setDepthDisplaySettings(settings);
        map.setView(bed,15000);
        const auto bedInfo = hit(map,bed,"SBDARE",94);
        QVERIFY(bedInfo && bedInfo->attribute("NATSUR") == "1");
        const auto bp = pixel(map,bed);
        const QRect bedBox(bp-QPoint(32,20), QSize(65,41));
        const auto bottomText = snapshot(map).copy(bedBox);
        settings.textGroups.clear();
        map.setDepthDisplaySettings(settings);
        QVERIFY(bottomText != snapshot(map).copy(bedBox));

        constexpr enc::GeoPoint sounding{10.1898822,10.0516914};
        map.setView(sounding,20000);
        QVERIFY(hit(map,sounding,"SOUNDG",215));
        const auto sp = pixel(map,sounding);
        const QRect soundBox(sp-QPoint(13,13), QSize(27,27));
        const auto digits = snapshot(map).copy(soundBox);
        settings.showSoundings = false;
        map.setDepthDisplaySettings(settings);
        QVERIFY(!hit(map,sounding,"SOUNDG",215));
        QVERIFY(digits != snapshot(map).copy(soundBox));
    }
};

QTEST_MAIN(SeabedReferenceTest)
#include "seabed_reference_test.moc"
