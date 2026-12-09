// 通过 Qt 的真实绘制和鼠标事件验证海图单元覆盖、空洞及经度接边。
#include "main_window.h"
#include "native_demo_window.h"
#include <enc/qt/map_view.h>
#include <enc/catalog.h>

#include <QApplication>
#include <QAction>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFutureWatcher>
#include <QImage>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTouchEvent>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

using enc::qt::MapView;

namespace {

// 用明确的顶点次序构造经纬度矩形，东西两端可跨越 180 度。
enc::Polygon rectangle(double west, double east, double south, double north)
{
    enc::Polygon polygon;
    polygon.outer = {{west, south}, {east, south}, {east, north},
                     {west, north}, {west, south}};
    return polygon;
}

// 构造一个仅含覆盖数据的单元，独立于外部样图版本。
enc::Cell cell(const char* id, enc::Polygon polygon)
{
    enc::Cell result{};
    result.id = id;
    result.scale = 50000;
    result.coverage.push_back(std::move(polygon));
    return result;
}

// 捕获真实鼠标释放产生的选中信号，空白处可以报告 -1 或不产生信号。
int clickMap(MapView& view, QPoint point)
{
    QSignalSpy selection(&view, &MapView::cellPicked);
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, point);
    return selection.isEmpty() ? -1 : selection.last().first().toInt();
}

// 使用同一窗口尺寸，令不同形状的点选和绘制结果可比较。
void openView(MapView& view, const enc::Catalog& catalog)
{
    view.resize(800, 600);
    view.show();
    view.setCatalog(&catalog);
    view.fitAll();
    QApplication::processEvents();
}

// 平板界面按需弹出目录；集成用例点选图幅前走同一个入口。
void openCatalogDrawer(MainWindow& window, const QTreeWidget& list)
{
    if (list.isVisible()) return;
    auto* button=window.findChild<QPushButton*>("catalogButton");
    QVERIFY(button);
    QTest::mouseClick(button,Qt::LeftButton);
    QTRY_VERIFY(list.isVisible());
}

// 将用户选择的目录转为文件系统原生路径，保留 Windows 中文目录名。
std::filesystem::path nativePath(const QString& directory)
{
#ifdef Q_OS_WIN
    return std::filesystem::path(directory.toStdWString());
#else
    return std::filesystem::path(QFile::encodeName(directory).constData());
#endif
}

} // namespace

// 仅磁盘集成用例需要通过环境变量提供海图目录。
class CoverageTest : public QObject
{
    Q_OBJECT

private slots:
    // 对照完整覆盖区，验证孔洞和显式无数据区在画面和点选中均有效。
    void noDataAreas()
    {
        enc::Catalog full;
        full.cells.push_back(cell("FULL", rectangle(-10, 10, -8, 8)));
        MapView view;
        openView(view, full);
        const QImage fullImage = view.grab().toImage();
        QCOMPARE(clickMap(view, view.rect().center()), 0);

        enc::Catalog hole = full;
        hole.cells[0].coverage[0].holes.push_back(rectangle(-4, 4, -4, 4).outer);
        view.setCatalog(&hole);
        view.fitAll();
        const QImage holeImage = view.grab().toImage();
        QVERIFY(holeImage != fullImage);
        QCOMPARE(clickMap(view, view.rect().center()), -1);

        enc::Catalog excluded = full;
        excluded.cells[0].exclusions.push_back(rectangle(-4, 4, -4, 4));
        view.setCatalog(&excluded);
        view.fitAll();
        const QImage excludedImage = view.grab().toImage();
        QVERIFY(excludedImage != fullImage);
        QCOMPARE(clickMap(view, view.rect().center()), -1);
        view.setCatalog(nullptr);
    }

    // 分别定位两个分离的单元，点选应返回对应目录索引。
    void disjointCells()
    {
        enc::Catalog catalog;
        catalog.cells.push_back(cell("WEST", rectangle(-65, -61, 9, 11)));
        catalog.cells.push_back(cell("EAST", rectangle(12, 16, 9, 11)));
        MapView view;
        openView(view, catalog);
        view.focusCell(0);
        QCOMPARE(clickMap(view, view.rect().center()), 0);
        view.focusCell(1);
        QCOMPARE(clickMap(view, view.rect().center()), 1);
    }

