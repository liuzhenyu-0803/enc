// 复用两个宿主的正式 prepare 入口，逐帧对照 OpenCPN 导出的参考图、可见图和点归属。
#include <enc/gl/chart_quilt_layer.h>
#include <enc/qt/quilt_overlay.h>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>

namespace {
constexpr double pi = 3.14159265358979323846;

// 无穷、空字段或拼错的名称不能当成数值零，否则可能在错误地点通过。
double number(const QJsonObject& row, const char* key)
{
    const auto value = row.value(key);
    if (!value.isDouble() || !std::isfinite(value.toDouble()))
        throw std::runtime_error(std::string("Invalid number: ") + key);
    return value.toDouble();
}

// 数组保持顺序。可见集合比较时单独排序，路线及控制点顺序均保持采集顺序。
QStringList names(const QJsonValue& value)
{
    if (!value.isArray()) throw std::runtime_error("Expected a chart list");
    QStringList result;
    for (const auto name : value.toArray()) {
        if (!name.isString() || name.toString().isEmpty() || result.contains(name.toString()))
            throw std::runtime_error("Invalid or duplicate chart name");
        result.append(name.toString());
    }
    return result;
}

// 独立球面墨卡托正算将经纬度转换成 Qt 的 360 度世界。
QPointF projected(enc::GeoPoint point)
{
    return {point.lon, -std::asinh(std::tan(point.lat * pi / 180.)) * 180. / pi};
}

// 只有实际加载的源图能参与本次参考选择，失去西幅的独立会话使用另外一份目录。
enc::Catalog subset(const enc::Catalog& fixture, const QStringList& available)
{
    enc::Catalog result;
    for (const auto& cell : fixture.cells)
        if (available.contains(QString::fromStdString(cell.id))) result.cells.push_back(cell);
    if (result.cells.size() != std::size_t(available.size()))
        throw std::runtime_error("Reference lists a chart missing from the NOAA fixture");
    return result;
}

// 一个会话连续持有两个发布器，缩放换向和平移必须继承前一帧的参考图。
struct Session {
    std::shared_ptr<enc::Catalog> catalog;
    enc::gl::ChartQuiltLayer native;
    enc::qt::QuiltOverlay qt;
    explicit Session(enc::Catalog cells) : catalog(std::make_shared<enc::Catalog>(std::move(cells))),
        native(*catalog), qt(catalog) {}
};

// 空字符串是宿主的无图位置，参照 JSON 以 null 记录。
QJsonValue cellName(const std::string& name)
{
    return name.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(QString::fromStdString(name));
}

// 使用相同的世界像素宽度和实际显示比例尺，分别准备原生帧和 Qt 帧再采样。
QJsonObject frame(Session& session, const QJsonObject& row, QStringList& differences, bool checkReference = true)
{
    const auto id = row.value("id").toString();
    const auto center = projected({number(row,"centerLon"),number(row,"centerLat")});
    const double w = number(row,"width"), h = number(row,"height"), scale = number(row,"scaleDenominator");
    const double ppmm = number(row,"pixelsPerMm"), pixels = number(row,"worldPixels");
    if (id.isEmpty() || w <= 0 || h <= 0 || scale <= 0 || ppmm <= 0 || pixels <= 0)
        throw std::runtime_error("Invalid route camera");
    const QPointF world = (center + QPointF(180,180)) / 360.;
    enc::gl::ChartBaseView view{world.x(),world.y(),pixels,w,h,scale};
    enc::qt::OverlayFrame overlay{{pixels,0,0,pixels,w/2-world.x()*pixels,h/2-world.y()*pixels},
                                         {0,0,w,h},scale};
    const double viewPpm=number(row,"viewScalePpm");
    if (viewPpm<=0) throw std::runtime_error("Invalid projected meter scale");
    view.quiltDenominator=overlay.quiltDenominator=1000.*ppmm/viewPpm;
    const auto native = session.native.prepare(view);
    const auto qt = session.qt.prepare(overlay,{}, {},ppmm*25.4);
    if (!native) throw std::runtime_error("Native prepare returned no frame");
    for (const auto& error : native->errors()) differences << id + "/native: " + QString::fromStdString(error);
    for (const auto& error : qt.errors) differences << id + "/qt: " + QString::fromStdString(error);

    QStringList nv, qv;
    for (const auto& cell : native->visibleCells()) nv << QString::fromStdString(cell);
    for (const auto& layer : qt.layers) qv << QString::fromStdString(session.catalog->cells.at(layer.patch.index).id);
    const auto originalOrder=names(row.value("visible"));
    auto expected=originalOrder;
    // prepare 的可见列表按选取优先级排列；两端真正绘制时都从尾至头遍历。
    auto nativeOrder=nv, qtOrder=qv;
    std::reverse(nativeOrder.begin(),nativeOrder.end());
    std::reverse(qtOrder.begin(),qtOrder.end());
    expected.sort(); nv.sort(); qv.sort();
    const auto compare = [&](const QString& field, const QJsonValue& actual, const QJsonValue& wanted) {
        if (actual != wanted) differences << id + "/" + field + " " +
            QString::fromUtf8(QJsonDocument(QJsonObject{{"expected",wanted},{"actual",actual}}).toJson(QJsonDocument::Compact));
    };
    const auto nr = cellName(native->referenceCell()), qr = cellName(qt.referenceCell);
    const auto reference = row.value("reference");
    if (checkReference) {
        if (!reference.isNull() && (!reference.isString() || reference.toString().isEmpty()))
            throw std::runtime_error("Invalid reference cell");
        compare("native.reference",nr,reference); compare("qt.reference",qr,reference);
    }
    compare("native.visible",QJsonArray::fromStringList(nv),QJsonArray::fromStringList(expected));
    compare("qt.visible",QJsonArray::fromStringList(qv),QJsonArray::fromStringList(expected));
    if (checkReference && expected==nv)
        compare("native.drawOrder",QJsonArray::fromStringList(nativeOrder),QJsonArray::fromStringList(originalOrder));
    if (checkReference && expected==qv)
        compare("qt.drawOrder",QJsonArray::fromStringList(qtOrder),QJsonArray::fromStringList(originalOrder));

    QJsonArray controls;
    std::set<QString> pointIds;
    for (const auto item : row.value("controls").toArray()) {
        const auto control = item.toObject();
        const auto key = control.value("id").toString();
        if (key.isEmpty() || !pointIds.insert(key).second) throw std::runtime_error("Invalid control id");
        const enc::GeoPoint requested{number(control,"lon"),number(control,"lat")};
        const auto pixel = overlay.worldToScreen.map((projected(requested)+QPointF(180,180))/360.);
        // 当原版提供整数屏幕点时，同时检查相机。半像素四舍五入以外的偏移会干扰接缝。
        if (control.contains("x") || control.contains("y")) {
            const QPointF measured(number(control,"x"),number(control,"y"));
            if (std::abs(pixel.x()-measured.x()) > .50001 || std::abs(pixel.y()-measured.y()) > .50001)
                differences << QString("%1/%2 pixel expected (%3,%4), actual (%5,%6)").arg(id,key)
                    .arg(measured.x()).arg(measured.y()).arg(pixel.x()).arg(pixel.y());
        }
        const auto wanted = control.value("owner");
        if (!wanted.isNull() && (!wanted.isString() || wanted.toString().isEmpty()))
            throw std::runtime_error("Invalid original owner");
        // 原版 GetChartAtPix 先将请求位置取整到屏幕像素，再用该像素反算地理位置。
        // 只有原版视口内的样点才有观测到的归属。视口外仍保留几何投影的独立检查。
        if (checkReference && !control.value("onScreen").isBool()) throw std::runtime_error("Missing onScreen flag");
        if (control.contains("onScreen") && !control.value("onScreen").toBool()) {
            controls.append(QJsonObject{{"id",key},{"onScreen",false}});
            continue;
        }
        const auto sample = checkReference ? enc::GeoPoint{number(control,"sampleLon"),number(control,"sampleLat")} : requested;
        const auto local = projected(sample);
        const auto nativeOwner = cellName(native->cellAt(sample));
        std::string owner;
        for (const auto& layer : qt.layers) {
            if (!layer.patch.mask.contains(local)) continue;
            if (!owner.empty()) differences << id + "/qt." + key + ": duplicate owners";
            owner = session.catalog->cells.at(layer.patch.index).id;
        }
        const auto qtOwner = cellName(owner);
        compare("native."+key,nativeOwner,wanted); compare("qt."+key,qtOwner,wanted);
        controls.append(QJsonObject{{"id",key},{"onScreen",true},{"expected",wanted},{"native",nativeOwner},{"qt",qtOwner}});
    }
    if (!row.value("controls").isArray()) throw std::runtime_error("Missing control list");
    QJsonObject result{{"id",id},{"route",row.value("route")},{"scaleDenominator",scale},
            {"expectedReference",reference},{"nativeReference",nr},
            {"qtReference",qr},{"expectedVisible",QJsonArray::fromStringList(expected)},
            {"nativeVisible",QJsonArray::fromStringList(nv)},{"qtVisible",QJsonArray::fromStringList(qv)},
            {"controls",controls}};
    if (checkReference) {
        result["originalDrawOrder"]=QJsonArray::fromStringList(originalOrder);
        result["nativeDrawOrder"]=QJsonArray::fromStringList(nativeOrder);
        result["qtDrawOrder"]=QJsonArray::fromStringList(qtOrder);
        result["opencpnNominalScale"]=view.quiltDenominator;
        result["horizontalScaleOverCosLatitude"]=scale/std::cos(number(row,"centerLat")*pi/180.);
    }
    return result;
}

// 防止只保留一个恰好匹配的静止帧，也能把整趟往返路线误报为通过。
void checkCoverage(const QJsonArray& cases)
{
    bool inward=false, outward=false, pan=false, missing=false;
    QString lastRoute;
    double lastScale=0;
    std::set<QString> actualOwners;
    for (const auto value : cases) {
        const auto row=value.toObject();
        const auto route=row.value("route").toString(), action=row.value("action").toString();
        const double scale=number(row,"scaleDenominator");
        const auto available=names(row.value("available"));
        missing |= available.size()==2;
        if (route==lastRoute) {
            if (action=="zoom") {
                inward |= scale < .99*lastScale;
                outward |= scale > 1.01*lastScale;
            }
            pan |= action=="pan";
        }
        if (available.size()==3) {
            for (const auto item : row.value("controls").toArray()) {
                const auto pt=item.toObject();
                if (pt.value("onScreen").toBool() && pt.value("owner").isString())
                    actualOwners.insert(pt.value("owner").toString());
            }
        }
        lastRoute=route; lastScale=scale;
    }
    if (!inward || !outward || !pan || !missing || actualOwners.size()!=3)
        throw std::runtime_error("Incomplete OpenCPN capture: need both zoom directions, a pan, all three chart owners and a missing-chart route");
}

// 在真实目录副本加入两个小孔。一个让沿岸图补位，另一个覆盖所有图，保留透明底图。
QJsonObject holes(const enc::Catalog& fixture, QStringList& differences)
{
    const enc::GeoPoint filled{-76.576,39.222}, empty{-76.574,39.222};
    const auto square = [](enc::GeoPoint p) -> enc::Polygon {
        constexpr double r = .00015;
        return {{{p.lon-r,p.lat-r},{p.lon+r,p.lat-r},{p.lon+r,p.lat+r},{p.lon-r,p.lat+r},{p.lon-r,p.lat-r}},{}};
    };
    auto catalog = fixture;
    for (auto& cell : catalog.cells) {
        if (cell.id=="US5BALBA") cell.exclusions.push_back(square(filled));
        cell.exclusions.push_back(square(empty));
    }
    Session check(std::move(catalog));
    const auto point = [](const char* id, enc::GeoPoint p, QJsonValue owner) -> QJsonObject {
        return {{"id",id},{"lat",p.lat},{"lon",p.lon},{"owner",owner}};
    };
    const double pixels=40075016.68557849*std::cos(filled.lat*pi/180.)*96./(.0254*12000.);
    QJsonObject row{{"id","synthetic-mcovr-holes"},{"route","synthetic"},{"centerLat",filled.lat},
        {"centerLon",-76.57555},{"width",800},{"height",600},{"scaleDenominator",12000.},{"pixelsPerMm",96./25.4},
        {"worldPixels",pixels},{"viewScalePpm",pixels/(2*pi*6378137.*.9996)},{"visible",QJsonArray{"US3MD1AA","US5BALBA","US5BALBB"}},
        {"controls",QJsonArray{point("west-hole",filled,"US3MD1AA"),point("no-chart-hole",empty,QJsonValue::Null),
            point("west-seam",{-76.5752,39.222},"US5BALBA"),point("east-seam",{-76.5748,39.222},"US5BALBB")}}};
    // 人工孔洞没有原版采集的参考图；仅核对有几何真值的实际覆盖。
    return frame(check,row,differences,false);
}
} // namespace

