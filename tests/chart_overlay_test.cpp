// 用原港图的控制点和独立宿主画布检验单元叠加的图示、点选与有效绘制范围。
#include <enc/day_chart.h>
#include <enc/qt/chart_overlay.h>
#include <enc/qt/map_view.h>
#include <enc/qt/quilt_overlay.h>
#include "../sdk/qt/day_portrayal.h"
#include "../sdk/qt/geo_path.h"
#include "../sdk/qt/coverage_portrayal.h"

#include <QPainter>
#include <QtTest>
#include <QtMath>
#include <algorithm>

namespace {
using enc::qt::ChartOverlay;
using enc::qt::FeatureHit;
using enc::qt::OverlayFrame;

constexpr enc::GeoPoint wreck{-76.5779364, 39.2159234};
constexpr enc::GeoPoint contour{-76.5753935, 39.2203875};

// 由对象所属单元、类别和 RCID 共同定位源记录。
auto record(const std::vector<FeatureHit>& hits, const char* cell, const char* kind, int id)
{
    return std::find_if(hits.begin(), hits.end(), [&](const auto& hit) {
        return hit.cellId == cell && hit.feature.objectClass == kind && hit.feature.recordId == id;
    });
}

// 构造有外环的矩形海域，供测试将覆盖、空洞和排除区放在不同像素。
enc::Polygon box(double west, double east, double south, double north)
{
    return {{{west,south}, {east,south}, {east,north}, {west,north}, {west,south}}, {}};
}

// 在指定几何中写入一个可辨认的浅水区，供覆盖与世界副本两种测试复用。
enc::DayChart waterChart(const enc::Polygon& polygon)
{
    enc::DayChart chart;
    chart.objects.push_back({"DEPARE", "", 7});
    enc::DayFeature area;
    area.areas = {polygon};
    area.depthMin = 1.8;
    area.depthMax = 3.6;
    area.objectIndex = 0;
    chart.features.push_back(area);
    return chart;
}

// 沿用港图基准中的线色容差识别抗锯齿像素；与旧画面的对照仍逐像素相等。
int countInk(const QImage& patch, QRgb color, int tolerance = 0)
{
    int count = 0;
    for (int y = 0; y < patch.height(); ++y) {
        for (int x = 0; x < patch.width(); ++x) {
            const auto pixel = patch.pixel(x,y);
            if (std::max({std::abs(qRed(pixel) - qRed(color)), std::abs(qGreen(pixel) - qGreen(color)),
                          std::abs(qBlue(pixel) - qBlue(color))}) <= tolerance)
                ++count;
        }
    }
    return count;
}
}

// 叠加使用调用方给出的屏幕矩形和地理变换，并且宿主对既有底图保持所有权。
class ChartOverlayTest final : public QObject {
    Q_OBJECT
private slots:
    // 宿主可在不同颜色附件上分别画图面和文字，两次提交均遵守裁剪与已有透明度。
    void separateGraphicsAndText()
    {
        using enc::qt::ChartPass;
        const auto coast = box(0,2,0,1.4);
        enc::Cell cell;
        cell.id = "TEXT";
        cell.coverage = {coast};
        auto chart = waterChart(coast);
        chart.objects.push_back({"LNDARE","Harbor",8,{{"OBJNAM","Harbor"}}});
        enc::ChartGeometry label;
        label.objectIndex = 1;
        label.primitive = 3;
        label.areas = {coast};
        chart.lookupFeatures.push_back(label);
        ChartOverlay overlay(cell,chart);
        OverlayFrame frame{QTransform(100,0,0,100,10,150),QRectF(0,0,220,170),6000};
        frame.screenClip.emplace();
        frame.screenClip->addRect(QRectF(20,20,175,120));
        QImage background(220,170,QImage::Format_ARGB32_Premultiplied);
        background.fill(QColor(32,54,76,130));
        const auto draw = [&](std::initializer_list<ChartPass> passes) {
            auto image = background.copy();
            for (auto pass : passes) {
                QPainter p(&image);
                overlay.paint(p,frame,{},enc::ColorScheme::Day,pass);
            }
            return image;
        };
        const auto graphics = draw({ChartPass::Graphics}), text = draw({ChartPass::Text});
        QVERIFY(graphics != text);
        QVERIFY(text != background);
        QCOMPARE(text.pixel(30,130),background.pixel(30,130));
        QVERIFY(graphics.pixel(30,130) != background.pixel(30,130));
        const auto combined = draw({ChartPass::Graphics,ChartPass::Text});
        QCOMPARE(combined,draw({ChartPass::All}));
        QVERIFY(combined != graphics);
        QCOMPARE(combined.pixel(15,30),background.pixel(15,30));
    }

