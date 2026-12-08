// 从 OpenCPN 参考帧的真实墨卡托相机和同一 ENC 独立重绘 SDK 的完整海图视口。
#include <enc/day_chart.h>
#include <enc/qt/chart_overlay.h>
#include <enc/gl/chart_base_layer.h>
#include "portrayal_basemap.h"
#include "windows_font_smoothing.h"
#include "../sdk/qt/gl_chart_frame.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLPaintDevice>
#include <QPainter>
#include <QPaintEngine>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
// 参考清单有缺项时终止复放，避免 Qt 的 JSON 默认值产生另一套看似合理的画面。
double number(const QJsonObject& object, const char* key, double low, double high)
{
    const auto value = object.value(key);
    const double n = value.toDouble();
    if (!value.isDouble() || !std::isfinite(n) || n < low || n > high)
        throw std::runtime_error(std::string("Invalid numeric field: ") + key);
    return n;
}

// 尺寸、版次和显示类别只接受整数。
int integer(const QJsonObject& object, const char* key, int low, int high)
{
    const double n = number(object, key, low, high);
    if (n != std::floor(n)) throw std::runtime_error(std::string("Expected integer: ") + key);
    return static_cast<int>(n);
}

// 所有影响要素显隐的开关都必须从基准读取。
bool flag(const QJsonObject& object, const char* key)
{
    if (!object.value(key).isBool()) throw std::runtime_error(std::string("Expected boolean: ") + key);
    return object.value(key).toBool();
}

// 显式应用航海员设置与文字组。
enc::DepthDisplaySettings displaySettings(const QJsonObject& display)
{
    enc::DepthDisplaySettings s;
    s.safetyDepth = number(display, "safetyDepth", 0, 20000);
    s.safetyContour = number(display, "safetyContour", 0, 20000);
    s.displayCategory = integer(display, "displayCategory", 0, 2);
    s.showSoundings = flag(display, "showSoundings");
    s.symbolizedBoundaries = flag(display, "symbolizedBoundaries");
    s.simplifiedPoints = flag(display, "simplifiedPoints");
    s.showQuality = flag(display, "showQuality");
    s.showAtonText = flag(display, "showAtonText");
    s.showLightDescriptions = flag(display, "showLightDescriptions");
    s.showAnchorInfo = flag(display, "showAnchorInfo");
    if (!display.value("textGroups").isArray()) throw std::runtime_error("Expected textGroups array");
    s.textGroups.clear();
    for (const auto& value : display.value("textGroups").toArray()) {
        if (!value.isDouble() || value.toInt(-2) < -1) throw std::runtime_error("Invalid text group");
        s.textGroups.insert(value.toInt());
    }
    return s;
}

// 使用与 OpenCPN toSM 相同的球面半径和中心像素；绝不由图上物标拟合相机。
enc::qt::OverlayFrame replayCamera(const QJsonObject& camera, const QSize& physical, double dpr)
{
    constexpr double pi = 3.14159265358979323846;
    const double lon = number(camera, "centerLon", -180, 180);
    const double lat = number(camera, "centerLat", -85.05112878, 85.05112878);
    const double world = 2 * pi * 6378137. * .9996 * number(camera, "viewScalePpm", 1e-12, 1000) / dpr;
    const double cx = number(camera, "centerX", 0, physical.width()) / dpr;
    const double cy = number(camera, "centerY", 0, physical.height()) / dpr;
    const double x = .5 + lon / 360.;
    const double y = .5 - std::asinh(std::tan(lat * pi / 180.)) / (2 * pi);
    const QTransform projection(world, 0, 0, world, cx-world*x, cy-world*y);
    if (camera.value("projectionType").toInt(-1) != 1 || camera.value("rotation").toDouble(1.) != 0 ||
        camera.value("skew").toDouble(1.) != 0)
        throw std::runtime_error("Replay requires north-up Mercator");
    const auto corners = camera.value("controlPoints").toArray();
    if (corners.size()!=4) throw std::runtime_error("Expected four captured viewport corners");
    for (const auto& item : corners) {
        const auto p=item.toObject();
        const double phi=number(p,"lat",-85.05112878,85.05112878)*pi/180.;
        const auto device = dpr * projection.map(QPointF(.5+number(p,"lon",-180,180)/360.,.5-std::asinh(std::tan(phi))/(2*pi)));
        const auto captured = QPointF(number(p,"x",0,physical.width()-1), number(p,"y",0,physical.height()-1));
        if (QLineF(device,captured).length() > .001) throw std::runtime_error("Reference corner transform mismatch");
    }
    return {projection, QRectF(QPointF(), QSizeF(physical)/dpr), number(camera,"scaleDenominator",1,1e12)};
}

