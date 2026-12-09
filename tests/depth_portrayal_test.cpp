// 可重复验证逐单元安全等深线、测深码位、三种配色、比例尺及覆盖裁剪。
#include "../sdk/qt/day_portrayal.h"
#include "../sdk/qt/lookup_engine.h"
#include "../sdk/src/s52_source.h"
#include <enc/day_chart.h>
#include <enc/gl/color.h>
#include <enc/gl/line_style.h>
#include <enc/qt/native_sounding_font.h>

#include <QImage>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLPaintDevice>
#include <QPainter>
#include <QtTest>
#include <algorithm>
#include <cmath>

namespace {

const QColor noData(163, 180, 183);
const QRectF extent(-10, -8, 20, 16);

// 将固定的验收像素转回测试海图坐标，使线条中心能够精确落在像素中心。
enc::GeoPoint location(double x, double y) { return {(x - 80) / 8, (64 - y) / 8}; }

// 在指定像素行创建独立等深线，比例尺和质量可参与测试。
enc::DayFeature contour(double depth, double row, int quality = 0)
{
    enc::DayFeature feature;
    feature.object = enc::DayObject::DepthContour;
    feature.contourDepth = depth;
    feature.positionQuality = quality;
    feature.scaleMinimum = 10000;
    feature.lines.push_back({location(8, row), location(152, row)});
    return feature;
}

// 各场景共用固定地理范围与像素密度，可以独立传入覆盖孔洞。
QImage render(const enc::qt::DayPortrayal& portrayal, const enc::DepthDisplaySettings& settings,
              double scale = 0, std::size_t* submitted = nullptr, const QPainterPath& coverage = {},
              enc::ColorScheme scheme = enc::ColorScheme::Day)
{
    QImage image(160, 128, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    image.setDotsPerMeterX(3780);
    image.setDotsPerMeterY(3780);
    QPainter painter(&image);
    painter.translate(80, 64);
    painter.scale(8, 8);
    auto mask = coverage;
    if (mask.isEmpty())
        mask.addRect(extent);
    const auto count = portrayal.paint(painter, mask, extent, settings, scale, scheme);
    if (submitted)
        *submitted = count;
    painter.end();
    return image;
}

// 在无面底色的场景中统计指定区域的笔迹。
int inkPixels(const QImage& image, const QRect& box)
{
    int count = 0;
    for (int y = box.top(); y <= box.bottom(); ++y)
        for (int x = box.left(); x <= box.right(); ++x)
            count += image.pixelColor(x, y) != noData;
    return count;
}

// 构造锚定在中央像素的测深点及其共享质量属性。
enc::DayChart pointChart(double depth, enc::SoundingGroup group = {})
{
    group.points.push_back({location(80, 64), depth});
    enc::DayChart chart;
    chart.soundings.push_back(std::move(group));
    return chart;
}

// 单独输出一个测深符号，便于核对相对码位和修饰记号。
QImage pointImage(double depth, enc::SoundingGroup group = {})
{
    return render(enc::qt::DayPortrayal(pointChart(depth, std::move(group)), 0), {});
}

// 创建可定位到固定像素的矩形海图面。
enc::DayFeature areaBox(int left, int top, int right, int bottom)
{
    enc::DayFeature area;
    area.areas.push_back({{location(left, top), location(right, top),
                           location(right, bottom), location(left, bottom)}, {}});
    return area;
}

// 一张图同时显示五种水域底色、陆地、两类等深线、雷达岸线、测深数字和缺测图案。
enc::DayChart paletteChart()
{
    enc::DayChart chart;
    const int lower[] = {-2, 0, 5, 15, 35};
    for (int i = 0; i < 5; ++i) {
        auto area = areaBox(25 * i, 0, 25 * (i + 1), 128);
        area.depthMin = lower[i];
        area.depthMax = lower[i] + 1;
        chart.features.push_back(std::move(area));
    }
    auto land = areaBox(125, 0, 145, 128);
    land.object = enc::DayObject::LandArea;
    chart.features.push_back(std::move(land));
    chart.features.push_back(areaBox(70, 58, 150, 124));
    chart.features.push_back(contour(5, 35.5));
    chart.features.push_back(contour(20, 42.5));
    enc::DayFeature radar;
    radar.object = enc::DayObject::Coastline;
    radar.radarConspicuous = 1;
    radar.lines.push_back({location(8, 50.5), location(152, 50.5)});
    chart.features.push_back(std::move(radar));
    enc::SoundingGroup soundings;
    soundings.points = {{location(24.1, 70), 1}, {location(48.1, 70), 11}};
    chart.soundings.push_back(std::move(soundings));
    return chart;
}

} // namespace

// 从 SDK 实际提交的几何与图像检查绘制规则。
class DepthPortrayalTest : public QObject {
    Q_OBJECT
private slots:
    // 固定版 GLSL 面、线片元在 RGB8 缓冲的输出与高密度屏的名义制图线宽。
    void glCartographicPass()
    {
        using enc::gl::shaderColorByte;
        for (int channel = 0; channel < 256; ++channel)
            QCOMPARE(int(shaderColorByte(channel)), int(std::lround(255.0 * (channel / 256.0))));
        QCOMPARE(int(shaderColorByte(152)), 151);
        QCOMPARE(int(shaderColorByte(125)), 125);
        using enc::gl::cartographicLineWidth;
        QCOMPARE(cartographicLineWidth(0, 7), 1.0);
        QCOMPARE(cartographicLineWidth(2, 0), 2.0);
        QCOMPARE(cartographicLineWidth(2, 7), 2.0);
        QCOMPARE(cartographicLineWidth(2, 12), 4.0);
        const double calibrated = 3072.0 / 312.0;
        QCOMPARE(std::lround(cartographicLineWidth(1, calibrated)), 2L);
        QCOMPARE(std::lround(cartographicLineWidth(2, calibrated)), 3L);
        QCOMPARE(std::lround(cartographicLineWidth(3, calibrated)), 5L);
    }