    // NOAA 第 6 版更新 3 的制度线 #588 沿实际单元东缘。以未截字样的同一源线独立复验。
    void baltimoreSystemBoundary()
    {
        const auto catalog = enc::readCatalog(std::filesystem::u8path(ENC_UPDATE_FIXTURE_DIR));
        QCOMPARE(catalog.cells.size(), std::size_t(1));
        const auto& cell = catalog.cells.front();
        const auto full = enc::readDayChart(cell);
        QVERIFY2(full.error.empty(), full.error.c_str());
        enc::DayChart only;
        only.objects = full.objects;
        for (const auto& geometry : full.lookupFeatures)
            if (full.objects.at(geometry.objectIndex).objectClass == "M_NSYS" &&
                full.objects.at(geometry.objectIndex).recordId == 588)
                only.lookupFeatures.push_back(geometry);
        QCOMPARE(only.lookupFeatures.size(), std::size_t(1));
        auto control = cell;
        control.coverage = {box(-77, -76, 39, 40)};
        control.exclusions.clear();
        ChartOverlay clipped(cell, only, enc::qt::OverlayProjection::WebMercator);
        ChartOverlay original(control, only, enc::qt::OverlayProjection::WebMercator);
        const auto pi = std::acos(-1.);
        const double scale = 2 * pi * 6378137. * .9996 * 1.2502500630497932;
        const double centerX = .5 + wreck.lon / 360.;
        const double centerY = .5 - std::asinh(std::tan(wreck.lat * pi / 180.)) / (2 * pi);
        const OverlayFrame frame{QTransform(scale, 0, 0, scale, 1061. - centerX * scale, 601.5 - centerY * scale),
                                 QRectF(1471, 0, 14, 1203), 6093.02978515625};
        enc::DepthDisplaySettings settings;
        settings.displayPixelsPerMm = 3072. / 312.;
        const auto paint = [&](const ChartOverlay& overlay) {
            QImage target(1490, 1203, QImage::Format_ARGB32_Premultiplied);
            target.fill(Qt::transparent);
            QPainter painter(&target);
            overlay.paint(painter, frame, settings);
            painter.end();
            return target.copy(frame.screenRect.toRect());
        };
        const auto reference = paint(original), observed = paint(clipped);
        QCOMPARE(observed, reference);
        QPoint hit;
        int ink = 0;
        for (int y = 0; y < observed.height(); ++y)
            for (int x = 0; x < observed.width(); ++x)
                if (qAlpha(observed.pixel(x, y)) > 64) {
                    ++ink;
                    hit = QPoint(x + 1471, y);
                }
        QVERIFY(ink > 40);
        // 独立读取上游完整帧，只在测试时比对十处字样的纵向区间。
        const QString frameFile = QFINDTESTDATA("data/portrayal-reference/us5balba-352-opencpn-gl.png");
        const QImage fromOpenCpn(frameFile);
        QVERIFY(!fromOpenCpn.isNull());
        const auto expected = fromOpenCpn.copy(frame.screenRect.toRect());
        const auto bands = [](const QImage& image, auto isInk) {
            std::vector<std::pair<int,int>> rows;
            for (int y = 0; y < image.height(); ++y) {
                bool occupied = false;
                for (int x = 0; x < image.width() && !occupied; ++x)
                    occupied = isInk(image.pixel(x,y));
                if (!occupied) continue;
                if (rows.empty() || y > rows.back().second + 1)
                    rows.emplace_back(y,y);
                else
                    rows.back().second = y;
            }
            return rows;
        };
        const auto sourceRows = bands(expected,[&](QRgb p) { return p != expected.pixel(0,0); });
        const auto overlayRows = bands(observed,[](QRgb p) { return qAlpha(p) > 64; });
        QCOMPARE(sourceRows.size(), std::size_t(10));
        QCOMPARE(overlayRows.size(), sourceRows.size());
        for (std::size_t i = 0; i < sourceRows.size(); ++i) {
            QVERIFY(std::abs(overlayRows[i].first - sourceRows[i].first) <= 2);
            QVERIFY(std::abs(overlayRows[i].second - sourceRows[i].second) <= 2);
        }
        const auto hits = clipped.featuresAt(hit, frame, 192., settings);
        QVERIFY(record(hits, "US5BALBA", "M_NSYS", 588) != hits.end());
        // 视口中只有海图外的字样时，拼接规划也须实际加载提供它的单元。
        enc::qt::QuiltOverlay quilt(std::make_shared<const enc::Catalog>(catalog));
        const auto prepared = quilt.prepare(frame, {}, settings, 192.);
        QCOMPARE(prepared.layers.size(), std::size_t(1));
        QImage target(1490, 1203, QImage::Format_ARGB32_Premultiplied);
        target.fill(Qt::transparent);
        QPainter painter(&target);
        quilt.paint(painter, frame, prepared, settings);
        painter.end();
        QCOMPARE(target.copy(frame.screenRect.toRect()), observed);
        const auto fromQuilt = quilt.featuresAt(hit, frame, prepared, 192., settings);
        QVERIFY(record(fromQuilt, "US5BALBA", "M_NSYS", 588) != fromQuilt.end());
    }

