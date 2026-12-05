// 独立读取 S-57 源记录，将其与 SDK 解码清单、Qt 实际画面和点选结果对照。
#include <enc/day_chart.h>
#include <enc/qt/map_view.h>
#include <gdal_priv.h>
#include <ogrsf_frmts.h>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QtTest>
#include <cmath>
#include <map>
#include <memory>
#include <set>

namespace {
using Record = std::pair<std::string, int>;

// 每个独立控制点包括输入指纹、相机、源对象、底面及一处陆地的对照坐标。
struct Scene {
    QString file;
    QByteArray digest;
    int edition, update;
    QPointF center;
    double scale;
    bool soundings;
    QPointF position;
    QString kind;
    int rcid;
    QString background;
    QPointF land;
};

// OGR 默认返回应用连续更新后的要素；显式限制驱动并保留 SDK 之外的独立读数。
using Dataset = std::unique_ptr<GDALDataset, decltype(&GDALClose)>;
Dataset openSource(const QString& file)
{
    GDALAllRegister();
    const char* drivers[] = {"S57", nullptr};
    const char* options[] = {"UPDATES=APPLY", nullptr};
    return Dataset(static_cast<GDALDataset*>(GDALOpenEx(file.toUtf8().constData(),
        GDAL_OF_VECTOR | GDAL_OF_READONLY, drivers, options, nullptr)), &GDALClose);
}

// 只比较带 S-57 类别、几何类型和 RCID 的源记录；目录、空间节点、边不属于对象清单。
std::map<Record, int> sourceRecords(GDALDataset& source)
{
    std::map<Record, int> records;
    for (int i = 0; i < source.GetLayerCount(); ++i) {
        auto* layer = source.GetLayer(i);
        const auto* def = layer->GetLayerDefn();
        if (def->GetFieldIndex("OBJL") < 0 || def->GetFieldIndex("PRIM") < 0)
            continue;
        layer->ResetReading();
        while (OGRFeatureUniquePtr feature{layer->GetNextFeature()}) {
            records.emplace(Record{layer->GetName(), feature->GetFieldAsInteger("RCID")},
                            feature->GetFieldAsInteger("PRIM"));
        }
    }
    return records;
}

// 为便于复核，输出每类原始点、线、面的总数、进入详图的数目及一个缺失 RCID。
void reportInventory(const std::map<Record, int>& source, const std::set<Record>& decoded)
{
    struct Count { int total = 0, retained = 0, firstMissing = 0; };
    std::map<Record, Count> counts;
    for (const auto& [key, primitive] : source) {
        auto& count = counts[{key.first, primitive}];
        ++count.total;
        if (decoded.count(key))
            ++count.retained;
        else if (!count.firstMissing)
            count.firstMissing = key.second;
    }
    for (const auto& [group, n] : counts)
        qInfo().noquote() << QStringLiteral("OBJ=%1 PRIM=%2 source=%3 sdk=%4 firstMissing=%5")
            .arg(QString::fromStdString(group.first)).arg(group.second).arg(n.total).arg(n.retained)
            .arg(n.firstMissing ? QString::number(n.firstMissing) : QStringLiteral("-"));
    qInfo() << "Source records:" << source.size() << "objects retained in SDK detail:" << decoded.size();
}
}
Q_DECLARE_METATYPE(Scene)

// 普通回归验证见证记录和渲染路径；严格重放另要求未通过的危险物、地标控制点实际可选。
class S52ReferenceTest final : public QObject {
    Q_OBJECT
private slots:
    // 仓库附带的 NOAA 样本始终参与；IHO 输入由用户指定的目录或构建目录提供。
    void review_data()
    {
        QTest::addColumn<Scene>("scene");
        const QDir iho(qEnvironmentVariable("ENC_S64_DISPLAY_DIR", QStringLiteral(ENC_S64_DEFAULT_DIR)));
        const QPointF wreck(-76.5779364, 39.2159234);
        QTest::newRow("NOAA-wreck352") << Scene{QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath("US5BALBA.000"),
            {}, 6, 3, wreck, 12000, true, wreck, "WRECKS", 352, "DEPARE#373", {}};
        QTest::newRow("S64-3.1.1-Base") << Scene{iho.filePath("Base/ENC_ROOT/AA5DBASE.000"),
            "012d08bfc42a3c7e7a2e2032020365bb76eca00501efb9ae2c42975c4c77c743", 1, 0,
            {9.91666665, 10.08333335}, 60000, false, {9.8542193, 10.0117818}, "WRECKS", 112, "DEPARE#111", {9.84, 10.06}};
        QTest::newRow("S64-3.1.2-Standard") << Scene{iho.filePath("Standard/ENC_ROOT/AA5STNDR.000"),
            "a6e931ce13ba771bd69041c08357771b8b9579680110b55054219b47bca20430", 1, 0,
            {10.083335, 10.083335}, 70000, false, {10.15545, 10.10963}, "LNDMRK", 2, "LNDARE#189", {10.083335, 10.119205}};
        QTest::newRow("S64-3.1.3-Other") << Scene{iho.filePath("Other/ENC_ROOT/AA5OTHER.000"),
            "719bcc67c2ee27ae7cf6993ce3f07aa4b3e9361dee16a527b5f7f0d921050e01", 1, 0,
            {10.25, 10.08333335}, 60000, true, {10.3113588, 10.0229631}, "WEDKLP", 64, "DEPARE#68", {10.245, 10.13}};
    }