    // 在真实 RGB8 附件中读取深度面、等深线颜色及两种物理屏密度下的像素宽度。
    void glDepthFrame()
    {
        QOpenGLContext context;
        if (!context.create() && QGuiApplication::platformName() == "offscreen" &&
            !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The headless Qt platform cannot create a GL context.");
        QVERIFY(context.isValid());
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        QVERIFY(context.makeCurrent(&surface));
        QOpenGLFramebufferObject target(160, 128, QOpenGLFramebufferObject::CombinedDepthStencil);
        QVERIFY(target.isValid());
        auto chart = paletteChart();
        auto diagonal = contour(5, 0);
        diagonal.lines = {{location(30, 4), location(55, 29)}};
        chart.features.push_back(std::move(diagonal));
        enc::qt::DayPortrayal portrayal(chart, 0);
        QPainterPath mask;
        mask.addRect(extent);
        for (double density : {6., 3072. / 312.}) {
            QVERIFY(target.bind());
            QOpenGLPaintDevice device(target.size());
            QPainter painter(&device);
            painter.translate(80, 64);
            painter.scale(8, 8);
            enc::DepthDisplaySettings settings{10, 10, false};
            settings.displayPixelsPerMm = density;
            portrayal.paint(painter, mask, extent, settings, 5000);
            painter.end();
            const auto image = target.toImage();
            QCOMPARE(image.pixelColor(60, 12), QColor(151, 196, 241));
            QCOMPARE(image.pixelColor(135, 12), QColor(200, 184, 122));
            int ordinary = 0, safety = 0;
            for (int row = 27; row < 47; ++row) {
                const auto pixel = image.pixelColor(35, row);
                ordinary += pixel == QColor(125, 136, 139);
                safety += pixel == QColor(82, 90, 92);
            }
            QCOMPARE(ordinary, density == 6. ? 1 : 2);
            QCOMPARE(safety, density == 6. ? 2 : 3);
            for (int x = 37; x <= 48; ++x) {
                int columnInk = 0;
                for (int y = 6; y <= 26; ++y)
                    columnInk += image.pixelColor(x, y) == QColor(125, 136, 139);
                QCOMPARE(columnInk, density == 6. ? 1 : 2);
            }
        }
    }

    // 从真实 GL 颜色附件核对 CROSSX01 原图透明像素、DRGARE01 的 POT 留白及隔行相位。
    void glAreaPatternTextures()
    {
        QOpenGLContext context;
        if (!context.create() && QGuiApplication::platformName() == "offscreen" &&
            !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The headless Qt platform cannot create a GL context.");
        QVERIFY(context.isValid());
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        QVERIFY(context.makeCurrent(&surface));
        QOpenGLFramebufferObject target(64, 128, QOpenGLFramebufferObject::CombinedDepthStencil);
        QVERIFY(target.isValid());
        const auto& engine = enc::qt::lookupEngine();
        QVERIFY(engine.ready());
        const QColor base(29, 60, 83);
        QPainterPath path;
        path.addRect(0, 0, 64, 128);
        path.addRect(5, 40, 10, 12);
        const auto frame = [&](const char* command, enc::ColorScheme scheme, QPointF origin) {
            target.bind();
            QOpenGLPaintDevice device(target.size());
            QPainter painter(&device);
            painter.fillRect(0, 0, 64, 128, base);
            engine.draw(painter, command, {}, path, {}, {0, 0, 64, 128}, 192, scheme, {},
                        nullptr, 3072./312., origin);
            painter.end();
            return target.toImage();
        };
        for (const auto scheme : {enc::ColorScheme::Day, enc::ColorScheme::Dusk, enc::ColorScheme::Night}) {
            const auto image = frame("AP(CROSSX01)", scheme, {3, 2});
            for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x) {
                const bool transparent = ((x - 3) % 2 == 0 && y % 2 == 1) || QRect(5,40,10,12).contains(x,y);
                const auto expected = scheme == enc::ColorScheme::Day && !transparent ? QColor(177,145,57) : base;
                QCOMPARE(image.pixelColor(x,y), expected);
            }
        }
        const auto dredge = frame("AP(DRGARE01)", enc::ColorScheme::Day, {});
        const QVector<QPoint> marks{{1,0},{20,20},{33,64},{52,84}};
        for (int y = 0; y < dredge.height(); ++y) for (int x = 0; x < dredge.width(); ++x)
            QCOMPARE(dredge.pixelColor(x,y), marks.contains({x,y}) ? QColor(125,137,140) : base);

        // OBSTRN 条件渲染应复用同一张 FOULAR01 原图，并保留透明像素。
        enc::DayChart chart;
        chart.objects.push_back({"OBSTRN", {}, 42, {}});
        auto& foul = chart.obstructions.emplace_back();
        foul.objectIndex = 0;
        foul.geometry = enc::HazardGeometry::Area;
        foul.category = 6;
        foul.waterLevel = 3; // 固定版在常浸水的普通碍航区使用 FOULAR01。
        foul.areas = {{{{0,0},{64,0},{64,-80},{0,-80},{0,0}}, {}}};
        foul.position = {32,-55};
        const enc::qt::DayPortrayal portrayal(chart, 0);
        QVERIFY(target.bind());
        QOpenGLPaintDevice device(target.size());
        QPainter painter(&device);
        painter.fillRect(0,0,64,128,base);
        QPainterPath mask;
        mask.addRect(0,0,64,128);
        enc::DepthDisplaySettings settings;
        settings.displayPixelsPerMm = 3072./312.;
        portrayal.paint(painter, mask, {0,0,64,128}, settings, 5000, enc::ColorScheme::Day, {}, true);
        painter.end();
        const auto hazard = target.toImage();
        QCOMPARE(hazard.pixelColor(4,4), QColor(102,102,102));
        // 透明纹理像素露出条件指令 AC(DEPVS) 的面色，实墨像素保持 FOULAR01 原色。
        const QColor shallowWater(115,181,238);
        QCOMPARE(hazard.pixelColor(5,0), shallowWater);
        QCOMPARE(hazard.pixelColor(20,36), QColor(102,102,102));
        const auto sourceInstructions = frame("AC(DEPVS);AP(FOULAR01)", enc::ColorScheme::Day, {});
        QCOMPARE(hazard.pixelColor(1,1), sourceInstructions.pixelColor(1,1));
    }

    // ORNT=2 的疏浚边首末连接段顺读，内部段逆读。裁剪、孔洞与高 DPI 均不重置虚线相位。
    void glDredgedEdgeDirection()
    {
        QOpenGLContext context;
        if (!context.create() && QGuiApplication::platformName() == "offscreen" &&
            !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The headless Qt platform cannot create a GL context.");
        QVERIFY(context.isValid());
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        QVERIFY(context.makeCurrent(&surface));
        enc::DayChart chart;
        enc::FeatureInfo object;
        object.objectClass = "DRGARE";
        object.attributes.emplace_back("DRVAL1","6");
        chart.objects.push_back(object);
        enc::ChartGeometry item;
        item.primitive = 3;
        item.objectIndex = 0;
        item.anchor = location(80,64);
        item.areas = areaBox(0,0,160,64).areas;
        item.visibleEdges = {{location(10,64),location(41,64),location(113,64),location(155,64)}};
        item.visibleEdgeReversed = {true};
        chart.lookupFeatures.push_back(item);
        const enc::qt::DayPortrayal single(chart,0);
        // 两个相邻区共同覆盖共边的下半宽，方向相反的 CC 连接段各有独立相位。
        for (int side : {0,1}) {
            auto neighbor = item;
            neighbor.objectIndex = int(chart.objects.size());
            chart.objects.push_back(object);
            neighbor.areas = areaBox(80*side,64,80*side+80,128).areas;
            neighbor.visibleEdges = {{location(side ? 155 : 80,64), location(side ? 80 : 10,64)}};
            neighbor.visibleEdgeReversed = {false};
            chart.lookupFeatures.push_back(neighbor);
        }
        const enc::qt::DayPortrayal adjacent(chart,0);
        QPainterPath mask;
        mask.addRect(QRectF(-8,-7,16,14));
        mask.addRect(QRectF(-1,-1,.5,2));
        for (bool neighbors : {false,true}) for (int ratio : {1,2}) {
            QOpenGLFramebufferObject target(160*ratio,128*ratio,QOpenGLFramebufferObject::CombinedDepthStencil);
            QVERIFY(target.bind());
            QOpenGLPaintDevice device(target.size());
            device.setDevicePixelRatio(ratio);
            QPainter painter(&device);
            painter.fillRect(QRect(0,0,160,128),Qt::white);
            painter.translate(80,64);
            painter.scale(8,8);
            enc::DepthDisplaySettings settings;
            settings.displayPixelsPerMm = 12;
            const auto count = (neighbors ? adjacent : single).paint(painter,mask,extent,settings,5000);
            QCOMPARE(count,neighbors ? size_t(3) : size_t(1));
            painter.end();
            const auto image = target.toImage();
            for (int x = 9*ratio; x < 151*ratio; ++x) {
                const QColor sample = image.pixelColor(x,64*ratio);
                const double logical = (x+.5)/ratio;
                if (logical < 16 || logical >= 144 || (logical >= 72 && logical < 76)) {
                    QCOMPARE(sample,QColor(Qt::white));
                    continue;
                }
                const double start = (logical < 41 ? 10. : 113.) * ratio;
                const double phase = std::fmod(std::hypot(x+.5-start,.5),36.);
                const double neighborStart = (logical < 80 ? 80. : 155.) * ratio;
                const double neighborPhase = std::fmod(std::hypot(x+.5-neighborStart,.5),36.);
                QCOMPARE(sample == QColor(162,179,182), phase < .66*36. || (neighbors && neighborPhase < .66*36.));
            }
        }
    }

    // 低优先级运河线覆盖高优先级建筑面积；有 3 级宿主层时仍按约定在两者之间插入一次。
    void glPrimitiveOrderAndPicking()
    {
        QOpenGLContext context;
        if (!context.create() && QGuiApplication::platformName() == "offscreen" &&
            !qEnvironmentVariableIsSet("ENC_EXPECT_GL_API"))
            QSKIP("The headless Qt platform cannot create a GL context.");
        QVERIFY(context.isValid());
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        QVERIFY(context.makeCurrent(&surface));
        enc::DayChart chart;
        chart.objects = {{"CANALS","",101,{}},{"BUISGL","",202,{}}};
        const auto& engine = enc::qt::lookupEngine();
        QVERIFY(engine.find(chart.objects[0],enc::qt::LookupTable::Lines)->priority <= 3);
        QVERIFY(engine.find(chart.objects[1],enc::qt::LookupTable::Plain)->priority > 3);
        enc::ChartGeometry line;
        line.primitive = 2;
        line.objectIndex = 0;
        line.anchor = location(80,64);
        line.lines = {{location(10,64),location(150,64)}};
        enc::ChartGeometry area;
        area.primitive = 3;
        area.objectIndex = 1;
        area.anchor = line.anchor;
        area.areas = areaBox(40,30,120,100).areas;
        chart.lookupFeatures = {line,area};
        const enc::qt::DayPortrayal portrayal(chart,0);
        const QTransform camera(8,0,0,8,80,64);
        QPainterPath mask;
        mask.addRect(extent);
        enc::DepthDisplaySettings settings;
        settings.displayPixelsPerMm = 12;
        for (bool host : {false,true}) {
            QOpenGLFramebufferObject target(160,128,QOpenGLFramebufferObject::CombinedDepthStencil);
            QVERIFY(target.bind());
            QOpenGLPaintDevice device(target.size());
            QPainter painter(&device);
            painter.setWorldTransform(camera);
            int calls = 0;
            const auto callback = [&](QPainter& p) {
                ++calls;
                p.fillRect(0,62,160,5,Qt::cyan);
            };
            QCOMPARE(portrayal.paint(painter,mask,extent,settings,5000,enc::ColorScheme::Day,
                     host ? std::function<void(QPainter&)>(callback) : std::function<void(QPainter&)>{}),size_t(2));
            painter.end();
            QCOMPARE(calls,host ? 1 : 0);
            const auto image = target.toImage();
            QCOMPARE(image.pixelColor(80,64), host ? image.pixelColor(80,80) : image.pixelColor(15,64));
            QVERIFY(image.pixelColor(80,80) != image.pixelColor(15,64));
            if (host) QCOMPARE(image.pixelColor(15,64),QColor(Qt::cyan));
            const auto hits = portrayal.hitTest({80,64},camera,mask,extent,settings,5000,96,1,true,host);
            QCOMPARE(hits.size(),size_t(2));
            QCOMPARE(hits.front().feature.recordId,host ? 202 : 101);
        }
        // 低优先级点标与高优先级安全线重叠；以两种背景上均不变的实心符号像素检查前后关系。
        enc::DayChart marks, contours;
        // SYMINS01 直接执行源属性，显式给出实心浮标用作叠放控制。
        marks.objects = {{"NEWOBJ","",301,{{"SYMINS","SY(BOYCON79)"}}}};
        enc::ChartGeometry point;
        point.primitive = 1;
        point.objectIndex = 0;
        point.anchor = location(80,64);
        marks.lookupFeatures = {point};
        QVERIFY(engine.find(marks.objects[0],enc::qt::LookupTable::Simplified)->priority < 8);
        contours.objects = {{"DEPCNT","",402,{}}};
        for (int row=43; row<=85; row+=4) {
            auto feature = contour(10,row+.5);
            feature.objectIndex = 0;
            contours.features.push_back(std::move(feature));
        }
        auto combined = marks;
        combined.objects.push_back(contours.objects.front());
        combined.features = contours.features;
        for (auto& feature : combined.features) feature.objectIndex = 1;
        const enc::qt::DayPortrayal marksOnly(marks,0), linesOnly(contours,0), both(combined,0);
        const auto frame = [&](const enc::qt::DayPortrayal& source,QColor background) {
            QOpenGLFramebufferObject target(160,128,QOpenGLFramebufferObject::CombinedDepthStencil);
            target.bind();
            QOpenGLPaintDevice device(target.size());
            QPainter painter(&device);
            painter.fillRect(0,0,160,128,background);
            painter.setWorldTransform(camera);
            source.paint(painter,mask,extent,settings,5000,enc::ColorScheme::Day,{},true);
            painter.end();
            return target.toImage();
        };
        const auto marksOnWhite = frame(marksOnly,Qt::white), marksOnGreen = frame(marksOnly,Qt::green);
        const auto linesOnWhite = frame(linesOnly,Qt::white), together = frame(both,Qt::white);
        int overlaps = 0;
        for (int y=32; y<96; ++y) for (int x=48; x<112; ++x) {
            const auto ink = marksOnWhite.pixelColor(x,y), lineColor = linesOnWhite.pixelColor(x,y);
            if (ink != marksOnGreen.pixelColor(x,y) || lineColor == Qt::white || lineColor == ink) continue;
            QCOMPARE(together.pixelColor(x,y),ink);
            if (!overlaps++) {
                const auto hits = both.hitTest({x+.5,y+.5},camera,mask,extent,settings,5000,96,1,true);
                QVERIFY(!hits.empty());
                QCOMPARE(hits.front().feature.recordId,301);
            }
        }
        QVERIFY(overlaps > 5);
    }

    // 未测水域与实际零米分开，缺少一端和无效上下界保持原来的水域分带。
    void portableDepthAreaBounds()
    {
        enc::DayFeature feature;
        QVERIFY(enc::prepareDepthArea(feature).unsurveyed);
        feature.depthMax = 0;
        auto range = enc::prepareDepthArea(feature);
        QVERIFY(!range.unsurveyed);
        QCOMPARE(range.lower, -1.0);
        QCOMPARE(range.upper, 0.0);

        feature.depthMin = 5;
        for (const std::optional<double> upper : {std::optional<double>{}, std::optional<double>{4},
                                                  std::optional<double>{5}, std::optional<double>{10}}) {
            feature.depthMax = upper;
            range = enc::prepareDepthArea(feature);
            QVERIFY(!range.unsurveyed);
            QCOMPARE(range.lower, 5.0);
            QCOMPARE(range.upper, upper == 10 ? 10.0 : 5.01);
        }
    }

    // 相同的地理对象在任何后端都应选中同一填色、线宽与优先级。
    void portableDepthRules()
    {
        const std::vector<double> contours{5, 20};
        const auto selected = enc::selectSafetyContour(contours, 10);
        QVERIFY(selected && *selected == 20);
        const auto line = enc::depthContourStyle(enc::prepareDepthContour(contour(20, 32, 4)), 10, selected);
        QVERIFY(line.safety && line.lowAccuracy);
        QCOMPARE(line.color(), enc::ChartColor::DEPSC);
        QCOMPARE(line.width(), 2);
        QCOMPARE(line.priority(), 5);
        QVERIFY(!line.aboveScaleMinimum(100000001,10000));
        QVERIFY(line.aboveScaleMinimum(100000002,10000));
        const auto ordinary=enc::depthContourStyle({5.,5.,false,false},10.,selected);
        QCOMPARE(ordinary.priority(),5);
        QVERIFY(!ordinary.aboveScaleMinimum(10000,10000) && ordinary.aboveScaleMinimum(10001,10000));
        const auto lineArea=enc::depthContourStyle({8.,12.,true,false},10.,selected);
        QVERIFY(lineArea.safety);
        QCOMPARE(lineArea.priority(),3);
        const auto water = enc::depthAreaStyle(10, 20, 10);
        QCOMPARE(water.color, enc::ChartColor::DEPMD);
        QVERIFY(water.priority < line.priority());
        QVERIFY(enc::showSeabedSafetyEdge(5, 20, 5, 10, selected));
        QVERIFY(!enc::showSeabedSafetyEdge(5, 20, 20, 10, selected));
    }

    // 固定版条件源码的边界值：候选容差、显式零米、QUAPOS 空指令及独立深水阈值。
    void originalDepthBranches()
    {
        using namespace enc;
        QVERIFY(!selectSafetyContour({5,40},10));
        QVERIFY(!selectSafetyContour({5,40},40));
        QCOMPARE(selectSafetyContour({5,40},40,40).value(),40.);
        QVERIFY(depthContourStyle({40,40,false,false},40,{}).safety);
        DayChart chart;
        chart.features = {contour(0,20),contour(0,25),contour(5,30)};
        QCOMPARE(selectSafetyContour(chartContourLevels(chart),0).value(),5.);
        chart.features.push_back(contour(0,35));
        QCOMPARE(selectSafetyContour(chartContourLevels(chart),0).value(),0.);
        QVERIFY(depthContourStyle({20.00005,20.00005,false,false},12,20).safety);
        QVERIFY(!depthContourStyle({20.0002,20.0002,false,false},12,20).safety);
        const auto hidden=depthContourStyle({10,10,false,false,1},10,{});
        QVERIFY(hidden.safety && !hidden.visible);
        QCOMPARE(depthAreaStyle(50,51,60).color,ChartColor::DEPDW);
        FeatureInfo dredged;
        dredged.objectClass="DRGARE";
        QCOMPARE(QString::fromStdString(depthAreaCommands(dredged,10)),
                 QStringLiteral("AC(DEPMD);AP(DRGARE01);LS(DASH,1,CHGRF)"));
    }

    // 从独立的 x86 wx 原函数采集完整指令及类别，同时检查 SDK 可见性和线型。
    void marinerSettingsFromSource()
    {
        using namespace enc;
        QFile file(QFINDTESTDATA("data/portrayal-reference/depth-mariner-settings.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        file.readLine();
        int rows = 0;
        while (!file.atEnd()) {
            const auto row = file.readLine().trimmed().split('\t');
            QCOMPARE(row.size(),11);
            DepthDisplaySettings display;
            display.safetyContour = display.safetyDepth = row[3].toDouble();
            display.shallowContour = row[4].toDouble();
            display.deepContour = row[5].toDouble();
            display.twoDepthShades = row[6].toInt();
            display.depthUnit = static_cast<DepthUnit>(row[7].toInt());
            const double depth = row[1].toDouble();
            const bool swept = row[8].toInt(), unreliable = row[9].toInt();
            std::string instructions;
            if (row[0] == "DEPARE" || row[0] == "DRGARE") {
                FeatureInfo f;
                f.objectClass = row[0].toStdString();
                f.attributes = {{"DRVAL1",row[1].toStdString()},{"DRVAL2",row[2].toStdString()}};
                instructions = depthAreaCommands(f,display);
                if (row[0] == "DEPARE")
                    QCOMPARE(std::string(depthAreaStyle(depth,row[2].toDouble(),display).fillInstruction),instructions);
            } else if (row[0] == "SOUNDG") {
                for (const auto& glyph : soundingSymbolNames(depth,display.safetyDepth,swept,unreliable,display.depthUnit)) {
                    if (!instructions.empty()) instructions += ';';
                    instructions += "SY(" + glyph + ")";
                }
            } else {
                HazardRules h;
                h.kind = row[0] == "WRECKS" ? HazardKind::Wreck : HazardKind::Obstruction;
                h.depth = depth;
                h.swept = swept;
                h.unreliable = unreliable;
                instructions = s52::hazardCommands(h,display).text;
            }
            QVERIFY2(instructions == row[10].toStdString(),(row.join('\t')+" => "+QByteArray::fromStdString(instructions)).constData());
            ++rows;
        }
        QCOMPARE(rows,234);
    }

    void upstreamDepthMatrix()
    {
        QFile file(QFINDTESTDATA("data/portrayal-reference/depth-conditions.tsv"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        file.readLine();
        int defined=0,observed=0;
        while (!file.atEnd()) {
            const auto row=file.readLine().trimmed().split('\t');
            QCOMPARE(row.size(),11);
            const auto value=[&](int i)->std::optional<double> {
                return row[i].isEmpty() ? std::nullopt : std::optional<double>(row[i].toDouble());
            };
            const double safety=row[2].toDouble();
            QByteArray instructions;
            bool displayBase=false;
            if (row[1]=="area") {
                enc::FeatureInfo f;
                f.objectClass=row[0].toStdString();
                if (value(4)) f.attributes.emplace_back("DRVAL1",row[4].toStdString());
                if (value(5)) f.attributes.emplace_back("DRVAL2",row[5].toStdString());
                instructions=QByteArray::fromStdString(depthAreaCommands(f,safety));
            } else {
                enc::DayFeature f;
                f.depthAreaLine=row[0]=="DEPARE";
                f.depthMin=value(4);
                f.depthMax=value(5);
                f.contourDepth=value(6);
                f.positionQuality=row[7].toInt();
                const auto style=depthContourStyle(prepareDepthContour(f),safety,value(3));
                displayBase=style.safety;
                QCOMPARE(style.priority(),f.depthAreaLine ? 3 : 5);
                QCOMPARE(style.aboveScaleMinimum(200001,200000),!style.safety);
                if (style.visible) {
                    instructions=QByteArray("LS(")+(style.lowAccuracy?"DASH,":"SOLD,")+
                                 (style.safety?"2,DEPSC)":"1,DEPCN)");
                }
            }
            QVERIFY2(instructions==row[8],(row.join('\t')+" => "+instructions).constData());
            QCOMPARE(displayBase,bool(row[9].toInt()));
            if (row[10]=="defined") ++defined; else ++observed;
        }
        QCOMPARE(defined,91);
        QCOMPARE(observed,6);
    }

    // 固定阈值、几何、像素密度和相机，以对照色表的独立数值检查每种笔色。
    void colorsAtFixedViewport()
    {
        const enc::qt::DayPortrayal portrayal(paletteChart(), 0);
        const enc::DepthDisplaySettings settings{10, 10, true};
        const auto frame = [&](enc::ColorScheme scheme) {
            return render(portrayal, settings, 5000, nullptr, {}, scheme);
        };
        const auto day = frame(enc::ColorScheme::Day);
        const auto dusk = frame(enc::ColorScheme::Dusk);
        const auto night = frame(enc::ColorScheme::Night);
        // 各像素分别对应 OpenCPN 5.14.2 中 DAY_BRIGHT、DUSK、NIGHT 的 RGB。
        struct Probe { QPoint point; const char *day, *dusk, *night; };
        const Probe probes[] = {
            {{10, 12}, "#83b295", "#15251f", "#080b09"},  // DEPIT
            {{35, 12}, "#73b6ef", "#16232f", "#030413"},  // DEPVS
            {{60, 12}, "#98c5f2", "#151b21", "#030413"},  // DEPMS
            {{85, 12}, "#bad5e1", "#0c0e0f", "#070707"},  // DEPMD
            {{110,12}, "#d4eaee", "#070707", "#070707"},  // DEPDW
            {{135,12}, "#c9b97a", "#2c291b", "#0d0a08"},  // LANDA
            {{155,12}, "#a3b4b7", "#292e2e", "#070707"},  // NODTA 覆盖底色
            {{35, 35}, "#7d898c", "#292e2e", "#1f2223"},  // DEPCN
            {{35, 42}, "#525a5c", "#363c3d", "#252929"},  // DEPSC
            {{35, 50}, "#525a5c", "#363c3d", "#252929"},  // CSTLN
            {{35, 51}, "#d3a6e9", "#3a1439", "#341234"},  // CHMGF 雷达显著岸线铺底
            {{110,74}, "#83b295", "#15251f", "#080b09"},  // 无两限的 DEPARE 命中默认行
            {{70, 75}, "#83b295", "#15251f", "#080b09"},  // 默认行不生成额外边框
            {{96, 96}, "#83b295", "#15251f", "#080b09"}   // 默认行不生成 PRTSUR01
        };
        for (const auto& probe : probes) {
            QCOMPARE(day.pixelColor(probe.point), QColor(probe.day));
            QCOMPARE(dusk.pixelColor(probe.point), QColor(probe.dusk));
            QCOMPARE(night.pixelColor(probe.point), QColor(probe.night));
        }
        QCOMPARE(frame(enc::ColorScheme::Day), day);
    }

    // 同一请求在两个单元可选中不同实线，超过本单元最大值则恢复普通线。
    void selectPerCell()
    {
        enc::DayChart chart;
        chart.features = {contour(20, 65.5), contour(5, 40.5), contour(20, 80.5)};
        auto empty = contour(10, 0);
        empty.lines.clear();
        chart.features.push_back(empty);
        const enc::qt::DayPortrayal first(chart, 0);
        QCOMPARE(first.effectiveSafetyContour(5).value(), 5.0);
        QCOMPARE(first.effectiveSafetyContour(10).value(), 20.0);
        QCOMPARE(first.effectiveSafetyContour(20).value(), 20.0);
        QVERIFY(!first.effectiveSafetyContour(30));
        chart.features.push_back(contour(12, 14.5));
        const enc::qt::DayPortrayal second(chart, 0);
        QCOMPARE(second.effectiveSafetyContour(10).value(), 12.0);
        enc::DepthDisplaySettings settings;
        settings.safetyContour = 10;
        const auto image = render(first, settings);
        QCOMPARE(image.pixelColor(60, 40), QColor(125, 137, 140));
        QCOMPARE(image.pixelColor(60, 65), QColor(82, 90, 92));
        QCOMPARE(image.pixelColor(60, 80), QColor(82, 90, 92));
        QVERIFY(image.pixelColor(60, 64) != noData);
        settings.safetyContour = 30;
        const auto ordinary = render(first, settings);
        QCOMPARE(ordinary.pixelColor(60, 65), QColor(125, 137, 140));
        QCOMPARE(ordinary.pixelColor(60, 64), noData);
    }

    // 验证低质量虚线及选中安全线的比例尺豁免。
    void contourQualityAndScale()
    {
        enc::DayChart chart;
        chart.features = {contour(5, 40.5, 4), contour(20, 80.5, 9)};
        enc::SoundingGroup sounding;
        sounding.scaleMinimum = 10000;
        sounding.points.push_back({location(80, 64), 7});
        chart.soundings.push_back(sounding);
        const enc::qt::DayPortrayal portrayal(chart, 0);
        enc::DepthDisplaySettings settings;
        settings.safetyContour = 10;
        std::size_t submitted = 0;
        const auto close = render(portrayal, settings, 10000, &submitted);
        QCOMPARE(submitted, std::size_t{3});
        for (int y : {40, 80}) {
            const auto ink = inkPixels(close, {25, y, 100, 1});
            QVERIFY(ink > 25 && ink < 99);
        }
        const auto distantFrame = render(portrayal, settings, 10001, &submitted);
        QCOMPARE(submitted, std::size_t{1});
        QCOMPARE(inkPixels(distantFrame, {25, 40, 100, 1}), 0);
        QVERIFY(inkPixels(distantFrame, {25, 80, 100, 1}) > 25);
        QCOMPARE(inkPixels(distantFrame, {65, 50, 30, 26}), 0);
    }

    // DEPCNT02 的缺失 VALDCO 局部初值为零，会在请求零米时提升线型；查询的源水深仍缺失。
    void encodedDepthAreaLine()
    {
        enc::DayChart chart;
        auto boundary = contour(0, 40.5);
        boundary.contourDepth.reset();
        auto unknown = boundary;
        unknown.lines = {{location(8, 70.5), location(152, 70.5)}};
        boundary.depthMin = 7;
        boundary.depthMax = 12;
        chart.features = {boundary, unknown};
        const enc::qt::DayPortrayal portrayal(chart, 0);
        QVERIFY(!portrayal.effectiveSafetyContour(10));
        const auto inRange = render(portrayal, {10, 30, true});
        QCOMPARE(inRange.pixelColor(60, 40), QColor(82, 90, 92));
        const auto atZero = render(portrayal, {0, 30, true});
        QCOMPARE(atZero.pixelColor(60, 70), QColor(82, 90, 92));
        QCOMPARE(atZero.pixelColor(60, 40), QColor(125, 137, 140));
    }

    // 独立改变两个参数，观察面填充和测深颜色。
    void depthAreaAndSoundingSettings()
    {
        auto chart = pointChart(10);
        enc::DayFeature area;
        area.depthMin = 12;
        area.depthMax = 20;
        area.areas.push_back({{{-10,-8}, {10,-8}, {10,8}, {-10,8}}, {}});
        chart.features.push_back(area);
        const enc::qt::DayPortrayal portrayal(chart, 0);
        enc::DepthDisplaySettings settings{10, 10.1, true};
        const auto shallowInk = render(portrayal, settings);
        QCOMPARE(shallowInk.pixelColor(25, 25), QColor(186, 213, 225));
        settings.safetyDepth = 9;
        const auto deepInk = render(portrayal, settings);
        settings.safetyDepth = 10;
        QCOMPARE(render(portrayal,settings),deepInk); // 原 SNDFRM02 比较 10.01 米。
        QCOMPARE(deepInk.pixelColor(25, 25), shallowInk.pixelColor(25, 25));
        int minShallow = 255, minDeep = 255;
        for (int x = 63; x <= 95; ++x)
            for (int y = 52; y <= 75; ++y) {
                minShallow = std::min(minShallow, shallowInk.pixelColor(x, y).red());
                minDeep = std::min(minDeep, deepInk.pixelColor(x, y).red());
            }
        QVERIFY(minShallow < 35);
        QVERIFY(minDeep >= 125 && minDeep < 145);
        settings.safetyContour = 15;
        settings.showSoundings = false;
        const auto higher = render(portrayal, settings);
        QCOMPARE(higher.pixelColor(25, 25), QColor(152, 197, 242));
        QCOMPARE(higher.pixelColor(76, 64), higher.pixelColor(25, 25));
    }

    // 按原版 RenderMPSArray 的码位和宿主经校准的设备字体独立合成整幅期望图。
    void digitsAndQuality()
    {
        const auto font=enc::qt::nativeSoundingFont(96,96./25.4);
        QVERIFY(font && font->atlas);
        const auto digits=[&](std::initializer_list<int> codes,QColor color) {
            QImage frame(160,128,QImage::Format_ARGB32_Premultiplied);
            frame.fill(noData);
            QPainter painter(&frame);
            for (int code : codes) {
                const int slot=code/10, digit=code%10;
                const auto& src=font->digits[digit];
                const int x=80-int((slot<4 ? slot*src.width : slot==4 ? -src.width : 0)*font->dipFactor);
                const int y=64-int((slot<5 ? src.height/2 : src.height/5)*font->dipFactor);
                QImage image(src.width,src.height,QImage::Format_ARGB32_Premultiplied);
                for (int row=0; row<src.height; ++row) for (int col=0; col<src.width; ++col) {
                    const auto idx=(src.top+row)*font->atlas->width+src.left+col;
                    color.setAlpha(font->atlas->rgba[4*idx+3]);
                    image.setPixelColor(col,row,color);
                }
                painter.drawImage(x,y,image);
            }
            painter.end();
            return frame;
        };
        const QColor shallow(7,7,7),deep(125,137,140);
        const auto base=pointImage(1);
        QCOMPARE(base,digits({11},shallow));
        QCOMPARE(pointImage(1.2),digits({11,52},shallow));
        QCOMPARE(pointImage(31.9),digits({13,1},deep));
        QCOMPARE(pointImage(30.9),digits({23,10,59},deep));
        QCOMPARE(pointImage(1234),digits({21,12,3,44},deep));
        QCOMPARE(pointImage(100001),pointImage(99999)); // SNDFRM02 把异常大值写为 99999。
        QCOMPARE(pointImage(-100001),pointImage(0));
        QVERIFY(pointImage(-1)!=base);
        enc::SoundingGroup low;
        low.positionQuality=4;
        const auto ring=pointImage(1,low);
        QVERIFY(ring!=base);
        low.positionQuality=0;
        for (int value : {3,4,5,8,9}) {
            low.quality={1,value};
            QCOMPARE(pointImage(1,low),ring);
        }
        low.quality={1};
        low.status={18};
        QCOMPARE(pointImage(1,low),ring);
        low.status={1};
        QCOMPARE(pointImage(1,low),base);
        low.technique={6};
        QVERIFY(pointImage(1,low)!=base && pointImage(1,low)!=ring);
    }

    // 视口之外的锚点仍可贡献符号边缘，单元覆盖孔内不能留下像素。
    void soundingEntersViewportAndCoverageClips()
    {
        enc::DayChart chart;
        enc::SoundingGroup group;
        group.points = {{location(-3, 30), 1.2}, {location(80, 64), 9.5},
                        {location(-55, 30), 9.5}};
        chart.soundings.push_back(group);
        const enc::qt::DayPortrayal portrayal(chart, 0);
        QPainterPath coverage;
        coverage.addRect(extent.adjusted(-2,0,0,0));
        coverage.addRect(QRectF(-2, -2, 4, 4));
        std::size_t submitted = 0;
        const auto image = render(portrayal, {}, 0, &submitted, coverage);
        QCOMPARE(submitted, std::size_t{2});
        QVERIFY(inkPixels(image, {0, 30, 6, 11}) > 0);
        for (int y = 50; y <= 77; ++y)
            for (int x = 66; x <= 93; ++x)
                QCOMPARE(image.pixelColor(x, y).alpha(), 0);
        enc::DepthDisplaySettings hidden;
        hidden.showSoundings = false;
        render(portrayal, hidden, 0, &submitted);
        QCOMPARE(submitted, std::size_t{0});
    }
};

QTEST_MAIN(DepthPortrayalTest)
#include "depth_portrayal_test.moc"