    // 与同一条未裁的真实 MARSYS51 指令逐像素对照，限制放行位置、文字类别和源边可见性。
    void boundaryMarksOutsideCoverage()
    {
        const auto full = box(0, .2, -.4, 0), west = box(0, .1, -.4, 0);
        enc::Cell cell;
        cell.id = "EDGE";
        cell.coverage = {west};
        enc::DayChart chart;
        chart.objects.push_back({"M_NSYS", "", 9});
        enc::ChartGeometry geom;
        geom.objectIndex = 0;
        geom.primitive = 3;
        geom.separateBoundary = true;
        geom.areas = {west};
        geom.visibleEdges = {{{.1, -.01}, {.1, -.39}}};
        geom.scaleMinimum = 20000;
        chart.lookupFeatures = {geom};
        enc::DepthDisplaySettings settings;
        settings.displayPixelsPerMm = 5;
        const OverlayFrame frame{QTransform(1000, 0, 0, 1000, 10, 0), QRectF(0, 0, 210, 400), 12000};
        const auto host = qRgb(232, 242, 225);
        const auto paint = [&](const ChartOverlay& overlay, const OverlayFrame& f,
                               QRect hostClip = QRect(0, 0, 210, 400)) {
            QImage image(210, 400, QImage::Format_ARGB32_Premultiplied);
            image.fill(host);
            QPainter painter(&image);
            painter.setClipRect(hostClip);
            overlay.paint(painter, f, settings);
            painter.end();
            return image;
        };
        ChartOverlay edge(cell, chart);
        auto wholeCell = cell;
        wholeCell.coverage = {full};
        const auto whole = paint(ChartOverlay(wholeCell, chart), frame);
        const auto clipped = paint(edge, frame);
        const QRect letters(112, 14, 8, 370);
        QCOMPARE(clipped.copy(letters), whole.copy(letters));
        std::vector<QPoint> exterior;
        for (int y = letters.top(); y <= letters.bottom(); ++y)
            for (int x = letters.left(); x <= letters.right(); ++x)
                if (whole.pixel(x, y) != host)
                    exterior.emplace_back(x, y);
        QVERIFY(exterior.size() > 30);
        const auto mark = exterior[exterior.size() / 2];
        auto hits = edge.featuresAt(mark, frame, 96, settings);
        QVERIFY(record(hits, "EDGE", "M_NSYS", 9) != hits.end());
        // 简化线在中段向海图外偏约 1.2 个物理像素，文字仍归真实弯曲的 FSPT 源边。
        auto bend = chart;
        auto& sourceLine = bend.lookupFeatures.front().visibleEdges.front();
        sourceLine = {{.1,-.01},{.0988,-.04},{.0988,-.10},{.0988,-.20},
                      {.0988,-.30},{.0988,-.34},{.1,-.37},{.1,-.39}};
        auto curved = cell;
        auto& ring = curved.coverage.front().outer;
        ring = {{0,-.01}};
        ring.insert(ring.end(), sourceLine.begin(), sourceLine.end());
        ring.push_back({0,-.39});
        ring.push_back(ring.front());
        const ChartOverlay curvedEdge(curved,bend);
        const auto curvedPixels = paint(curvedEdge,frame);
        QCOMPARE(curvedPixels.copy(letters), paint(ChartOverlay(wholeCell,bend),frame).copy(letters));
        QPoint curvedMark;
        for (int y = 50; y < 325; ++y)
            for (int x = letters.left(); x <= letters.right(); ++x)
                if (curvedPixels.pixel(x,y) != host) curvedMark = {x,y};
        QVERIFY(!curvedMark.isNull());
        hits = curvedEdge.featuresAt(curvedMark, frame, 96, settings);
        QVERIFY(record(hits, "EDGE", "M_NSYS", 9) != hits.end());
        // 视口只剩下伸出的像素。源边仍在视口外，重新排字会错误改变周期。
        auto narrow = frame;
        narrow.screenRect = letters;
        QCOMPARE(paint(edge, narrow).copy(letters), whole.copy(letters));
        hits = edge.featuresAt(mark, narrow, 96, settings);
        QVERIFY(record(hits, "EDGE", "M_NSYS", 9) != hits.end());
        const QRect keep(0, 0, mark.x(), 400);
        QCOMPARE(paint(edge, frame, keep).pixel(mark), host);
        auto sharedClip = frame;
        sharedClip.screenClip.emplace();
        sharedClip.screenClip->addRect(keep);
        QCOMPARE(paint(edge, sharedClip).pixel(mark), host);
        QVERIFY(edge.featuresAt(mark, sharedClip, 96, settings).empty());
        auto hole = wholeCell;
        hole.exclusions.push_back(box(.1, .17, -.4, 0));
        ChartOverlay excluded(hole, chart);
        QCOMPARE(paint(excluded, frame).pixel(mark), host);
        QVERIFY(excluded.featuresAt(mark, frame, 96, settings).empty());
        auto hidden = chart;
        hidden.lookupFeatures.front().visibleEdges.clear();
        QCOMPARE(paint(ChartOverlay(cell, hidden), frame).pixel(mark), host);
        // 图形整体超出比例尺、类别隐藏时也不能伸出或点中。
        auto overview = frame;
        overview.scaleDenominator = 20001;
        QCOMPARE(paint(edge, overview).pixel(mark), host);
        QVERIFY(edge.featuresAt(mark, overview, 96, settings).empty());
        // 墨卡托多图宿主：同一个外缘字样可以伸入底图，邻幅出现后其像素和点选归邻幅。
        auto neighbor = cell;
        neighbor.id = "EAST";
        neighbor.coverage = {box(.1, .2, -.4, 0)};
        const auto catalog = std::make_shared<enc::Catalog>();
        catalog->cells = {cell, neighbor};
        using namespace enc::qt;
        constexpr auto merc = OverlayProjection::WebMercator;
        QuiltOverlay quilt(catalog);
        ViewportCharts charts;
        charts.layers.push_back(
            {{0, geo::coveragePath(cell, merc), {}, {}}, std::make_shared<DayPortrayal>(chart, .05, merc)});
        const OverlayFrame mercFrame{QTransform(360000, 0, 0, 360000, 10 - 180000, -180000), frame.screenRect, 12000};
        const auto quiltPixel = [&](const OverlayFrame& f) {
            QImage image(210, 400, QImage::Format_ARGB32_Premultiplied);
            image.fill(host);
            QPainter painter(&image);
            quilt.paint(painter, f, charts, settings);
            painter.end();
            return image.pixel(mark);
        };
        auto mercNarrow = mercFrame;
        mercNarrow.screenRect = letters;
        QVERIFY(quiltPixel(mercNarrow) != host);
        hits = quilt.featuresAt(mark, mercNarrow, charts, 96, settings);
        QVERIFY(record(hits, "EDGE", "M_NSYS", 9) != hits.end());
        const auto original = charts.layers.front().patch.mask;
        enc::Cell assigned = cell;
        assigned.coverage = {box(0, .09, -.4, 0)};
        charts.layers.front().patch.mask = geo::coveragePath(assigned, merc);
        QCOMPARE(quiltPixel(mercNarrow), host);
        QVERIFY(quilt.featuresAt(mark, mercNarrow, charts, 96, settings).empty());
        charts.layers.front().patch.mask = original;
        charts.layers.insert(charts.layers.begin(), {{1, geo::coveragePath(neighbor, merc), {}, {}},
                                                     std::make_shared<DayPortrayal>(enc::DayChart{}, .15, merc)});
        QCOMPARE(quiltPixel(mercNarrow), host);
        QVERIFY(quilt.featuresAt(mark, mercNarrow, charts, 96, settings).empty());
        settings.displayCategory = 0;
        QCOMPARE(paint(edge, frame).pixel(mark), host);
        QVERIFY(edge.featuresAt(mark, frame, 96, settings).empty());
    }

