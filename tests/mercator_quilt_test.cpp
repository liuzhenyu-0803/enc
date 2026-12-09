// 用巴尔的摩三张真实 S-57 图幅验证 Web Mercator 宿主的接边、点选、缓存和相机切换。
#include "main_window.h"
#include <enc/qt/quilt_overlay.h>

#include <QCheckBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QtTest>
#include <QOpenGLWidget>
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace {
using enc::qt::OverlayFrame;
using enc::qt::QuiltOverlay;
using enc::qt::ViewportCharts;

constexpr enc::GeoPoint seam{-76.575, 39.222};
constexpr enc::GeoPoint west{-76.576, 39.222};
constexpr enc::GeoPoint east{-76.574, 39.222};
constexpr enc::GeoPoint north{-76.575, 39.227};
const QStringList harborCells{"US3MD1AA", "US5BALBA", "US5BALBB"};

// 独立使用球面墨卡托闭式解，让点选真值不依赖 SDK 的投影或选图实现。
QPointF world(enc::GeoPoint point)
{
    const double pi = std::acos(-1.);
    const double phi = point.lat * pi / 180.;
    return {(point.lon + 180.) / 360., .5 - std::log(std::tan(pi / 4. + phi / 2.)) / (2. * pi)};
}

// 将地理中心置于窗口中心；中心纬度处的水平地面距离决定每个世界的像素宽度。
OverlayFrame camera(enc::GeoPoint center, double denominator, QRectF canvas = {0,0,800,600}, double dpi = 96.)
{
    const double pixels = 40075016.68557849 * std::cos(center.lat * std::acos(-1.) / 180.) * dpi / (.0254 * denominator);
    const auto origin = canvas.center() - pixels * world(center);
    return {{pixels, 0, 0, pixels, origin.x(), origin.y()}, canvas, denominator};
}

// 将已发布帧画在透明表面，逐像素检查是否覆盖以及有无泄露到图外。
QImage render(const QuiltOverlay& overlay, const OverlayFrame& frame, const ViewportCharts& charts)
{
    QImage image(frame.screenRect.size().toSize(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    overlay.paint(painter, frame, charts);
    painter.end();
    return image;
}

// 图幅选用优先级与本项断言无关，排序后检查实际可见集合。
QStringList visibleCells(const enc::Catalog& catalog, const ViewportCharts& charts)
{
    QStringList ids;
    for (const auto& layer : charts.layers)
        ids << QString::fromStdString(catalog.cells.at(layer.patch.index).id);
    ids.sort();
    return ids;
}

// 同一屏幕位置的各个命中都应来自实际负责该像素的图幅。
void verifySource(const QuiltOverlay& overlay, const OverlayFrame& frame, const ViewportCharts& charts,
                  QPointF pixel, const char* expected)
{
    QVERIFY(frame.screenRect.contains(pixel));
    const auto hits = overlay.featuresAt(pixel, frame, charts, 96.);
    QVERIFY2(!hits.empty(), expected);
    for (const auto& hit : hits)
        QCOMPARE(QString::fromStdString(hit.cellId), QString::fromLatin1(expected));
}

// 窗口截图使用逻辑像素，保持与鼠标事件相同的坐标。
QImage snapshot(QWidget& canvas)
{
    const auto image=canvas.findChild<QOpenGLWidget*>("nativeGlCanvas")->grabFramebuffer();
    return image.scaled(canvas.size(),Qt::IgnoreAspectRatio,Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
}
} // namespace

// 分别从 SDK 独立宿主和真实 Demo 入口验证同一趟沿岸到港区的操作。
class MercatorQuiltTest final : public QObject {
    Q_OBJECT
private slots:
    // 从总览进入三图接缝，检查底图透明度、唯一来源和预算内往返的真实解码次数。
    void realCellsThroughSeam()
    {
        auto catalog = std::make_shared<enc::Catalog>(enc::readCatalog(std::filesystem::u8path(ENC_QUILT_FIXTURE_DIR)));
        QCOMPARE(catalog->cells.size(), std::size_t(3));
        QVERIFY(catalog->errors.empty());
        // 加入只有摘要、没有源文件的远图；如果错误地解码它们，统计或错误列表会改变。
        for (int i = 0; i < 32; ++i) {
            enc::Cell distant;
            distant.id = "FAR" + std::to_string(i);
            distant.scale = 12000;
            distant.usage = 5;
            const double lon = 5. + i;
            distant.coverage = {{{{lon,30},{lon+.5,30},{lon+.5,30.5},{lon,30.5},{lon,30}}, {}}};
            catalog->cells.push_back(std::move(distant));
        }
        QuiltOverlay overlay(catalog);
        const auto overview = camera(seam, 120000);
        const auto overviewCharts = overlay.prepare(overview);
        QVERIFY(overviewCharts.errors.empty());
        QCOMPARE(visibleCells(*catalog, overviewCharts), QStringList{"US3MD1AA"});
        QCOMPARE(overviewCharts.stats.decodes, std::size_t(1));
        verifySource(overlay, overview, overviewCharts, overview.worldToScreen.map(world(west)), "US3MD1AA");

        const auto detail = camera(seam, 20000);
        const auto detailCharts = overlay.prepare(detail);
        QVERIFY(detailCharts.errors.empty());
        QCOMPARE(visibleCells(*catalog, detailCharts), harborCells);
        QCOMPARE(detailCharts.stats.decodes, std::size_t(3));
        QVERIFY(detailCharts.stats.bytes <= detailCharts.stats.budgetBytes);
        const auto at = [&](enc::GeoPoint p) { return detail.worldToScreen.map(world(p)); };
        verifySource(overlay, detail, detailCharts, at(west), "US5BALBA");
        verifySource(overlay, detail, detailCharts, at(east), "US5BALBB");
        verifySource(overlay, detail, detailCharts, at(north), "US3MD1AA");
        // 即使点击容差跨越接缝，两侧相邻的逻辑像素也只返回自己一侧的记录。
        verifySource(overlay, detail, detailCharts, at(seam) - QPointF(.5,0), "US5BALBA");
        verifySource(overlay, detail, detailCharts, at(seam) + QPointF(.5,0), "US5BALBB");
        const auto image = render(overlay, detail, detailCharts);
        const auto middle = at(seam).toPoint();
        for (double fraction : {0., .25, .5, .75}) {
            auto shifted = detail;
            shifted.worldToScreen *= QTransform::fromTranslate(fraction, 0);
            const auto shiftedImage = fraction == 0. ? image : render(overlay, shifted, detailCharts);
            for (int y = -8; y <= 8; ++y)
                for (int x = -6; x <= 6; ++x)
                    QCOMPARE(qAlpha(shiftedImage.pixel(middle + QPoint(x,y))), 255);
        }
        // 逐次撤掉一幅已选图层，核对该方的真实笔迹消失且其他图没有在其下重复绘制。
        const auto verifyOwnerPixels = [&](enc::GeoPoint p, const char* id) {
            auto remaining = detailCharts;
            auto& layers = remaining.layers;
            layers.erase(std::remove_if(layers.begin(), layers.end(), [&](const auto& layer) {
                return catalog->cells.at(layer.patch.index).id == id;
            }), layers.end());
            QCOMPARE(layers.size(), std::size_t(2));
            const auto otherCells = render(overlay, detail, remaining);
            const auto pixel = at(p).toPoint();
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const auto sample = pixel + QPoint(dx,dy);
                    QCOMPARE(qAlpha(image.pixel(sample)), 255);
                    QCOMPARE(qAlpha(otherCells.pixel(sample)), 0);
                }
            }
        };
        verifyOwnerPixels(west, "US5BALBA");
        verifyOwnerPixels(east, "US5BALBB");
        verifyOwnerPixels(north, "US3MD1AA");
        // 底图可把同一海区显示在任意相邻世界；平移整圈复用原帧时笔迹和命中仍落在原像素。
        for (const int shift : {-1, 1}) {
            auto wrapped = detail;
            wrapped.worldToScreen.translate(shift, 0);
            const auto copy = render(overlay, wrapped, detailCharts);
            const QRect strip(middle - QPoint(6,8), QSize(13,17));
            QCOMPARE(copy.copy(strip), image.copy(strip));
            verifySource(overlay, wrapped, detailCharts, at(east), "US5BALBB");
        }

        const auto emptyFrame = camera({-50,10}, 20000);
        const auto emptyCharts = overlay.prepare(emptyFrame);
        QVERIFY(emptyCharts.layers.empty() && emptyCharts.errors.empty());
        QCOMPARE(emptyCharts.stats.decodes, std::size_t(3));
        QVERIFY(overlay.featuresAt(emptyFrame.screenRect.center(), emptyFrame, emptyCharts, 96.).empty());
        QImage transparent(image.size(), image.format());
        transparent.fill(Qt::transparent);
        QCOMPARE(render(overlay, emptyFrame, emptyCharts), transparent);
        QCOMPARE(render(overlay, overview, detailCharts), transparent);
        QVERIFY(overlay.featuresAt(overview.screenRect.center(), overview, detailCharts, 96.).empty());
        // 已交给宿主的帧与后台新选图相互独立。
        verifySource(overlay, detail, detailCharts, at(west), "US5BALBA");
        QCOMPARE(visibleCells(*catalog, overlay.prepare(overview)), QStringList{"US3MD1AA"});
        const auto returned = overlay.prepare(detail);
        QCOMPARE(visibleCells(*catalog, returned), harborCells);
        QCOMPARE(returned.stats.decodes, detailCharts.stats.decodes);
        QVERIFY(returned.stats.hits > detailCharts.stats.hits);
    }

    // 东港图保留目录覆盖但详细来源消失后，其责任范围应重新分给沿岸图。
    void missingHarborFallsBackToCoast()
    {
        auto catalog = std::make_shared<enc::Catalog>(enc::readCatalog(std::filesystem::u8path(ENC_QUILT_FIXTURE_DIR)));
        const auto missing = std::find_if(catalog->cells.begin(), catalog->cells.end(), [](const auto& cell) {
            return cell.id == "US5BALBB";
        });
        QVERIFY(missing != catalog->cells.end());
        missing->sourcePath = missing->sourcePath.parent_path() / "missing" / "US5BALBB.000";
        QuiltOverlay overlay(catalog);
        const auto frame = camera(seam, 20000);
        const auto charts = overlay.prepare(frame);
        QCOMPARE(charts.errors.size(), std::size_t(1));
        QVERIFY(charts.errors.front().find("US5BALBB") != std::string::npos);
        const QStringList survivors{"US3MD1AA", "US5BALBA"};
        QCOMPARE(visibleCells(*catalog, charts), survivors);
        const auto eastPixel = frame.worldToScreen.map(world(east));
        verifySource(overlay, frame, charts, eastPixel, "US3MD1AA");
        verifySource(overlay, frame, charts, frame.worldToScreen.map(world(west)), "US5BALBA");
        const auto image = render(overlay, frame, charts);
        QCOMPARE(qAlpha(image.pixel(eastPixel.toPoint())), 255);
        auto onlyWest = charts;
        auto& layers = onlyWest.layers;
        layers.erase(std::remove_if(layers.begin(), layers.end(), [&](const auto& layer) {
            return catalog->cells.at(layer.patch.index).id == "US3MD1AA";
        }), layers.end());
        QCOMPARE(qAlpha(render(overlay, frame, onlyWest).pixel(eastPixel.toPoint())), 0);
    }

    // 从正常目录和场景入口触发异步选图；实际点击核对最后呈现的帧和开关。
    void demoCameraChanges()
    {
        MainWindow window;
        window.show();
        window.openDirectory(QStringLiteral(ENC_QUILT_FIXTURE_DIR), "mercator-quilt");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QLabel*>("quiltFrameStatus"), 30000);
        auto* status = window.findChild<QLabel*>("quiltFrameStatus");
        auto* canvas = window.findChild<QWidget*>("overlayCanvas");
        auto* hit = window.findChild<QLabel*>("overlayHit");
        auto* visible = window.findChild<QCheckBox*>("overlayVisible");
        auto* overview = window.findChild<QPushButton*>("quiltOverview");
        auto* detail = window.findChild<QPushButton*>("quiltSeam");
        QVERIFY(canvas && hit && visible && overview && detail);
        const auto published = [&](double scale, const QStringList& cells) {
            auto actual = status->property("cells").toStringList();
            actual.sort();
            return !status->property("pending").toBool() && actual == cells &&
                   std::abs(status->property("scale").toDouble() - scale) < 1.;
        };
        const QStringList coast{"US3MD1AA"};
        QTRY_VERIFY_WITH_TIMEOUT(published(120000., coast), 30000);
        // 连续切换近景与总览，最后一次仍停在总览；旧的港图结果不得覆盖它。
        detail->click();
        QVERIFY(status->property("pending").toBool());
        QCoreApplication::processEvents();
        QTest::mouseClick(overview, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(published(120000., coast), 30000);
        const auto pick = [&](enc::GeoPoint p, const char* id) {
            const auto frame = camera(seam, status->property("scale").toDouble(), QRectF(canvas->rect()), canvas->logicalDpiX());
            const auto pixel = frame.worldToScreen.map(world(p)).toPoint();
            QVERIFY(canvas->rect().adjusted(24,24,-24,-24).contains(pixel));
            QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, pixel);
            QVERIFY2(hit->text().contains(QString::fromLatin1(id)), qPrintable(hit->text()));
            for (const auto& other : harborCells)
                if (other != QString::fromLatin1(id))
                    QVERIFY2(!hit->text().contains(other), qPrintable(hit->text()));
        };
        pick(west, "US3MD1AA");
        QTest::mouseClick(detail, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(published(20000., harborCells), 30000);
        pick(west, "US5BALBA");
        pick(east, "US5BALBB");
        pick(north, "US3MD1AA");
        const auto on = snapshot(*canvas);
        visible->click();
        QVERIFY(!visible->isChecked());
        QVERIFY(hit->text().isEmpty());
        const auto off = snapshot(*canvas);
        QVERIFY(on != off);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, canvas->rect().center());
        QVERIFY(hit->text().isEmpty());
        visible->click();
        QTRY_VERIFY_WITH_TIMEOUT(published(20000., harborCells), 30000);
        QCOMPARE(snapshot(*canvas), on);
        pick(east, "US5BALBB");
        const auto decoded = status->property("decodes").toULongLong();
        QTest::mouseClick(overview, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(published(120000., coast), 30000);
        QTest::mouseClick(detail, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(published(20000., harborCells), 30000);
        QCOMPARE(status->property("decodes").toULongLong(), decoded);
        // 从沿岸总览用真实拖动离开三幅图，开关前后整张底图应逐像素一致。
        QTest::mouseClick(overview, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(published(120000., coast), 30000);
        const int y = canvas->height() / 2;
        const QPoint from(canvas->width() - 32, y), to(32, y);
        for (int i = 0; i < 12; ++i) {
            QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, from);
            QMouseEvent move(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &move);
            QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, to);
        }
        QTRY_VERIFY_WITH_TIMEOUT(published(120000., {}), 30000);
        const auto outside = snapshot(*canvas);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, canvas->rect().center());
        QCOMPARE(hit->text(), QStringLiteral("此处未命中海图要素"));
        visible->click();
        QCOMPARE(snapshot(*canvas), outside);
    }
};

QTEST_MAIN(MercatorQuiltTest)
#include "mercator_quilt_test.moc"
