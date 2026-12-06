// 通过 Qt Demo 的目录与菜单入口重放固定港图，在中心像素核对相机、源对象和水深设置。
#include "main_window.h"
#include <enc/qt/map_view.h>

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QLabel>
#include <QListWidget>
#include <QOpenGLWidget>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <cmath>

namespace {
using enc::qt::MapView;
using enc::qt::FeatureHit;
const QString published = QStringLiteral("正在显示 US5BALBA 的海图。");

// 命中须同时匹配单元、对象类和 S-57 的 RCID。
bool hasRecord(const std::vector<FeatureHit>& hits, const char* kind, int record)
{
    return std::any_of(hits.begin(), hits.end(), [&](const FeatureHit& hit) {
        return hit.cellId == "US5BALBA" && hit.feature.objectClass == kind && hit.feature.recordId == record;
    });
}

// 将预期源经纬度与实际控件中心对照，同时核对真实显示比例尺。
bool centered(const MapView& map, double lon, double lat)
{
    const auto view = map.viewport();
    return std::abs(view.bounds.center().x() - lon) < 1e-8 &&
           std::abs(view.bounds.center().y() + lat) < 1e-8 && std::abs(view.scale - 12000) < 1e-6;
}
}

// 正常回归检验窗口定位、源沉船命中及参考样本切换。
class ReferenceSceneTest final : public QObject {
    Q_OBJECT
private slots:
    // 命令行初始场景、重复菜单选择和用户修改画面之后均可恢复同一组设置及像素。
    void replayAndRepeat()
    {
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* buoy = window.findChild<QAction*>("buoy12");
        auto* contour = window.findChild<QAction*>("safety-contour");
        auto* actual = window.findChild<QListWidget*>("effectiveSafetyContours");
        auto* color = window.findChild<QComboBox*>("chartColorScheme");
        auto* depth = window.findChild<QDoubleSpinBox*>("safetyDepthInput");
        auto* layer = window.findChild<QAction*>("dayChartAction");
        QVERIFY(map && status && buoy && contour && actual && color && depth && layer);
        map->setFixedSize(800, 600);
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR), "safety-contour");
        // 扫描期间改选一次；随后发布的旧目录回调也应服从最新场景。
        buoy->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), published, 15000);
        QVERIFY(centered(*map, -76.5773056, 39.2145106));
        QCOMPARE(map->depthDisplaySettings().safetyContour, 10.);
        QCOMPARE(map->depthDisplaySettings().safetyDepth, 10.);
        QVERIFY(!map->depthDisplaySettings().showSoundings);
        const QPoint center(400, 300);
        const auto hits = map->featuresAt(center);
        QVERIFY(hasRecord(hits, "LIGHTS", 23) && hasRecord(hits, "BOYLAT", 14));
        const auto first = map->grab().toImage();
        contour->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), published, 15000);
        QVERIFY(centered(*map, -76.5757471, 39.2224300));
        QVERIFY(map->depthDisplaySettings().showSoundings);
        QVERIFY(hasRecord(map->featuresAt(center), "DEPCNT", 572));
        QVERIFY(actual->count() == 1 && actual->item(0)->text().contains("15.2 米"));
        color->setCurrentText(QStringLiteral("夜间"));
        depth->setValue(2);
        layer->setChecked(false);
        buoy->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), published, 15000);
        QCOMPARE(map->grab().toImage(), first);
        QCOMPARE(map->colorScheme(), enc::ColorScheme::Day);
        QCOMPARE(depth->value(), 10.);
        map->fitAll();
        buoy->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), published, 15000);
        QCOMPARE(map->grab().toImage(), first);
    }

    // 港图中心必须能选中原始沉船及其下方水域。
    void wreckReference()
    {
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        QVERIFY(map && status);
        map->setFixedSize(800, 600);
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR), "wreck352");
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), published, 15000);
        QVERIFY(centered(*map, -76.5779364, 39.2159234));
        const auto hits = map->featuresAt(QPointF(400, 300));
        QVERIFY(hasRecord(hits, "DEPARE", 373));
        QStringList records;
        for (const auto& hit : hits)
            records << QStringLiteral("%1 #%2").arg(QString::fromStdString(hit.feature.objectClass)).arg(hit.feature.recordId);
        const auto message = QStringLiteral("US5BALBA 6/3（-76.5779364, 39.2159234）；"
                                            "期望 WRECKS #352，VALSOU=3.1；实际命中 %1").arg(records.join(", "));
        qInfo().noquote() << message;
        QVERIFY2(hasRecord(hits, "WRECKS", 352), qPrintable(message));

        // 通过真实菜单切换后端；有硬件时往返，无可用上下文时应自动回到原图。
        auto* backend = window.findChild<QAction*>("gpuRenderingAction");
        QVERIFY(backend && !backend->isChecked());
        const auto raster = map->grab().toImage();
        QSignalSpy changed(map, &MapView::gpuRenderingChanged);
        backend->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(), 5000);
        QCOMPARE(backend->isChecked(), map->gpuRenderingEnabled());
        if (map->gpuRenderingEnabled()) {
            QVERIFY(!map->gpuRenderer().isEmpty());
            auto* canvas = map->findChild<QOpenGLWidget*>("gpuMapCanvas");
            auto* scheme = window.findChild<QComboBox*>("chartColorScheme");
            QVERIFY(canvas && scheme && scheme->count() == 3);
            const auto day = canvas->grabFramebuffer();
            QVERIFY(!day.isNull());
            scheme->setCurrentIndex(2);
            const auto night = canvas->grabFramebuffer();
            QVERIFY(!night.isNull() && day != night);
            scheme->setCurrentIndex(0);
            QCOMPARE(canvas->grabFramebuffer(), day);
            QVERIFY(centered(*map, -76.5779364, 39.2159234));
            QVERIFY(hasRecord(map->featuresAt(QPointF(400, 300)), "WRECKS", 352));
            backend->trigger();
        }
        QTRY_VERIFY_WITH_TIMEOUT(!map->gpuRenderingEnabled() && !backend->isChecked(), 5000);
        QVERIFY(centered(*map, -76.5779364, 39.2159234));
        QCOMPARE(map->grab().toImage(), raster);
    }

    // 从普通窗口依次发布三个官方测试单元，检查每次命令行预设定位到新图的真实视口。
    void officialPages()
    {
        const QDir directory(qEnvironmentVariable("ENC_S64_DISPLAY_DIR", QStringLiteral(ENC_S64_DEFAULT_DIR)));
        if (!directory.exists("Base/ENC_ROOT/AA5DBASE.000") &&
            !qEnvironmentVariableIsSet("ENC_S64_DISPLAY_DIR") &&
            qEnvironmentVariableIntValue("ENC_REQUIRE_REFERENCE_PORTRAYAL") != 1)
            QSKIP("Set ENC_S64_DISPLAY_DIR to replay the IHO display pages.");
        struct Page { const char *folder, *id, *cell; double lon, lat, scale; };
        const Page pages[] = {
            {"Base", "s64-base", "AA5DBASE", 9.91666665, 10.08333335, 60000},
            {"Standard", "s64-standard", "AA5STNDR", 10.083335, 10.083335, 70000},
            {"Other", "s64-other", "AA5OTHER", 10.25, 10.08333335, 60000}
        };
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        QVERIFY(map && status);
        map->setFixedSize(800, 600);
        window.show();
        for (const auto& page : pages) {
            const QDir root(directory.filePath(QString::fromLatin1(page.folder) + "/ENC_ROOT"));
            QVERIFY2(root.exists(QString::fromLatin1(page.cell) + ".000"), qPrintable(root.path()));
            window.openDirectory(root.path(), QString::fromLatin1(page.id));
            QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("正在显示 %1 的海图。").arg(page.cell), 15000);
            const auto view = map->viewport();
            QVERIFY(std::abs(view.bounds.center().x() - page.lon) < 1e-7 &&
                    std::abs(view.bounds.center().y() + page.lat) < 1e-7 &&
                    std::abs(view.scale - page.scale) < 1.);
            const auto hits = map->featuresAt(QPointF(400, 300));
            QVERIFY(!hits.empty());
            for (const auto& hit : hits)
                QVERIFY(hit.cellId == page.cell);
        }
        // 同一 IHO 单元内用菜单切换三类沉船，地图中心应能选中菜单给出的源记录号。
        const auto base = directory.filePath("Base/ENC_ROOT");
        window.openDirectory(base, "wreck112");
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("正在显示 AA5DBASE 的海图。"), 15000);
        for (const int record : {112, 113, 77}) {
            const auto id = QStringLiteral("wreck%1").arg(record);
            auto* action = window.findChild<QAction*>(id);
            QVERIFY(action);
            action->trigger();
            // 改变比例尺后，必须等后台发布新视口的拼图帧。
            const auto picked = [&] {
                const auto hits = map->featuresAt(QPointF(400, 300));
                return std::any_of(hits.begin(), hits.end(), [record](const FeatureHit& hit) {
                    return hit.cellId == "AA5DBASE" && hit.feature.objectClass == "WRECKS" &&
                           hit.feature.recordId == record;
                });
            };
            QTRY_VERIFY_WITH_TIMEOUT(picked(), 15000);
        }
    }

    // 目录缺少对象或更新时指出实际版本，保持当前画面，不将未匹配的资料用于参考场景。
    void missingReferenceEdition()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        MainWindow window;
        auto* map = window.findChild<MapView*>();
        auto* buoy = window.findChild<QAction*>("buoy12");
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        QVERIFY(map && status && buoy);
        window.show();
        window.openDirectory(folder.path(), "buoy12");
        QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains("第 6 版、更新 3"), 15000);
        const auto base = QStringLiteral("US5BALBA.000");
        QVERIFY(QFile::copy(QDir(QStringLiteral(ENC_UPDATE_FIXTURE_DIR)).filePath(base), folder.filePath(base)));
        window.openDirectory(folder.path(), "buoy12");
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), published, 15000);
        QVERIFY(window.statusBar()->currentMessage().contains("第 6 版、更新 0"));
        const auto view = map->viewport();
        buoy->trigger();
        QCOMPARE(map->viewport().bounds, view.bounds);
        QCOMPARE(map->depthDisplaySettings().safetyContour, 30.);
    }
};

QTEST_MAIN(ReferenceSceneTest)
#include "reference_scene_test.moc"