    // 港图沉船、周围浅水色和安全等深线须与已经验收的同尺度 MapView 笔迹相同。
    void harborMatchesReference()
    {
        const auto catalog = enc::readCatalog(std::filesystem::u8path(ENC_UPDATE_FIXTURE_DIR));
        QCOMPARE(catalog.cells.size(), std::size_t{1});
        const auto& cell = catalog.cells.front();
        QVERIFY(cell.id == "US5BALBA");
        QCOMPARE(cell.edition, 6);
        QCOMPARE(cell.update, 3);
        const auto chart = enc::readDayChart(cell);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        enc::DepthDisplaySettings settings{10, 10, false};
        settings.textGroups.clear();
        const enc::GeoPoint center{wreck.lon, (wreck.lat + contour.lat) / 2};
        enc::qt::MapView reference;
        reference.resize(760, 540);
        reference.setCatalog(&catalog);
        reference.setDayChart(0, &chart);
        reference.setDepthDisplaySettings(settings);
        reference.setView(center, 12000);

        const double pixels = reference.viewport().pixelsPerDegree;
        QTransform transform;
        transform.translate(reference.width() / 2., reference.height() / 2.);
        transform.scale(pixels, pixels);
        transform.translate(-center.lon, center.lat);
        const OverlayFrame frame{transform, QRectF(reference.rect()), 12000};
        ChartOverlay overlay(cell, chart);
        QImage original(reference.size(), QImage::Format_RGB32);
        original.setDotsPerMeterX(qRound(reference.logicalDpiX() / .0254));
        original.setDotsPerMeterY(qRound(reference.logicalDpiY() / .0254));
        QImage actual = original.copy();
        reference.render(&original);
        QPainter painter(&actual);
        // 安全线紧邻无数据区。此处先铺旧视图相同的背景，以便连抗锯齿边缘也能逐像素比较。
        enc::qt::CoveragePortrayal::noData(painter, frame.screenRect, reference.logicalDpiX(), enc::ColorScheme::Day);
        overlay.paint(painter, frame, settings);
        painter.end();

        const QPoint hull = transform.map(QPointF(wreck.lon, -wreck.lat)).toPoint();
        const QPoint line = transform.map(QPointF(contour.lon, -contour.lat)).toPoint();
        const auto atHull = overlay.featuresAt(hull, frame, reference.logicalDpiX(), settings);
        const auto ship = record(atHull, "US5BALBA", "WRECKS", 352);
        const auto water = record(atHull, "US5BALBA", "DEPARE", 373);
        QVERIFY(ship != atHull.end() && water != atHull.end() && ship < water);
        QVERIFY(ship->feature.attribute("VALSOU") == "3.1");
        const auto atLine = overlay.featuresAt(line, frame, reference.logicalDpiX(), settings);
        const auto safety = record(atLine, "US5BALBA", "DEPCNT", 583);
        QVERIFY(safety != atLine.end() && safety->feature.attribute("VALDCO") == "15.2");

        const int radius = qCeil(18 * reference.logicalDpiX() / 96.);
        for (const auto& anchor : {hull, line}) {
            const auto patch = QRect(anchor, QSize(1, 1)).adjusted(-radius, -radius, radius, radius);
            QVERIFY(actual.rect().contains(patch));
            QCOMPARE(actual.copy(patch), original.copy(patch));
        }
        const auto hullPixels = actual.copy(QRect(hull - QPoint(12,12), QSize(25,25)));
        QVERIFY(countInk(hullPixels, qRgb(115,182,239)) > 10);
        // 从原顶点沿空间边 863 到第 9 段中点，避开覆盖原采样窗的航标。原版 GL 的 13×13 窗在
        // 10 米设置下有 39 个 DEPSC 像素；5 米设置下为 26 个 DEPCN 像素。
        constexpr enc::GeoPoint clearSegment{-76.5761014,39.2215621};
        const QPoint onContour=transform.map(QPointF(clearSegment.lon,-clearSegment.lat)).toPoint();
        const QRect lineSample(onContour-QPoint(6,6),QSize(13,13));
        QVERIFY(actual.rect().contains(lineSample));
        QCOMPARE(actual.copy(lineSample),original.copy(lineSample));
        const auto onSegment=overlay.featuresAt(onContour,frame,reference.logicalDpiX(),settings);
        QVERIFY(record(onSegment,"US5BALBA","DEPCNT",583)!=onSegment.end());
        const auto highlighted=actual.copy(lineSample);
        // 请求 5 米后选中 5.4 米等深线。15.2 米线回到普通 DEPCN，几何和相机保持相同。
        settings.safetyContour=5;
        QImage ordinary=original.copy();
        QPainter other(&ordinary);
        enc::qt::CoveragePortrayal::noData(other,frame.screenRect,reference.logicalDpiX(),enc::ColorScheme::Day);
        overlay.paint(other,frame,settings);
        other.end();
        const auto normal=ordinary.copy(lineSample);
        // Qt 此视口另有与 DEPSC 同色的笔迹，比较相同采样窗切换前后的颜色数量。
        QVERIFY(countInk(highlighted,qRgb(82,90,92),4)>=countInk(normal,qRgb(82,90,92),4)+5);
        QVERIFY(countInk(normal,qRgb(125,137,140),10)>=5);
    }