// 校验更新链与图幅身份，避免把另一版图幅的差异归入绘制误差。
enc::Cell referenceCell(const QJsonObject& cell, const QString& directory)
{
    const auto catalog = enc::readCatalog(std::filesystem::u8path(directory.toUtf8().constData()));
    const auto id = cell.value("id").toString().toStdString();
    const int edition = integer(cell, "edition", 1, 65535);
    const int update = integer(cell, "update", 0, 999);
    const auto match = std::find_if(catalog.cells.begin(), catalog.cells.end(), [&](const auto& c) {
        return c.id == id && c.edition == edition && c.update == update;
    });
    if (match == catalog.cells.end()) throw std::runtime_error("ENC identity, edition or update mismatch: " + id);
    return *match;
}

// 只输入源海图和参数；像素比较在另一工具内完成。
QImage render(const QJsonObject& manifest, const QString& directory, const QString& hostBasemap, bool nativeBase)
{
    const auto camera = manifest.value("camera").toObject();
    const auto display = manifest.value("display").toObject();
    const QSize size(integer(camera, "width", 1, 16384), integer(camera, "height", 1, 16384));
    const double dpr = number(display, "devicePixelRatio", .25, 8);
    auto settings = displaySettings(display);
    settings.displayPixelsPerMm = number(camera,"monitorWidthPixels",1,100000) / number(camera,"displayWidthMM",1,20000);
    settings.declutterText = flag(display,"declutterText");
    const auto palette = display.value("scheme").toString();
    if (palette != "DAY_BRIGHT" && palette != "DUSK" && palette != "NIGHT")
        throw std::runtime_error("Unknown color scheme");
    const auto scheme = palette == "DAY_BRIGHT" ? enc::ColorScheme::Day :
                        palette == "DUSK" ? enc::ColorScheme::Dusk : enc::ColorScheme::Night;
    const auto frame = replayCamera(camera, size, dpr);
    // ViewPort 的宿主中心允许半像素；s52plib 投影 ENC 时使用整数半宽高。
    auto chartFrame = frame;
    const double dx = (size.width()/2 - camera.value("centerX").toDouble())/dpr;
    const double dy = (size.height()/2 - camera.value("centerY").toDouble())/dpr;
    chartFrame.worldToScreen = frame.worldToScreen * QTransform::fromTranslate(dx,dy);
    const auto cell = referenceCell(manifest.value("cell").toObject(), directory);
    const auto chart = enc::readDayChart(cell);
    if (!chart.error.empty()) throw std::runtime_error(chart.error);
    QFile shape(hostBasemap);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!shape.open(QIODevice::ReadOnly) || !hash.addData(&shape) ||
        hash.result().toHex() != manifest.value("host").toObject().value("sha256Shape").toString().toLatin1())
        throw std::runtime_error("World basemap identity mismatch");
    shape.close();

    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    QOpenGLContext context;
    context.setFormat(format);
    if (!context.create() || context.isOpenGLES()) throw std::runtime_error("Desktop OpenGL unavailable");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    if (!surface.isValid() || !context.makeCurrent(&surface)) throw std::runtime_error("GL surface unavailable");
    QOpenGLFramebufferObjectFormat fbFormat;
    fbFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
    fbFormat.setInternalTextureFormat(GL_RGBA8);
    const int samples = integer(display, "samples", 0, 64);
    fbFormat.setSamples(samples);
    QOpenGLFramebufferObject target(size, fbFormat);
    if (!target.isValid() || !target.bind() || target.format().samples() != samples)
        throw std::runtime_error("Requested framebuffer format unavailable");
    const int dpiX = integer(display, "logicalDpiX", 12, 1200);
    const int dpiY = integer(display, "logicalDpiY", 12, 1200);
    enc::qt::ChartFrameDevice device(size,dpr,dpiX,dpiY,dpiX,dpiY);
    QPainter painter(&device);
    if (!painter.isActive() || painter.paintEngine()->type() != QPaintEngine::OpenGL2)
        throw std::runtime_error("Qt OpenGL paint engine unavailable");
    paintReferenceBasemap(painter, frame, hostBasemap, scheme);
    std::unique_ptr<enc::qt::ChartOverlay> overlay;
    if (!nativeBase) {
        overlay = std::make_unique<enc::qt::ChartOverlay>(cell,chart,enc::qt::OverlayProjection::WebMercator);
        overlay->paint(painter, chartFrame, settings, scheme, enc::qt::ChartPass::Graphics);
    }
    painter.end();
    if (nativeBase) {
        enc::gl::ChartBaseLayer layer(std::make_shared<enc::gl::ChartBase>(cell,chart));
        std::string error;
        if (!layer.initialize([&](const char* n) { return context.getProcAddress(n); },false,error))
            throw std::runtime_error(error);
        const auto center = chartFrame.worldToScreen.inverted().map(frame.screenRect.center());
        const enc::gl::ChartBaseView cameraView{center.x(),center.y(),frame.worldToScreen.m11()*dpr,
            double(size.width()),double(size.height()),frame.scaleDenominator};
        context.functions()->glViewport(0,0,size.width(),size.height());
        if (!layer.draw(cameraView,{0,0,size.width(),size.height()},settings,scheme,error)) throw std::runtime_error(error);
        layer.release();
    }
    // OpenCPN 先在 RGBA8 纹理中缓存完整图面，再把它送到窗口并在窗口上叠字。
    const auto bits = camera.value("colorBits").toArray();
    const bool tenBit = bits == QJsonArray{10,10,10,2};
    if (!tenBit && bits != QJsonArray{8,8,8,8} && bits != QJsonArray{8,8,8,0})
        throw std::runtime_error("Unsupported captured window color precision");
    fbFormat.setInternalTextureFormat(tenBit ? GL_RGB10_A2 : bits[3].toInt() ? GL_RGBA8 : GL_RGB8);
    fbFormat.setSamples(0);
    QOpenGLFramebufferObject window(size,fbFormat);
    if (!window.isValid()) throw std::runtime_error("Requested presentation format unavailable");
    enc::qt::presentChartGraphics(*context.extraFunctions(),target,window.handle());
    GLint actualBits[4]{};
    for (int c=0; c<4; ++c) context.functions()->glGetIntegerv(GL_RED_BITS+c,&actualBits[c]);
    if (overlay) {
        QPainter text(&device);
        overlay->paint(text,chartFrame,settings,scheme,enc::qt::ChartPass::Text);
    }
    std::cout << context.functions()->glGetString(GL_RENDERER) << ", "
              << context.functions()->glGetString(GL_VERSION) << ", "
              << size.width() << "x" << size.height() << ", DPI "
              << device.logicalDpiX() << "x" << device.logicalDpiY() << ", MSAA " << samples << "\n";
    std::cout << "Framebuffer color bits [" << actualBits[0] << ',' << actualBits[1] << ','
              << actualBits[2] << ',' << actualBits[3] << "]\n";
