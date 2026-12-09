// 从 Qt 实窗比较同一宿主相机下两条真实记录的水色、沉船笔迹、空白区及交互。
#include "main_window.h"
#include <enc/gl/chart_base.h>
#include <enc/gl/color.h>
#include <enc/qt/native_objects.h>
#include <enc/qt/chart_overlay.h>
#include <QPainter>
#include <QScreen>
#include "../sdk/qt/chart_palette.h"
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QDoubleSpinBox>
#include <QDir>
#include <QLabel>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOffscreenSurface>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLWidget>
#include <QPushButton>
#include <QWheelEvent>
#include <QtTest>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace {
// 对照两种图形引擎的覆盖。只允许轮廓附近的少量抗锯齿差异。
struct Comparison {
    int samples = 0;
    int missing = 0;
    QRect bounds;
};

// 各像素在另一幅图的给定邻域内应有同类笔迹。反向检查可检出额外图元。
template<class Matches>
Comparison compareMask(const QImage& image, const QImage& other, QRect region, int tolerance, Matches matches,
                       int channelTolerance = 0)
{
    Comparison out;
    for (int y = region.top(); y <= region.bottom(); ++y) {
        for (int x = region.left(); x <= region.right(); ++x) {
            if (!matches(image.pixel(x,y)))
                continue;
            ++out.samples;
            out.bounds |= QRect(x,y,1,1);
            if (matches(other.pixel(x,y)))
                continue;
            // Qt 的定点与 GPU 的纹理插值在同一位置可能相差一个色阶，刚好跨过墨迹阈值。
            const auto a = image.pixel(x,y), b = other.pixel(x,y);
            if (std::max({std::abs(qRed(a)-qRed(b)), std::abs(qGreen(a)-qGreen(b)),
                          std::abs(qBlue(a)-qBlue(b))}) <= channelTolerance)
                continue;
            const auto neighbors = QRect(x-tolerance,y-tolerance,2*tolerance+1,2*tolerance+1).intersected(other.rect());
            bool found = false;
            for (int j = neighbors.top(); j <= neighbors.bottom() && !found; ++j)
                for (int i = neighbors.left(); i <= neighbors.right() && !found; ++i)
                    found = matches(other.pixel(i,j));
            out.missing += !found;
        }
    }
    return out;
}

// 这些 RGB 来自当前 DAY_BRIGHT 显示库。沉船墨迹包括危险圈和 3.1 米标深。
bool water(QRgb pixel) { return std::abs(qRed(pixel)-115)<=1 && std::abs(qGreen(pixel)-182)<=1 && std::abs(qBlue(pixel)-239)<=1; }
bool dark(QRgb pixel) { return std::max({qRed(pixel),qGreen(pixel),qBlue(pixel)}) < 100; }
bool base(QRgb pixel) { return pixel == qRgb(244,246,239); }
// DANGER51 日间图集中部为 RGBA(230,236,245,128)，与水色进行标准透明度合成。
bool wreckFill(QRgb pixel)
{
    return std::abs(qRed(pixel)-173) <= 2 && std::abs(qGreen(pixel)-209) <= 2 &&
           std::abs(qBlue(pixel)-242) <= 2;
}

// 独立计算归一化坐标，以三角形有向边判断测试点是否落入已经编译的水域。
bool insideWater(const enc::qt::NativeObjects& mesh, enc::GeoPoint point)
{
    const double pi = std::acos(-1.);
    const QPointF p = QPointF((point.lon+180.)/360., .5-std::asinh(std::tan(point.lat*pi/180.))/(2*pi)) - mesh.origin;
    const auto side = [&](const auto& a, const auto& b) {
        return (b.x-a.x)*(p.y()-a.y) - (b.y-a.y)*(p.x()-a.x);
    };
    for (std::size_t i = 0; i < mesh.areaVertexCount; i += 3) {
        const auto* v = &mesh.vertices[i];
        const auto ab = side(v[0],v[1]), bc = side(v[1],v[2]), ca = side(v[2],v[0]);
        if ((ab >= 0 && bc >= 0 && ca >= 0) || (ab <= 0 && bc <= 0 && ca <= 0))
            return true;
    }
    return false;
}

// 按下后保留左键状态，把地理锚点真正移到新的屏幕位置。
void drag(QWidget* canvas, QPoint from, QPoint to)
{
    QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, from);
    QMouseEvent move(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas, &move);
    QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, to);
}