    // 同时保留源数据、读取层和绘制层的观测，避免把背景填色当成危险物已绘制。
    void review()
    {
        QFETCH(Scene, scene);
        const auto& [file, digest, edition, update, center, scale, soundings, position, kind, rcid,
                     background, landPoint] = scene;
        const bool strict = qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") == 1;
        if (!digest.isEmpty() && !QFile::exists(file) && !strict && !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR"))
            QSKIP("Set ENC_S64_DISPLAY_DIR to the S-64 3.1 ENC Display directory to run the IHO references.");
        QFile input(file);
        QVERIFY2(input.open(QFile::ReadOnly), qPrintable(file));
        if (!digest.isEmpty())
            QCOMPARE(QCryptographicHash::hash(input.readAll(), QCryptographicHash::Sha256).toHex(), digest);
        input.close();
        const auto catalog = enc::readCatalog(std::filesystem::u8path(QFileInfo(file).absolutePath().toUtf8().toStdString()));
        QVERIFY2(catalog.errors.empty(), catalog.errors.empty() ? "" : catalog.errors.front().c_str());
        QCOMPARE(catalog.cells.size(), std::size_t(1));
        const auto& cell = catalog.cells.front();
        QCOMPARE(cell.edition, edition);
        QCOMPARE(cell.update, update);
        const auto chart = enc::readDayChart(cell);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        auto dataset = openSource(file);
        QVERIFY(dataset);
        const auto source = sourceRecords(*dataset);
        const Record target{kind.toStdString(), rcid};
        QVERIFY(source.count(target));
        QCOMPARE(source.at(target), 1);
        // RCID 是海图源记录号，与 OGR 层内 FID 的编号不同。
        auto* layer = dataset->GetLayerByName(target.first.c_str());
        QCOMPARE(layer->SetAttributeFilter(qPrintable(QStringLiteral("RCID=%1").arg(rcid))), OGRERR_NONE);
        OGRFeatureUniquePtr feature{layer->GetNextFeature()};
        QVERIFY(feature && feature->GetGeometryRef());
        QCOMPARE(wkbFlatten(feature->GetGeometryRef()->getGeometryType()), wkbPoint);
        auto* point = feature->GetGeometryRef()->toPoint();
        QVERIFY(std::abs(point->getX() - position.x()) < 1e-7 && std::abs(point->getY() - position.y()) < 1e-7);
        std::set<Record> decoded;
        for (const auto& obj : chart.objects) {
            Record key{obj.objectClass, obj.recordId};
            QVERIFY(source.count(key));
            QVERIFY(decoded.insert(key).second);
        }
        reportInventory(source, decoded);
        enc::qt::MapView map;
        map.resize(1440, 1440);
        map.setCatalog(&catalog);
        enc::DepthDisplaySettings settings{10, 10, soundings};
        settings.displayCategory = cell.id == "AA5DBASE" ? 0 : (cell.id == "AA5STNDR" ? 1 : 2);
        settings.symbolizedBoundaries = !digest.isEmpty();
        if (!digest.isEmpty()) settings.textGroups.clear();
        map.setDepthDisplaySettings(settings);
        map.setDayChart(0, &chart);
        map.setView({center.x(), center.y()}, scale);
        const auto view = map.viewport();
        QVERIFY(std::abs(view.scale - scale) < 1.);
        // 按相同地理变换取样，避免把固定窗口像素误用于另一种字体 DPI。
        const auto pixel = [&view](QPointF lonLat) {
            return QPoint(qRound((lonLat.x() - view.bounds.left()) * view.pixelsPerDegree),
                          qRound((-lonLat.y() - view.bounds.top()) * view.pixelsPerDegree));
        };
        const QPoint probe = pixel(position);
        QVERIFY(map.rect().contains(probe));
        QImage frame(map.size(), QImage::Format_RGB32);
        map.render(&frame);
        // 取官方图上独立的陆地内部控制点；LANDA 的桌面 RGB 由固定版 DAY_BRIGHT 提供。
        if (!digest.isEmpty()) {
            const auto land = pixel(landPoint);
            QVERIFY(map.rect().contains(land));
            QCOMPARE(frame.pixelColor(land), QColor(201, 185, 122));
        }
        const QString output = qEnvironmentVariable("ENC_S52_FRAME_DIR");
        if (!output.isEmpty())
            QVERIFY(frame.save(QDir(output).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".png")));
        QStringList hits;
        for (const auto& hit : map.featuresAt(probe))
            hits.append(QString::fromStdString(hit.feature.objectClass) + "#" + QString::number(hit.feature.recordId));
        QVERIFY2(hits.contains(background), qPrintable(hits.join(", ")));
        const bool picked = hits.contains(kind + "#" + QString::number(rcid));
        qInfo().noquote() << QStringLiteral("target=%1#%2 source=yes decoded=%3 picked=%4 hits=[%5] pixel=(%6,%7) rgb=%8 dpi=%9")
            .arg(kind).arg(rcid).arg(decoded.count(target)).arg(picked).arg(hits.join(","))
            .arg(probe.x()).arg(probe.y()).arg(frame.pixelColor(probe).name()).arg(map.logicalDpiX());
        QVERIFY2(picked, qPrintable(kind + "#" + QString::number(rcid) + " missing at source position"));
    }
};

QTEST_MAIN(S52ReferenceTest)
#include "s52_reference_test.moc"