#ifdef _WIN32
    std::cout << "Windows font smoothing " << enc::reference::windowsFontSmoothingJson() << "\n";
#endif
    // RGB10_A2 的两位 alpha 只描述窗口存储，图像验收读取原版相同的 RGB8 通道。
    QImage pixels(size, QImage::Format_RGBA8888);
    context.functions()->glReadPixels(0,0,size.width(),size.height(),GL_RGBA,GL_UNSIGNED_BYTE,pixels.bits());
    return pixels.mirrored(false,true).convertToFormat(QImage::Format_RGB32);
}
}

// 第三个参数始终是新 PNG，不覆盖基准或已有对照结果。
int main(int argc, char** argv)
{
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
    QApplication app(argc, argv);
    const auto args = app.arguments();
    try {
        const bool nativeBase = args.size()==6 && args[5]=="--native-base";
        if (args.size()!=5 && !nativeBase)
            throw std::runtime_error("Usage: render_chart_frame manifest.json ENC-directory new-sdk.png host-basemap.shp [--native-base]");
        QFile input(args[1]);
        if (!input.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot open manifest");
        QJsonParseError parseError;
        const auto manifest = QJsonDocument::fromJson(input.readAll(), &parseError);
        if (parseError.error || !manifest.isObject()) throw std::runtime_error("Invalid manifest JSON");
        const auto frame = render(manifest.object(), args[2], args[4], nativeBase);
        if (frame.isNull()) throw std::runtime_error("Framebuffer readback failed");
        QFile output(args[3]);
        if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) throw std::runtime_error("Output must be a new file");
        if (!frame.save(&output, "PNG")) {
            output.remove();
            throw std::runtime_error("PNG write failed");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 2;
    }
    return 0;
}