// 成功或失败均打印逐单元、逐控制点结果；调用方可从标准输出保存复验记录。
int main(int argc, char** argv)
{
    QGuiApplication app(argc,argv);
    QCommandLineParser args;
    args.addHelpOption();
    args.addOption({{"c","catalog"},"Extracted directory containing the three NOAA base cells.","path"});
    args.addOption({{"e","expected"},"OpenCPN numeric route capture in JSON format.","path"});
    args.process(app);
    try {
        const auto source=enc::readCatalog(std::filesystem::u8path(args.value("catalog").toUtf8().constData()));
        if (!source.errors.empty() || source.cells.size()!=3) throw std::runtime_error("Expected exactly three NOAA fixture cells");
        QFile f(args.value("expected"));
        if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("Could not open the OpenCPN route capture");
        QJsonParseError err;
        const auto doc=QJsonDocument::fromJson(f.readAll(),&err);
        if (err.error!=QJsonParseError::NoError || !doc.object().value("cases").isArray())
            throw std::runtime_error("Invalid OpenCPN route capture");
        const auto cases=doc.object().value("cases").toArray();
        checkCoverage(cases);
        QStringList differences, previousAvailable;
        QString previousRoute;
        std::unique_ptr<Session> session;
        QJsonArray results;
        std::set<QString> ids;
        for (const auto value : cases) {
            const auto row=value.toObject();
            const auto route=row.value("route").toString();
            auto available=names(row.value("available"));
            available.sort();
            if (route.isEmpty() || !ids.insert(row.value("id").toString()).second) throw std::runtime_error("Invalid route or duplicate step");
            if (!session || route!=previousRoute || available!=previousAvailable) {
                session=std::make_unique<Session>(subset(source,available));
                previousAvailable=available; previousRoute=route;
            }
            results.append(frame(*session,row,differences));
        }
        const QJsonObject report{{"opencpnCases",results},{"syntheticCase",holes(source,differences)},
                                 {"differences",QJsonArray::fromStringList(differences)}};
        std::cout << QJsonDocument(report).toJson(QJsonDocument::Indented).constData();
        return differences.isEmpty()?0:1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
