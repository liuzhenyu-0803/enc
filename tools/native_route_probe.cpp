// 在地图宿主已绑定的透明帧缓冲上反复驱动无 Qt 的原生海图图层，分别计量提交和完成时间。
#include "reference_scene_settings.h"
#include "route_memory.h"
#include <enc/day_chart.h>
#include <enc/gl/chart_layer.h>
#include <enc/qt/native_resources.h>
#include <enc/qt/native_sounding_font.h>
#include "../sdk/qt/gl_chart_frame.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLDebugLogger>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <iostream>

namespace {
using enc::gl::ChartBaseView;
using namespace enc::reference;

// 记录同一帧从开始到 SDK 返回，以及同一开始到 GL 确认完成的两段累计时间。
struct Sample { double submitted, completed; };

// 以最近排名法统计非插值分位数；两种时间各自排序。
QJsonObject summary(const std::vector<Sample>& samples)
{
    const auto times = [&](double Sample::*field) {
        std::vector<double> ms;
        for (const auto& sample : samples) ms.push_back(sample.*field);
        std::sort(ms.begin(),ms.end());
        const auto percentile = [&](double p) { return ms[std::size_t(std::ceil(p*ms.size()))-1]; };
        return QJsonObject{{"p50",percentile(.50)},{"p95",percentile(.95)},{"max",ms.back()}};
    };
    return {{"frames",int(samples.size())},{"submit_ms",times(&Sample::submitted)},
            {"complete_ms",times(&Sample::completed)}};
}

// 对齐采集的北向上墨卡托相机。OpenCPN 的海图坐标使用整数半宽和半高。
ChartBaseView cameraView(const QJsonObject& camera)
{
    constexpr double pi = 3.14159265358979323846;
    const int width=integer(camera,"width",1,16384), height=integer(camera,"height",1,16384);
    if (integer(camera,"projectionType",0,100)!=1 || number(camera,"rotation",-10,10)!=0 ||
        number(camera,"skew",-10,10)!=0)
        throw std::runtime_error("Expected north-up Web Mercator");
    const double world = 2*pi*6378137.*.9996*number(camera,"viewScalePpm",1e-12,1000);
    const double lon = number(camera,"centerLon",-180,180);
    const double lat = number(camera,"centerLat",-85.05112878,85.05112878)*pi/180.;
    return {.5+lon/360.+(.5*width-width/2)/world,.5-std::asinh(std::tan(lat))/(2*pi)+(.5*height-height/2)/world,
            world,double(width),double(height),number(camera,"scaleDenominator",1,1e12)};
}

// 沿同一条地理路线先平移再放大，反向按原相机逐个返回。
std::vector<ChartBaseView> route(ChartBaseView start)
{
    std::vector<ChartBaseView> poses{start};
    for (int i=1; i<=16; ++i) {
        auto next=start;
        next.centerX+=.4*start.width/start.worldPixels*i/16.;
        next.centerY-=.1*start.height/start.worldPixels*i/16.;
        poses.push_back(next);
    }
    const auto shifted=poses.back();
    for (int i=1; i<=16; ++i) {
        auto next=shifted;
        const auto zoom=std::pow(1.5,i/16.);
        next.worldPixels*=zoom;
        next.scaleDenominator/=zoom;
        poses.push_back(next);
    }
    for (int i=31; i>=0; --i) poses.push_back(poses[i]);
    return poses;
}

// 读回在计时之外进行；拒绝透明空帧，返回原始 RGBA8 的指纹及实际墨迹数。
QJsonObject footprint(QOpenGLFunctions& gl, int width, int height,const char* pose)
{
    QImage pixels(width,height,QImage::Format_RGBA8888);
    if (pixels.isNull()) throw std::runtime_error("Cannot allocate framebuffer readback");
    gl.glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.bits());
    int drawn=0;
    for (qsizetype i=3; i<pixels.sizeInBytes(); i+=4) drawn+=pixels.constBits()[i]!=0;
    const auto error=gl.glGetError();
    if (!drawn || error!=GL_NO_ERROR)
        throw std::runtime_error("Native framebuffer readback: "+std::to_string(drawn)+" nontransparent pixels, GL error "+std::to_string(error));
    const auto directory=qEnvironmentVariable("ENC_NATIVE_FRAME_DIRECTORY");
    if (!directory.isEmpty() && !pixels.mirrored().save(QDir(directory).filePath(QString::fromLatin1(pose)+".png")))
        throw std::runtime_error("Cannot save route comparison frame");
    const auto raw=QByteArray::fromRawData(reinterpret_cast<const char*>(pixels.bits()),int(pixels.sizeInBytes()));
    return {{"ink_pixels",drawn},{"rgba_sha256",QString::fromLatin1(QCryptographicHash::hash(raw,QCryptographicHash::Sha256).toHex())}};
}