// 由宿主围绕鼠标锚点缩放。
void wheel(QWidget* canvas, QPoint point, int steps)
{
    QWheelEvent event(point, canvas->mapToGlobal(point), {}, QPoint(0,120*steps),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(canvas, &event);
}
}

// 使用与菜单、命令行完全相同的读取与渲染入口。
class NativeSceneTest final : public QObject {
    Q_OBJECT
private slots:
    // 跨日期线的真实覆盖、CATCOV=2 孔与 SCAMIN 在重复世界及离开视口时一致。
    void baseCoverageAndScale()
    {
        enc::Cell cell;
        const enc::Polygon area{{{179, -1}, {-179, -1}, {-179, 1}, {179, 1}}, {}};
        cell.coverage = {area};
        cell.exclusions = {{{{179.8, -.2}, {-179.8, -.2}, {-179.8, .2}, {179.8, .2}}, {}}};
        enc::DayChart chart;
        enc::DayFeature waterArea;
        waterArea.depthMin = 1;
        waterArea.depthMax = 2;
        waterArea.areas = {area};
        waterArea.scaleMinimum = 20000;
        chart.features = {waterArea};
        enc::gl::ChartBase base(cell, chart);
        enc::gl::ChartPalette palette{};
        enc::gl::ChartBaseView view{1, .5, 36000, 160, 120, 20000};
        const auto mesh = base.vertices(view, {}, palette);
        QVERIFY(!mesh.empty());
        // 在独立计算的局部位置核对：面内左右均有色，排除孔和外部没有。
        auto inMesh = [](const std::vector<enc::gl::Vertex>& mesh, double x, double y) {
            for (std::size_t i = 0; i < mesh.size(); i += 3) {
                const auto side = [&](int j, int k) {
                    const auto& p = mesh[i + j];
                    const auto& q = mesh[i + k];
                    return (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x);
                };
                const double a = side(0, 1), b = side(1, 2), c = side(2, 0);
                if ((a > 0 && b > 0 && c > 0) || (a < 0 && b < 0 && c < 0))
                    return true;
            }
            return false;
        };
        QVERIFY(inMesh(mesh, -.5 / 360, .1 / 360));
        QVERIFY(inMesh(mesh, .5 / 360, .1 / 360));
        QVERIFY(!inMesh(mesh, 0, 0));
        QVERIFY(!inMesh(mesh, .9 / 360, .1 / 360));
        view.centerX = 0; // 等价世界副本使用相同的局部坐标和图元。
        const auto repeated = base.vertices(view, {}, palette);
        QCOMPARE(repeated.size(), mesh.size());
        for (std::size_t i = 0; i < mesh.size(); ++i) {
            QCOMPARE(repeated[i].x, mesh[i].x);
            QCOMPARE(repeated[i].y, mesh[i].y);
        }
        view.scaleDenominator = 20001;
        // DEPARE 属于 DisplayBase 和 Group 1，超过编码 SCAMIN 仍应绘制。
        QVERIFY(!base.vertices(view, {}, palette).empty());
        view.scaleDenominator = 20000;
        view.centerX = .5;
        QVERIFY(base.vertices(view, {}, palette).empty());
        // 全球覆盖片自身止于日期线时，跨线海图几何与排除区要分别出现在左右两个世界中。
        cell.coverage = {{{{-180, -2}, {180, -2}, {180, 2}, {-180, 2}}, {}}};
        view.centerX = 0.;
        const auto global = enc::gl::ChartBase(cell, chart).vertices(view, {}, palette);
        QVERIFY(inMesh(global, -.5 / 360, .1 / 360));
        QVERIFY(inMesh(global, .5 / 360, .1 / 360));
        QVERIFY(!inMesh(global, -.05 / 360, 0));
        QVERIFY(!inMesh(global, .05 / 360, 0));
    }