    // 即使水深面跨越整个画布，视口、宿主裁剪、单元边界、内环及排除区仍分别生效。
    void honorsHostCanvas()
    {
        enc::Cell cell;
        cell.id = "TEST";
        cell.coverage = {box(0, 4, 0, 3)};
        cell.coverage.front().holes.push_back(box(1, 2, 1, 2).outer);
        cell.exclusions = {box(3, 4, 2, 3)};
        const auto chart = waterChart(box(-5, 8, -4, 7));
        ChartOverlay overlay(cell, chart);
        const OverlayFrame frame{QTransform(30, 0, 0, 30, 60, 145), QRectF(30,20,180,120), 12000};

        QImage image(240, 160, QImage::Format_RGB32);
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                image.setPixel(x, y, qRgb((x*3)%256, (y*5)%256, 150));
        const QImage base = image;
        QPainter painter(&image);
        painter.setClipRect(QRect(0,0,170,160));
        painter.translate(11, 7);
        painter.setPen(QPen(Qt::red, 3));
        const auto beforeTransform = painter.worldTransform();
        const auto beforeClip = painter.clipRegion();
        const auto beforeHints = painter.renderHints();
        overlay.paint(painter, frame);
        QCOMPARE(painter.clipRegion(), beforeClip);
        QCOMPARE(painter.renderHints(), beforeHints);
        QCOMPARE(painter.worldTransform(), beforeTransform);
        QCOMPARE(painter.pen(), QPen(Qt::red, 3));
        painter.end();
        const QPoint wet(75, 100);
        QCOMPARE(image.pixel(wet), qRgb(115,182,239));
        const auto wetHits = overlay.featuresAt(wet, frame, image.logicalDpiX());
        QVERIFY(record(wetHits, "TEST", "DEPARE", 7) != wetHits.end());
        // 所有窗口均避开抗锯齿边缘；原底图的渐变应逐像素保存。
        for (const auto& dry : {QPoint(47,60), QPoint(105,100), QPoint(160,70), QPoint(80,143)}) {
            const auto sample = QRect(dry - QPoint(2,2), QSize(5,5));
            QCOMPARE(image.copy(sample), base.copy(sample));
            QVERIFY(overlay.featuresAt(dry, frame, image.logicalDpiX()).empty());
        }
        const QRect hostClipped(172,90,6,16);
        QCOMPARE(image.copy(hostClipped), base.copy(hostClipped));
    }