// 宿主提供相机、字体及两个附件。所有海图的几何、文字绘制均走原生 SDK。
QJsonObject run(const QJsonObject& manifest,const QString& directory, bool es)
{
    const auto camera=manifest.value("camera").toObject(), display=manifest.value("display").toObject();
    const auto first=cameraView(camera);
    const int width=int(first.width),height=int(first.height);
    const auto dpi=number(display,"logicalDpiX",12,1200),ratio=number(display,"devicePixelRatio",.25,8);
    auto settings=displaySettings(display);
    settings.declutterText=flag(display,"declutterText");
    settings.displayWidthMm=number(camera,"displayWidthMM",1,20000);
    settings.displayPixelsPerMm=number(camera,"monitorWidthPixels",1,100000)/settings.displayWidthMm;
    const auto scheme=display.value("scheme").toString();
    if (scheme!="DAY_BRIGHT" && scheme!="DUSK" && scheme!="NIGHT") throw std::runtime_error("Unknown color scheme");
    const auto color=scheme=="DAY_BRIGHT"?enc::ColorScheme::Day:scheme=="DUSK"?enc::ColorScheme::Dusk:enc::ColorScheme::Night;

    QSurfaceFormat format;
    format.setRenderableType(es?QSurfaceFormat::OpenGLES:QSurfaceFormat::OpenGL);
    format.setVersion(3,0);
    QOpenGLContext context;
    context.setFormat(format);
    if (!context.create() || context.isOpenGLES()!=es) throw std::runtime_error("Requested GL API unavailable");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    if (!surface.isValid() || !context.makeCurrent(&surface)) throw std::runtime_error("Could not bind GL context");
    auto& gl=*context.functions();
    QOpenGLDebugLogger debug;
    if (qEnvironmentVariableIsSet("ENC_NATIVE_GL_DEBUG")) {
        GLint flags=0;
        GLfloat widths[2]{},current=0;
        if (!es) gl.glGetIntegerv(0x821e,&flags);
        gl.glGetFloatv(GL_ALIASED_LINE_WIDTH_RANGE,widths);
        gl.glGetFloatv(GL_LINE_WIDTH,&current);
        std::cerr<<"context flags "<<flags<<", aliased widths "<<widths[0]<<".."<<widths[1]<<", current "<<current<<'\n';
        if (debug.initialize()) {
            QObject::connect(&debug,&QOpenGLDebugLogger::messageLogged,[](const QOpenGLDebugMessage& message){
                if (message.type()==QOpenGLDebugMessage::ErrorType) std::cerr<<message.message().toStdString()<<'\n';
            });
            debug.startLogging(QOpenGLDebugLogger::SynchronousLogging);
        }
    }
    QOpenGLFramebufferObjectFormat fb;
    fb.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
    fb.setInternalTextureFormat(GL_RGBA8);
    QOpenGLFramebufferObject target(width,height,fb);
    const auto bits=camera.value("colorBits").toArray();
    if (bits!=QJsonArray{10,10,10,2} && bits!=QJsonArray{8,8,8,8})
        throw std::runtime_error("Replay requires a reference framebuffer with alpha");
    fb.setInternalTextureFormat(bits[0].toInt()==10?GL_RGB10_A2:GL_RGBA8);
    QOpenGLFramebufferObject window(width,height,fb);
    if (!window.isValid() || !target.isValid() || !window.bind()) throw std::runtime_error("Could not create chart FBOs");
    for (int channel=0; channel<4; ++channel) {
        GLint actual=0;
        gl.glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                                                 GL_FRAMEBUFFER_ATTACHMENT_RED_SIZE+channel,&actual);
        if (actual!=bits[channel].toInt())
            throw std::runtime_error("Framebuffer channel "+std::to_string(channel)+" has "+std::to_string(actual)+" bits");
    }
    gl.glViewport(0,0,width,height);
    gl.glClearColor(0,0,0,0);
    gl.glFinish();
    const auto renderer=QString::fromLatin1(reinterpret_cast<const char*>(gl.glGetString(GL_RENDERER)));
    if (renderer.isEmpty()) throw std::runtime_error("Missing GL renderer name");
    for (const char* software : {"llvmpipe","softpipe","swiftshader","software","basic render","gdi generic","warp","lavapipe"})
        if (renderer.contains(QString::fromLatin1(software),Qt::CaseInsensitive))
            throw std::runtime_error("Performance replay requires a hardware renderer");
    QJsonObject output{{"renderer",renderer},{"gl",QString::fromLatin1(reinterpret_cast<const char*>(gl.glGetString(GL_VERSION)))},
                       {"width",width},{"height",height},{"safety_contour",settings.safetyContour},{"safety_depth",settings.safetyDepth}};
    QElapsedTimer clock;
    clock.start();
    const auto ms=[&] { return clock.nsecsElapsed()*1e-6; };
    const auto cell=referenceCell(manifest.value("cell").toObject(),directory);
    const double catalogAt=ms();
    auto chart=enc::readDayChart(cell);
    if (!chart.error.empty()) throw std::runtime_error(chart.error);
    const double decodedAt=ms();
    enc::gl::ChartLayer layer(cell,chart);
    layer.setTextRasterizer(enc::qt::nativeChartText);
    layer.setSoundingFontProvider(enc::qt::nativeSoundingFont);
    chart={};
    const double compiledAt=ms();
    const auto symbols=std::make_shared<enc::gl::HazardSymbols>(enc::gl::HazardSymbols::load(
        enc::qt::portrayalDataDirectory(),color));
    const auto label=enc::qt::nativeWreckLabel(dpi,ratio,color);
    const double resourcesAt=ms();
    std::string error;
    if (!layer.initialize([&](const char* name){return context.getProcAddress(name);},es,error)) throw std::runtime_error(error);
    const double initializedAt=ms();
    const std::array<int,4> scissor{0,0,width,height};
    const auto paint=[&](const ChartBaseView& view) {
        const double begin=ms();
        target.bind();
        gl.glClear(GL_COLOR_BUFFER_BIT);
        if (!layer.drawGraphics(view,scissor,settings,color,dpi*ratio,symbols,label,error)) throw std::runtime_error(error);
        enc::qt::presentChartGraphics(*context.extraFunctions(),target,window.handle());
        layer.drawText(scissor);
        const double submitted=ms();
        gl.glFinish();
        return Sample{submitted-begin,ms()-begin};
    };
    const auto firstFrame=paint(first);
    const double readyAt=ms();
    const auto ink=footprint(gl,width,height,"first");
    output["first_frame"] = ink;
    output["cell"] = QString::fromStdString(cell.id);
    output["edition"]=cell.edition;
    output["update"]=cell.update;
    output["startup_ms"]=QJsonObject{{"catalog",catalogAt},{"decode",decodedAt-catalogAt},
        {"compile_and_release_source",compiledAt-decodedAt},{"prepare_resources",resourcesAt-compiledAt},
        {"initialize",initializedAt-resourcesAt},
        {"draw_complete",firstFrame.completed},{"total",readyAt}};

    const auto poses=route(first);
    std::vector<Sample> staticFrames,moving;
    for (int i=0; i<64; ++i) staticFrames.push_back(paint(first));
    for (std::size_t i=1; i<poses.size(); ++i) {
        moving.push_back(paint(poses[i]));
        if (i==32) output["zoomed_frame"]=footprint(gl,width,height,"zoomed");
    }
    if (ink!=footprint(gl,width,height,"return")) throw std::runtime_error("Camera round trip changed the reference frame");
    if (ink==output.value("zoomed_frame").toObject()) throw std::runtime_error("Camera route did not change the chart");
    output["stationary"]=summary(staticFrames);
    output["pan_zoom_return"]=summary(moving);
    output["open_datasets_at_end"]=qint64(enc::residentDatasetCount());
    recordPeakWorkingSet(output);
    layer.release();
    return output;
}
}

// 使用同一份固定视口清单和交换集；显式选择 ES 或桌面 GL 防止驱动静默换后端。
int main(int argc,char** argv)
{
    const bool es=argc==4 && std::string(argv[3])=="--es";
    if (argc!=3 && !es) { std::cerr<<"Usage: native_route_probe manifest.json ENC-directory [--es]\n"; return 2; }
    QCoreApplication::setAttribute(es?Qt::AA_UseOpenGLES:Qt::AA_UseDesktopOpenGL);
    QApplication app(argc,argv);
    try {
        QFile file(app.arguments().at(1));
        if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read manifest");
        const auto manifest=QJsonDocument::fromJson(file.readAll());
        if (!manifest.isObject()) throw std::runtime_error("Invalid manifest");
        const auto result=run(manifest.object(),app.arguments().at(2),es);
        std::cout<<QJsonDocument(result).toJson(QJsonDocument::Compact).constData()<<"\n";
    } catch (const std::exception& e) { std::cerr<<e.what()<<"\n"; return 2; }
    return 0;
}