    // 跨日界线的窄条应能在 180 度点选，同时不能占据本初子午线。
    void antimeridian()
    {
        enc::Catalog catalog;
        catalog.cells.push_back(cell("DATE", rectangle(178, -178, -4, 4)));
        auto frame = cell("FRAME", rectangle(-5, 5, -5, 5));
        frame.coverage[0].holes.push_back(rectangle(-3, 3, -3, 3).outer);
        catalog.cells.push_back(std::move(frame));
        MapView view;
        openView(view, catalog);
        view.focusCell(0);
        QCOMPARE(clickMap(view, view.rect().center()), 0);
        view.focusCell(1);
        QCOMPARE(clickMap(view, view.rect().center()), -1);
    }

    // 拖动让空洞跟随鼠标移动；滚轮缩放后，指针下方的地理位置应保持不动。
    void panAndZoomAroundCursor()
    {
        auto chart = cell("RING", rectangle(-10, 10, -8, 8));
        chart.coverage[0].holes.push_back(rectangle(-1, 1, -1, 1).outer);
        enc::Catalog catalog;
        catalog.cells.push_back(std::move(chart));
        MapView view;
        openView(view, catalog);
        const QPoint center = view.rect().center();
        const QPoint dragged = center + QPoint(150, 0);
        QCOMPARE(clickMap(view, center), -1);
        QSignalSpy selections(&view, &MapView::cellPicked);
        QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, center);
        QMouseEvent move(QEvent::MouseMove, QPointF(dragged), QPointF(view.mapToGlobal(dragged)),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &move);
        QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, dragged);
        QCOMPARE(selections.count(), 0);
        QCOMPARE(clickMap(view, center), 0);
        QCOMPARE(clickMap(view, dragged), -1);

        const QImage before = view.grab().toImage();
        QWheelEvent wheel(QPointF(dragged), QPointF(view.mapToGlobal(dragged)), {},
                          QPoint(0, 240), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&view, &wheel);
        QVERIFY(before != view.grab().toImage());
        QCOMPARE(clickMap(view, dragged), -1);
    }

    // 验证原生画布子控件与传统画布的触点都能交给地图宿主。
    void tabletGestures_data()
    {
        QTest::addColumn<bool>("native");
        QTest::newRow("coverage") << false;
        QTest::newRow("native") << true;
    }

    // 用 Qt 触屏事件序列覆盖轻触、长按、拖动、捏合和系统取消。
    void tabletGestures()
    {
        QFETCH(bool,native);
        enc::Catalog catalog;
        catalog.cells.push_back(cell("TOUCH",rectangle(-10,10,-8,8)));
        MapView view;
        if (native) view.enableNativeRendering();
        view.enableTabletInteraction();
        openView(view,catalog);
        auto* device=QTest::createTouchDevice(QTouchDevice::TouchScreen);
        auto touch=QTest::touchEvent(&view,device,false);
        QSignalSpy picks(&view,&MapView::mapClicked);
        const QPoint middle(400,300);

        touch.press(0,middle,&view).commit();
        QCOMPARE(picks.count(),0);
        touch.release(0,middle,&view).commit();
        QCOMPARE(picks.count(),1);
        QCOMPARE(picks.takeFirst().first().toPointF(),QPointF(middle));

        touch.press(0,middle,&view).commit();
        QTRY_COMPARE(picks.count(),1);
        touch.release(0,middle,&view).commit();
        QCOMPARE(picks.count(),1);
        picks.clear();

        const auto beforeDrag=view.viewport();
        const auto dragged=middle+QPoint(90,30);
        touch.press(0,middle,&view).commit();
        touch.move(0,dragged,&view).commit();
        touch.release(0,dragged,&view).commit();
        QCOMPARE(picks.count(),0);
        QVERIFY(view.viewport().bounds.center().x()<beforeDrag.bounds.center().x());
        QCOMPARE(view.viewport().pixelsPerDegree,beforeDrag.pixelsPerDegree);

        const auto worldAt=[&](QPointF pixel) {
            const auto camera=view.viewport();
            return camera.bounds.topLeft()+pixel/camera.pixelsPerDegree;
        };
        const QPoint pinchStart(380,240),pinchEnd(414,269);
        const auto worldAnchor=worldAt(pinchStart);
        touch.press(0,pinchStart-QPoint(40,0),&view).press(1,pinchStart+QPoint(40,0),&view).commit();
        touch.move(0,pinchEnd-QPoint(80,0),&view).move(1,pinchEnd+QPoint(80,0),&view).commit();
        QCOMPARE(view.viewport().pixelsPerDegree,2*beforeDrag.pixelsPerDegree);
        QVERIFY((worldAt(pinchEnd)-worldAnchor).manhattanLength()<1e-9);
        touch.release(1,pinchEnd+QPoint(80,0),&view).stationary(0).commit();
        const auto beforeFollowingFinger=view.viewport();
        touch.move(0,pinchEnd,&view).commit();
        const auto moved=view.viewport().bounds.center().x()-beforeFollowingFinger.bounds.center().x();
        QVERIFY(std::abs(moved+80/beforeFollowingFinger.pixelsPerDegree)<1e-9);
        touch.release(0,pinchEnd,&view).commit();
        QCOMPARE(picks.count(),0);

        touch.press(0,middle,&view).commit();
        QTouchEvent cancel(QEvent::TouchCancel,device);
        QApplication::sendEvent(&view,&cancel);
        touch.release(0,middle,&view).commit();
        QTest::qWait(550);
        QCOMPARE(picks.count(),0);

        const auto beforeButton=view.viewport();
        view.zoomBySteps(-1);
        QVERIFY(view.viewport().pixelsPerDegree<beforeButton.pixelsPerDegree);
        QVERIFY((view.viewport().bounds.center()-beforeButton.bounds.center()).manhattanLength()<1e-9);
        QCOMPARE(clickMap(view,middle),0);
    }

    // 可选的集成用例用真实目录读取元数据，并等待同一个地图控件完成绘制。
    void catalogFromDisk()
    {
        const QString directory = qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY");
        if (directory.isEmpty())
            QSKIP("Set ENC_TEST_CELL_DIRECTORY to test a local S-57 chart directory.");

        QElapsedTimer timer;
        timer.start();
        const auto catalog = enc::readCatalog(nativePath(directory));
        for (const auto& error : catalog.errors)
            qWarning().noquote() << QString::fromStdString(error);
        QVERIFY(catalog.errors.empty());
        QVERIFY(!catalog.cells.empty());
        QCOMPARE(enc::residentDatasetCount(), std::size_t{0});

        for (const auto& item : catalog.cells) {
            QVERIFY(!item.id.empty());
            QVERIFY(item.scale > 0);
            QVERIFY(item.update >= 0);
            QVERIFY(!item.coverage.empty());
        }

        MapView view;
        QSignalSpy frames(&view, &MapView::coverageFramePainted);
        openView(view, catalog);
        QTRY_VERIFY_WITH_TIMEOUT(!frames.isEmpty(), 5000);
        QCOMPARE(enc::residentDatasetCount(), std::size_t{0});
        qInfo() << "ENC cells:" << catalog.cells.size()
                << "directory read to coverage paint (ms):" << timer.elapsed();
    }
    // 用已核验版次的原始边线控制点，端到端检查有效区和无数据区的点选。
    void realCoverageControlPoints()
    {
        const QDir samples(qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY"));
        QFile source(samples.filePath("US3WA03M.000"));
        if (qEnvironmentVariableIsEmpty("ENC_TEST_CELL_DIRECTORY") || !source.open(QIODevice::ReadOnly))
            QSKIP("US3WA03M reference cell is optional.");
        const auto hash = QCryptographicHash::hash(source.readAll(), QCryptographicHash::Sha256).toHex();
        if (hash != "b46d137000be5bf9f7c468a4534a7d9e28066b3b4b23b3a48bad8524101d69e1")
            QSKIP("Control points were independently checked for edition 32, update 0.");
        source.close();
        QTemporaryDir sample;
        QVERIFY(sample.isValid());
        QVERIFY(source.copy(QDir(sample.path()).filePath("US3WA03M.000")));
        auto catalog = enc::readCatalog(nativePath(sample.path()));
        QVERIFY(catalog.errors.empty());
        QCOMPARE(catalog.cells.size(), std::size_t{1});

        // 用中心为空的微小定位框将独立经纬度放在窗口中心；框自身不会命中。
        MapView view;
        const double lon = -125.748825871;
        const auto pickAtLatitude = [&](double lat) {
            auto frame = cell("LOCATOR", rectangle(lon - .002, lon + .002, lat - .002, lat + .002));
            frame.coverage.front().holes.push_back(rectangle(lon - .001, lon + .001, lat - .001, lat + .001).outer);
            catalog.cells.push_back(std::move(frame));
            openView(view, catalog);
            view.focusCell(1);
            const int picked = clickMap(view, view.rect().center());
            catalog.cells.pop_back();
            return picked;
        };
        QCOMPARE(pickAtLatitude(46.415247195), 0);
        QCOMPARE(pickAtLatitude(46.123994505), -1);
    }

    // 用同一镜头比较加入远处单元前后的可见画面、首帧耗时与详细数据驻留量。
    void fixedViewportWithRemoteCell()
    {
        const QDir samples(qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY"));
        const QString focusName = QStringLiteral("US3WA03M.000");
        const QString distantName = QStringLiteral("US2FAS04.000");
        if (qEnvironmentVariableIsEmpty("ENC_TEST_CELL_DIRECTORY")
            || !samples.exists(focusName) || !samples.exists(distantName)) {
            QSKIP("This benchmark uses US3WA03M.000 and US2FAS04.000.");
        }

        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        const QDir subset(scratch.path());
        QVERIFY(QFile::copy(samples.filePath(focusName), subset.filePath(focusName)));
        QImage reference;
        for (int count = 1; count <= 2; ++count) {
            if (count == 2)
                QVERIFY(QFile::copy(samples.filePath(distantName), subset.filePath(distantName)));

            MapView view;
            view.resize(800, 600);
            view.show();
            QApplication::processEvents();

            QElapsedTimer timer;
            qint64 firstPaintMs = -1;
            connect(&view, &MapView::coverageFramePainted, &view,
                    [&timer, &firstPaintMs]() { firstPaintMs = timer.elapsed(); });
            timer.start();
            const auto catalog = enc::readCatalog(nativePath(subset.absolutePath()));
            QVERIFY(catalog.errors.empty());
            QCOMPARE(static_cast<int>(catalog.cells.size()), count);
            const auto focus = std::find_if(catalog.cells.begin(), catalog.cells.end(),
                [](const enc::Cell& unit) { return unit.id == "US3WA03M"; });
            QVERIFY(focus != catalog.cells.end());
            view.setCatalog(&catalog);
            view.focusCell(static_cast<int>(focus - catalog.cells.begin()));
            QTRY_VERIFY_WITH_TIMEOUT(firstPaintMs >= 0, 5000);
            QCOMPARE(enc::residentDatasetCount(), std::size_t{0});

            const QImage frame = view.grab().toImage();
            if (count == 1)
                reference = frame;
            else
                QVERIFY(frame == reference);
            qInfo() << "fixed viewport, catalog cells:" << count
                    << "fresh scan to first visible paint (ms):" << firstPaintMs
                    << "resident detail datasets:" << enc::residentDatasetCount();
        }
    }

    // 用真实窗体切换单元及日间开关，检查异步结果只属于最后一次选择。
    void dayModeInMainWindow()
    {
        const QDir samples(qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY"));
        const QString west = QStringLiteral("US3WA03M");
        const QString pacific = QStringLiteral("US2FAS04");
        if (qEnvironmentVariableIsEmpty("ENC_TEST_CELL_DIRECTORY") ||
            !samples.exists(west + ".000") || !samples.exists(pacific + ".000"))
            QSKIP("This integration test uses two optional reference cells.");
        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        for (const auto& id : {west, pacific})
            QVERIFY(QFile::copy(samples.filePath(id + ".000"), QDir(scratch.path()).filePath(id + ".000")));

        MainWindow window;
        auto* map=window.findChild<MapView*>();
        QVERIFY(map);
        map->setFixedSize(800,600);
        window.show();
        window.openDirectory(scratch.path());
        auto* list = window.findChild<QTreeWidget*>();
        auto* toggle = window.findChild<QAction*>("dayChartAction");
        auto* status = window.findChild<QLabel*>("dayChartStatus");
        auto* locate = window.findChild<QPushButton*>("locateCellButton");
        QVERIFY(list && map && toggle && status && locate);
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, 15000);
        // 按名字选中真实行，通过定位按钮切换绘制目标。
        const auto choose = [&window,list,locate](const QString& id) {
            openCatalogDrawer(window,*list);
            const auto found = list->findItems(id, Qt::MatchExactly);
            QCOMPARE(found.size(), 1);
            QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier,
                              list->visualItemRect(found.front()).center());
            QTest::mouseClick(locate,Qt::LeftButton);
        };
        choose(west);
        choose(pacific);
        choose(west);
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("正在显示 US3WA03M 的海图。"), 15000);
        const auto day=enc::reference::demoFrame(*map);
        QVERIFY(!day.isNull());
        toggle->trigger();
        QVERIFY(status->text().isEmpty());
        QVERIFY(enc::reference::demoFrame(*map)!=day);
        toggle->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(status->text(), QStringLiteral("正在显示 US3WA03M 的海图。"), 15000);
        QCOMPARE(enc::reference::demoFrame(*map),day);
    }

    // 在旧目录完成但结果仍在 GUI 消息队列时切换，核对最终列表和点选详情。
    void replaceDirectoryInMainWindow()
    {
        const QString directory = qEnvironmentVariable("ENC_TEST_CELL_DIRECTORY");
        const QDir samples(directory);
        const QString chosen = QStringLiteral("US2FAS04");
        const QString file = chosen + QStringLiteral(".000");
        if (directory.isEmpty() || !samples.exists(file))
            QSKIP("This window integration test uses US2FAS04.000.");

        QTemporaryDir scratch;
        QVERIFY(scratch.isValid());
        QVERIFY(QFile::copy(samples.filePath(file), QDir(scratch.path()).filePath(file)));

        MainWindow window;
        window.show();
        auto* list = window.findChild<QTreeWidget*>();
        auto* map = window.findChild<MapView*>();
        QVERIFY(list);
        QVERIFY(map);
        QStringList published;
        connect(list->model(), &QAbstractItemModel::rowsInserted, &window,
                [list, &published](const QModelIndex& parent, int first, int last) {
            for (int row = first; row <= last; ++row)
                published.append(list->model()->index(row, 0, parent).data().toString());
        });

        window.openDirectory(directory);
        auto* previous = window.findChild<QFutureWatcherBase*>();
        QVERIFY(previous);
        // 直接等待后台任务完成。Qt 5 的 watcher 状态要在之后分派 GUI 事件才会更新。
        previous->waitForFinished();
        QCOMPARE(list->topLevelItemCount(), 0);
        window.openDirectory(scratch.path());
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, 15000);
        QCOMPARE(published, QStringList{chosen});
        auto* item = list->topLevelItem(0);
        QCOMPARE(item->text(0), chosen);
        QCOMPARE(item->text(1), QStringLiteral("1:1500000"));

        openCatalogDrawer(window,*list);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier,
                          list->visualItemRect(item).center());
        const auto labels = window.findChildren<QLabel*>();
        const auto details = std::find_if(labels.cbegin(), labels.cend(), [&chosen](const QLabel* label) {
            return label->text().contains(chosen) && label->text().contains(QStringLiteral("1:1500000"));
        });
        QVERIFY(details != labels.cend());
        QVERIFY((*details)->text().split('\n').last().simplified() == QStringLiteral("已应用更新号 0"));
        QCOMPARE(clickMap(*map, map->rect().center()), 0);
        QCOMPARE(list->currentItem(), item);
    }
};

QTEST_MAIN(CoverageTest)
#include "coverage_test.moc"