    // 跨日期线海域的东西两侧在连续宿主经度中相邻，任意相距整圈的相机均给出同一幅图。
    void wrappedHostLongitude()
    {
        enc::Cell cell;
        cell.id = "DATE";
        cell.coverage = {box(179, -179, -1, 1)};
        ChartOverlay overlay(cell, waterChart(cell.coverage.front()));
        QImage base(200, 120, QImage::Format_RGB32);
        base.fill(Qt::magenta);
        QImage first;
        for (const double center : {180., -180., 360. * 1e11 + 180.}) {
            const OverlayFrame frame{QTransform(40, 0, 0, 40, 100 - center * 40, 60), QRectF(base.rect()), 12000};
            QImage image = base;
            QPainter painter(&image);
            overlay.paint(painter, frame);
            painter.end();
            for (const auto& water : {QPoint(80,60), QPoint(120,60)}) {
                QCOMPARE(image.pixel(water), qRgb(115,182,239));
                const auto hits = overlay.featuresAt(water, frame, image.logicalDpiX());
                QVERIFY(record(hits, "DATE", "DEPARE", 7) != hits.end());
            }
            QCOMPARE(image.pixel(20,60), base.pixel(20,60));
            QVERIFY(overlay.featuresAt(QPoint(20,60), frame, image.logicalDpiX()).empty());
            if (first.isNull())
                first = image;
            else
                QCOMPARE(image, first);
        }
        // 超出两圈宽度的无效宿主视口不得写到底图，点选也应为空。
        const OverlayFrame invalid{QTransform(.1, 0, 0, 40, 82, 60), QRectF(base.rect()), 12000};
        QImage image = base;
        QPainter painter(&image);
        overlay.paint(painter, invalid);
        painter.end();
        QCOMPARE(image, base);
        QVERIFY(overlay.featuresAt(QPoint(100,60), invalid, image.logicalDpiX()).empty());
    }
};

QTEST_MAIN(ChartOverlayTest)
#include "chart_overlay_test.moc"