    // 源岸线横跨 40 度经度，原生帧只剖分穿过 160 像素视口的边及其相邻端点。
    void tessellateOnlyNearbyCoast()
    {
        enc::Cell cell;
        cell.coverage={{{{-25,-3},{25,-3},{25,2},{-25,2}}, {}}};
        enc::Polygon coast;
        for (int i=0;i<=800;++i)
            coast.outer.push_back({-20.+i*.05,i%2 ? .1 : .2});
        coast.outer.push_back({20,-2});
        coast.outer.push_back({-20,-2});
        enc::DayChart chart;
        enc::DayFeature water;
        water.depthMin=1;
        water.depthMax=2;
        water.areas.push_back(std::move(coast));
        chart.features.push_back(std::move(water));
        enc::gl::ChartBase base(cell,chart);
        const enc::gl::ChartBaseView view{.5,.5,36000,160,120,12000};
        const auto mesh=base.mesh(view,{},enc::gl::ChartPalette{},false,enc::gl::AreaClip::Gpu);
        QVERIFY(!mesh.vertices.empty());
        for (const auto& vertex:mesh.vertices)
            QVERIFY(std::abs(vertex.x)*view.worldPixels < 90.);
        QVERIFY(mesh.vertices.size()<300);
    }

    // 用完整 NOAA 单元和实际宿主 FBO 核对基础面、岸线及动态选中的第 583 号安全线。
    void chartBaseFramebuffer()
    {
        const auto catalog = enc::readCatalog(ENC_UPDATE_FIXTURE_DIR);
        QCOMPARE(catalog.cells.size(), std::size_t(1));
        const auto& cell = catalog.cells.front();
        const auto chart = enc::readDayChart(cell);
        QVERIFY2(chart.error.empty(), chart.error.c_str());
        enc::gl::ChartBase base(cell, chart);
        enc::DepthDisplaySettings settings;
        settings.safetyContour = 10;
        settings.displayPixelsPerMm = 9.84615;
        enc::gl::ChartPalette palette;
        for (std::size_t i = 0; i < palette.size(); ++i) {
            const auto color = enc::qt::chartColor(enc::ColorScheme::Day, static_cast<enc::ChartColor>(i));
            palette[i] = {enc::gl::shaderColorByte(quint8(color.red())),
                          enc::gl::shaderColorByte(quint8(color.green())),
                          enc::gl::shaderColorByte(quint8(color.blue()))};
        }
        QOpenGLContext context;
        QSurfaceFormat format;
        const bool es = QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES;
        format.setRenderableType(es ? QSurfaceFormat::OpenGLES : QSurfaceFormat::OpenGL);
        format.setVersion(3, es ? 0 : 3);
        context.setFormat(format);
        if (!context.create() && QGuiApplication::platformName() == "offscreen" &&
            !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The Qt platform cannot create an offscreen GL context.");
        QVERIFY(context.isValid());
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        QVERIFY(context.makeCurrent(&surface));
        enc::gl::OverlayRenderer renderer;
        std::string error;
        QVERIFY2(
            renderer.initialize([&](const char* n) { return context.getProcAddress(n); }, context.isOpenGLES(), error),
            error.c_str());
        constexpr int size = 160;
        QOpenGLFramebufferObject fbo(size, size);
        QVERIFY(fbo.isValid());
        const auto render = [&](enc::GeoPoint point) {
            const double pi = std::acos(-1.);
            const enc::gl::ChartBaseView view{(point.lon + 180.) / 360.,
                                              .5 - std::asinh(std::tan(point.lat * pi / 180.)) / (2. * pi),
                                              50000000.,
                                              double(size),
                                              double(size),
                                              6093.};
            const auto vertices = base.vertices(view, settings, palette);
            if (vertices.empty() || !renderer.upload(vertices, error) || !fbo.bind())
                return QImage{};
            auto* gl = context.functions();
            gl->glViewport(0, 0, size, size);
            gl->glClearColor(1, 0, 1, 1);
            gl->glClear(GL_COLOR_BUFFER_BIT);
            enc::gl::Frame frame;
            frame.localToClip = {float(2 * view.worldPixels / size),
                                 0,
                                 0,
                                 0,
                                 0,
                                 float(-2 * view.worldPixels / size),
                                 0,
                                 0,
                                 0,
                                 0,
                                 1,
                                 0,
                                 0,
                                 0,
                                 0,
                                 1};
            frame.scissor = {0, 0, size, size};
            renderer.draw(frame);
            return fbo.toImage();
        };
        const auto waterImage = render({-76.5779364, 39.2159234});
        QVERIFY2(!waterImage.isNull(), error.c_str());
        QCOMPARE(waterImage.pixelColor(size / 2, size / 2), QColor(115, 181, 238));
        // 固定版无损基准 (100,40) 陆面内部，由三个已公开控制点独立换算为经纬度。
        QCOMPARE(render({-76.58484402963457, 39.21905032794312}).pixelColor(size / 2, size / 2), QColor(200, 184, 122));
        const enc::GeoPoint safetyVertex{-76.5753935, 39.2203875};
        const auto hasInk = [&](const QImage& image, enc::ChartColor token) {
            const auto& rgb = palette[static_cast<std::size_t>(token)];
            const QColor expected(rgb[0], rgb[1], rgb[2]);
            for (int y = size / 2 - 2; y <= size / 2 + 2; ++y)
                for (int x = size / 2 - 2; x <= size / 2 + 2; ++x)
                    if (image.pixelColor(x, y) == expected)
                        return true;
            return false;
        };
        settings.displayCategory = 0;
        QVERIFY(hasInk(render(safetyVertex), enc::ChartColor::DEPSC));
        settings.safetyContour = 1;
        QVERIFY(!hasInk(render(safetyVertex), enc::ChartColor::DEPSC));
        settings.displayCategory = 2;
        QVERIFY(hasInk(render(safetyVertex), enc::ChartColor::DEPCN));
        // 取真实、未掩蔽的普通 COALNE 空间边，不依赖新加的基础图层自行确定其墨迹。
        const auto coast = std::find_if(chart.features.begin(), chart.features.end(), [](const enc::DayFeature& f) {
            return f.object == enc::DayObject::Coastline && f.coastCategory == 0 && f.positionQuality < 2 &&
                   !f.lines.empty() && f.lines.front().size() > 4;
        });
        QVERIFY(coast != chart.features.end());
        const auto& line = coast->lines.front();
        QVERIFY(hasInk(render(line[line.size() / 2]), enc::ChartColor::CSTLN));
        // 复放与原生参考图等大的九个相邻视口，只计可见几何的编译，不含磁盘或 GL 读回。
        enc::gl::ChartBaseView full{(-76.5779364 + 180) / 360,
                                    .5 - std::asinh(std::tan(qDegreesToRadians(39.2159234))) / (2 * std::acos(-1.)),
                                    50000000.,
                                    2122.,
                                    1203.,
                                    6093.};
        settings.safetyContour = 10;
        std::array<double, 9> prepareMs;
        std::size_t vertexCount = 0;
        for (auto& duration : prepareMs) {
            full.centerX += 24 / full.worldPixels;
            QElapsedTimer timer;
            timer.start();
            const auto vertices = base.vertices(full, settings, palette);
            duration = timer.nsecsElapsed() / 1000000.;
            QVERIFY(!vertices.empty());
            vertexCount += vertices.size();
        }
        std::sort(prepareMs.begin(), prepareMs.end());
        qInfo() << "US5BALBA_base_2122x1203_pan_median_ms" << prepareMs[4] << "max_ms" << prepareMs.back()
                << "mean_vertices" << vertexCount / prepareMs.size();
        renderer.release();
    }

    // 凹水域中的孔、单元排除区与覆盖外均不得被三角形盖住。
    void holesAndCoverage()
    {
        enc::Cell cell;
        cell.coverage = {{{{0,0},{.08,0},{.08,.1},{0,.1}}, {}}};
        cell.exclusions = {{{{.05,.01},{.065,.01},{.065,.03},{.05,.03}}, {}}};
        enc::DayChart chart;
        chart.objects = {{"DEPARE","",373,{}},{"WRECKS","",352,{}}};
        enc::DayFeature waterArea;
        waterArea.objectIndex = 0;
        waterArea.depthMin = 1.8;
        waterArea.depthMax = 3.6;
        waterArea.areas = {{{{0,0},{.1,0},{.1,.05},{.04,.05},{.04,.1},{0,.1}},
                             {{{.01,.01},{.03,.01},{.03,.03},{.01,.03}}}}};
        chart.features.push_back(waterArea);
        enc::Wreck wreck;
        wreck.objectIndex = 1;
        wreck.depth = 3.1;
        wreck.position = {.01,.06};
        chart.wrecks.push_back(wreck);
        const auto mesh = enc::qt::buildNativeObjects(cell,chart,373,352);
        QVERIFY(mesh.areaVertexCount > 0 && mesh.vertices.size() > mesh.areaVertexCount);
        QVERIFY(insideWater(mesh,{.01,.06}));
        QVERIFY(insideWater(mesh,{.07,.04}));
        QVERIFY(!insideWater(mesh,{.02,.02})); // 海图面的内环。
        QVERIFY(!insideWater(mesh,{.06,.02})); // 单元排除区。
        QVERIFY(!insideWater(mesh,{.09,.04})); // 海图面仍延伸到单元覆盖外。
        QVERIFY(!insideWater(mesh,{.07,.07})); // 凹面的缺口。
        // WRECKS02 的 TX('Wk',...) 位于危险物右方且仅属于文字组 21。
        enc::DepthDisplaySettings groups;
        groups.textGroups = {21};
        const auto withLabel = enc::qt::buildNativeObjects(cell,chart,373,352,groups);
        groups.textGroups = {23};
        const auto withoutLabel = enc::qt::buildNativeObjects(cell,chart,373,352,groups);
        const auto rightEdge = [](const enc::qt::NativeObjects& objects) {
            float right = 0;
            for (const auto& vertex : objects.vertices)
                right = std::max(right, vertex.dx);
            return right;
        };
        QCOMPARE(withLabel.areaVertexCount, withoutLabel.areaVertexCount);
        QCOMPARE(rightEdge(mesh), rightEdge(withLabel));
        QVERIFY(rightEdge(withLabel) > rightEdge(withoutLabel) + 4);
    }

    // 从正常菜单打开整单元基础图层，核对原生图面和点选来源。
    void harborWindowAndBackends()
    {
        MainWindow window;
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR), "native-gl-harbor");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QOpenGLWidget*>("nativeGlCanvas"), 10000);
        auto* gl = window.findChild<QOpenGLWidget*>("nativeGlCanvas");
        auto* canvas = window.findChild<QWidget*>("overlayCanvas");
        QVERIFY(!window.findChild<QComboBox*>("nativeBackend"));
        auto* status = window.findChild<QLabel*>("nativeFrameStatus");
        auto* hit = window.findChild<QLabel*>("overlayHit");
        QVERIFY(gl && canvas && status && hit);
        QTRY_VERIFY_WITH_TIMEOUT(status->property("ready").toBool() || !status->property("error").toString().isEmpty(),
                                 10000);
        if (!gl->isValid() && QGuiApplication::platformName() == "offscreen" &&
            !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The Qt platform cannot create a GL widget.");
        QVERIFY2(status->property("ready").toBool(), qPrintable(status->text()));
        const QPoint center(canvas->width() / 2, canvas->height() / 2);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, center);
        QVERIFY2(hit->text().contains("DEPARE #373"), qPrintable(hit->text()));
        // 以沉船保持中心缩小三档，使实际窗口包含港区两岸和水域内部。
        wheel(canvas, center, -3);
        const auto hasSeaAndLand = [](const QImage& image) {
            if (image.isNull())
                return false;
            int waterCount = 0, landCount = 0;
            for (int y = 3; y < image.height(); y += 5)
                for (int x = 3; x < image.width(); x += 5) {
                    const auto rgb = image.pixel(x, y);
                    const auto matches = [&](int r, int g, int b) {
                        return std::abs(qRed(rgb) - r) <= 1 && std::abs(qGreen(rgb) - g) <= 1 &&
                               std::abs(qBlue(rgb) - b) <= 1;
                    };
                    if (matches(200, 184, 122))
                        ++landCount;
                    if (matches(115, 181, 238) || matches(151, 196, 241))
                        ++waterCount;
                }
            return waterCount > 20 && landCount > 20;
        };
        QTRY_VERIFY_WITH_TIMEOUT(hasSeaAndLand(gl->grabFramebuffer()), 5000);
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, center);
        QVERIFY2(hit->text().contains("DEPARE #373"), qPrintable(hit->text()));
    }

    // 实图独立改变两项航海员设置，核对危险物符号、10 米标深及点选。
    void s64SafetyWindow()
    {
        const auto root=qEnvironmentVariable("ENC_S64_DISPLAY_DIR");
        if (root.isEmpty()) QSKIP("Set ENC_S64_DISPLAY_DIR to the S-64 display dataset.");
        const auto charts=QDir(root).filePath("Base/ENC_ROOT");
        QVERIFY(QFileInfo::exists(charts+"/AA5DBASE.000"));
        MainWindow window;
        window.show();
        window.openDirectory(charts,"native-gl-s64-hazards");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QOpenGLWidget*>("nativeGlCanvas"),20000);
        auto* gl=window.findChild<QOpenGLWidget*>("nativeGlCanvas");
        auto* canvas=window.findChild<QWidget*>("overlayCanvas");
        auto* contour=window.findChild<QDoubleSpinBox*>("hazardContour");
        auto* depth=window.findChild<QDoubleSpinBox*>("hazardDepth");
        auto* status=window.findChild<QLabel*>("nativeFrameStatus");
        auto* hit=window.findChild<QLabel*>("overlayHit");
        QVERIFY(canvas && contour && depth && status && hit);
        QTRY_VERIFY_WITH_TIMEOUT(status->property("ready").toBool() || !status->property("error").toString().isEmpty(),15000);
        if (!gl->isValid() && QGuiApplication::platformName()=="offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The Qt platform cannot create a GL widget.");
        QVERIFY2(status->property("ready").toBool(),qPrintable(status->text()));
        const auto original=gl->grabFramebuffer();
        QVERIFY(!original.isNull());
        contour->setValue(5);
        QTRY_VERIFY_WITH_TIMEOUT(gl->grabFramebuffer()!=original,5000);
        const auto fiveTen=gl->grabFramebuffer();
        depth->setValue(11);
        QTRY_VERIFY_WITH_TIMEOUT(gl->grabFramebuffer()!=fiveTen,5000);
        depth->setValue(10); contour->setValue(10);
        QTRY_VERIFY_WITH_TIMEOUT(gl->grabFramebuffer()==original,5000);
        // 用独立的地面米距估算源点在 1:12000 视口的位置，核对东西两处实际记录。
        const double meterPixels=canvas->logicalDpiX()/(.0254*12000.);
        const auto checkHit=[&](double lon,double lat,const QString& key) {
            const double dx=(lon-9.84318)*111319.49*std::cos(qDegreesToRadians(10.00525));
            const double dy=(10.00525-lat)*111319.49;
            const auto pos=QPoint(canvas->width()/2+qRound(dx*meterPixels),canvas->height()/2+qRound(dy*meterPixels));
            // ISODGR51 中心透明。单击源地理位置周围原版紫色圆环的实心笔迹。
            const double ratio=gl->devicePixelRatioF();
            const QPoint center=(QPointF(pos)*ratio).toPoint();
            const int reach=qCeil(12.*canvas->logicalDpiX()/96.*ratio);
            const auto bounds=QRect(center-QPoint(reach,reach),QSize(2*reach+1,2*reach+1)).intersected(original.rect());
            QPoint mark; int strongest=0;
            for (int y=bounds.top();y<=bounds.bottom();++y) for (int x=bounds.left();x<=bounds.right();++x) {
                const auto rgb=original.pixel(x,y);
                const int ink=std::min(qRed(rgb),qBlue(rgb))-qGreen(rgb);
                if (ink>strongest) {strongest=ink;mark={x,y};}
            }
            QVERIFY(strongest>50);
            QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,(QPointF(mark)/ratio).toPoint());
            QVERIFY2(hit->text().contains(key),qPrintable(hit->text()));
        };
        checkHit(9.8469977,10.0054839,"WRECKS #113");
        checkHit(9.8393611,10.0050249,"UWTROC #114");
    }

    // 完整港图可独立切换密集测深并从同一图层取回源要素。
    void fullChartWindow()
    {
        MainWindow window;
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR),"native-gl-chart");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QOpenGLWidget*>("nativeGlCanvas"),20000);
        auto* gl=window.findChild<QOpenGLWidget*>("nativeGlCanvas");
        auto* canvas=window.findChild<QWidget*>("overlayCanvas");
        auto* soundings=window.findChild<QCheckBox*>("nativeSoundings");
        auto* hit=window.findChild<QLabel*>("overlayHit");
        auto* status=window.findChild<QLabel*>("nativeFrameStatus");
        QVERIFY(canvas && hit && status && soundings);
        QTRY_VERIFY_WITH_TIMEOUT(status->property("ready").toBool() || !status->property("error").toString().isEmpty(),15000);
        if (!gl->isValid() && QGuiApplication::platformName()=="offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The Qt platform cannot create a GL widget.");
        QVERIFY2(status->property("ready").toBool(),qPrintable(status->text()));
        const auto initial=gl->grabFramebuffer();
        QVERIFY(!initial.isNull());
        QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,canvas->rect().center());
        QVERIFY2(hit->text().contains("DEPARE #373"),qPrintable(hit->text()));
        soundings->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(gl->grabFramebuffer()!=initial,5000);
        soundings->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(gl->grabFramebuffer()==initial,5000);
        auto* palette=window.findChild<QComboBox*>("nativePalette");
        QVERIFY(palette && window.findChild<QCheckBox*>("nativeShowMeta"));
        palette->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(palette->isEnabled() && gl->grabFramebuffer()!=initial,5000);
        const auto dusk=gl->grabFramebuffer();
        palette->setCurrentIndex(2);
        QTRY_VERIFY_WITH_TIMEOUT(palette->isEnabled() && gl->grabFramebuffer()!=dusk,5000);
        palette->setCurrentIndex(0);
        QTRY_VERIFY_WITH_TIMEOUT(gl->grabFramebuffer()==initial,5000);
    }

    void realChartAndCamera()
    {
        MainWindow window;
        window.show();
        window.openDirectory(QStringLiteral(ENC_UPDATE_FIXTURE_DIR), "native-gl-wreck352");
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QOpenGLWidget*>("nativeGlCanvas"), 20000);
        auto* gl = window.findChild<QOpenGLWidget*>("nativeGlCanvas");
        auto* canvas = window.findChild<QWidget*>("overlayCanvas");
        QVERIFY(!window.findChild<QComboBox*>("nativeBackend"));
        auto* status = window.findChild<QLabel*>("nativeFrameStatus");
        auto* visible = window.findChild<QCheckBox*>("overlayVisible");
        auto* reset = window.findChild<QPushButton*>("nativeReset");
        auto* hit = window.findChild<QLabel*>("overlayHit");
        QVERIFY(canvas && status && visible && reset && hit);
        QTRY_VERIFY_WITH_TIMEOUT(status->property("ready").toBool() || !status->property("error").toString().isEmpty(), 10000);
        if (!gl->isValid() && QGuiApplication::platformName() == "offscreen" && !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The headless Qt platform cannot create a GL widget; run in a desktop session or Xvfb.");
        QVERIFY2(status->property("ready").toBool(), qPrintable(status->text()));
        const auto requested = qgetenv("ENC_EXPECT_GL_API");
        if (!requested.isEmpty())
            QCOMPARE(gl->context()->isOpenGLES(), requested == "es");
        qInfo() << status->text() << gl->size() << "logicalDpi" << gl->logicalDpiX() << "DPR" << gl->devicePixelRatioF();
        const double dpr = gl->devicePixelRatioF();
        const QPoint center(gl->width()/2,gl->height()/2);
        const QPoint shifted = center + QPoint(96,-36);
        const int neighborhood = std::max(1,qRound(dpr));
        const auto catalog = enc::readCatalog(ENC_UPDATE_FIXTURE_DIR);
        QVERIFY(!catalog.cells.empty());
        const auto& cell=catalog.cells.front();
        const auto source=enc::readDayChart(cell);
        const enc::qt::ChartOverlay reference(cell,enc::qt::selectNativeObjects(source,373,352),enc::qt::OverlayProjection::WebMercator);
        enc::DepthDisplaySettings settings;
        settings.safetyContour=settings.safetyDepth=10;
        settings.showSoundings=false;
        settings.textGroups.clear();
        if (const auto* screen=canvas->screen()) {
            settings.displayWidthMm=screen->physicalSize().width();
            settings.displayPixelsPerMm=screen->geometry().width()*screen->devicePixelRatio()/settings.displayWidthMm;
        }
        const double lat=39.2159234*std::acos(-1.)/180.;
        const QPointF wreckWorld((-76.5779364+180.)/360.,.5-std::asinh(std::tan(lat))/(2*std::acos(-1.)));
        const double initialWidth=360.*111319.49*std::cos(lat)*canvas->logicalDpiX()/(.0254*12000.);
        QImage initialMark;
        const auto check = [&](QPoint anchor, bool initial, double zoom=1.) {
            const auto native = gl->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
            // 软件参照独立存在于测试中，宿主生产入口仅提交原生图面。
            visible->click();
            auto qt=gl->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
            visible->click();
            qt.setDevicePixelRatio(dpr);
            qt.setDotsPerMeterX(qRound(canvas->logicalDpiX()/.0254));
            qt.setDotsPerMeterY(qRound(canvas->logicalDpiY()/.0254));
            const double units=initialWidth*zoom;
            const auto offset=QPointF(anchor)-wreckWorld*units;
            const enc::qt::OverlayFrame camera{QTransform(units,0,0,units,offset.x(),offset.y()),
                QRectF(canvas->rect()).adjusted(24,24,-24,-24),12000./zoom,dpr};
            QPainter painter(&qt);
            reference.paint(painter,camera,settings);
            painter.end();
            gl->grabFramebuffer();
            QVERIFY(!native.isNull());
            QCOMPARE(native.size(), qt.size());
            const int border = qCeil(25*dpr);
            const auto plot = qt.rect().adjusted(border,border,-border,-border);
            const auto a = compareMask(qt,native,plot,neighborhood,water);
            const auto b = compareMask(native,qt,plot,neighborhood,water);
            const auto clear = compareMask(qt,native,plot,neighborhood,base);

            QVERIFY(a.samples > 500 && b.samples > 500 && clear.samples > 500);
            QCOMPARE(a.missing, 0);
            QCOMPARE(b.missing, 0);
            QCOMPARE(clear.missing, 0);
            const auto px = QPointF(anchor)*dpr;
            const int margin = qCeil(8 * gl->logicalDpiX()/25.4 * dpr);
            const auto mark = QRect(px.toPoint()-QPoint(margin,margin),QSize(2*margin+1,2*margin+1)).intersected(plot);
            const auto forward = compareMask(qt,native,mark,neighborhood,dark,2);
            const auto reverse = compareMask(native,qt,mark,neighborhood,dark,2);
            qInfo() << "water_px" << a.samples << "clear_px" << clear.samples
                    << "wreck_qt_gl_px" << forward.samples << reverse.samples
                    << "missing_qt_gl" << forward.missing << reverse.missing << "bounds" << forward.bounds << reverse.bounds;
            QVERIFY(forward.samples > 20 && reverse.samples > 20);
            QCOMPARE(reverse.missing, 0);
            // 源图的 pivot 为 (16,10)，左侧 (4..8,6..14) 平坦区应在锚点左方。
            const double step = gl->logicalDpiX() / 96. * dpr;
            const auto interior = QRectF(px + QPointF(-12,-4) * step,
                                         QSizeF(5*step,9*step)).toAlignedRect().intersected(mark);
            const auto qtFill = compareMask(qt,native,interior,neighborhood,wreckFill);
            const auto glFill = compareMask(native,qt,interior,neighborhood,wreckFill);
            QVERIFY(qtFill.samples > 8 && glFill.samples > 8);
            QCOMPARE(qtFill.missing,0);
            QCOMPARE(glFill.missing,0);
            // 原生符号在平移与围绕锚点缩放后，连同细线笔迹都须保留初始设备像素轮廓。
            const auto sample=native.copy(mark);
            if (initial) initialMark=sample;
            else {
                QCOMPARE(initialMark.size(),sample.size());
                QCOMPARE(compareMask(initialMark,sample,sample.rect(),neighborhood,dark).missing,0);
                QCOMPARE(compareMask(sample,initialMark,sample.rect(),neighborhood,dark).missing,0);
            }
            QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, anchor);
            QVERIFY2(hit->text().contains("WRECKS #352") && hit->text().contains("DEPARE #373"), qPrintable(hit->text()));
        };
        check(center,true);
        drag(canvas,center,shifted);
        check(shifted,false);
        wheel(canvas,shifted,1);
        check(shifted,false,1.35);
        visible->click();
        const auto empty = gl->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(compareMask(empty,empty,empty.rect(),0,water).samples, 0);
        QCOMPARE(compareMask(empty,empty,empty.rect(),0,dark).samples, 0);
        visible->click();
        reset->click();
        wheel(canvas,center,-4);
        const auto overview = gl->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
        QCOMPARE(compareMask(overview,overview,overview.rect(),0,dark).samples, 0);
        QVERIFY(compareMask(overview,overview,overview.rect(),0,water).samples > 500);
    }
};

QTEST_MAIN(NativeSceneTest)
#include "native_scene_test.moc"
