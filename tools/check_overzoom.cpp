// 在上游海图渲染后的真实 RGB 像素上叠加 PC 画布提示，比较整个窗口左上区域。
#include "../sdk/qt/coverage_portrayal.h"
#include "../sdk/qt/gl_chart_frame.h"
#include <QApplication>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOffscreenSurface>
#include <enc/chart_scale.h>
#include <QImage>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QDebug>

int main(int argc, char** argv)
{
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);
    QApplication app(argc,argv);
    const auto args=app.arguments();
    if (args.size()!=2) return 2;
    QDir captures(args[1]);
    QFile manifest(captures.filePath("scale-reference.json"));
    if (!manifest.open(QIODevice::ReadOnly)) return 2;
    const auto scenes=QJsonDocument::fromJson(manifest.readAll()).object().value("cases").toObject();
    for (const auto& key:{"below","above"}) {
        const auto scene=scenes.value(key).toObject();
        const auto scale=scene.value("senc").toObject().value("nativeScale").toInt();
        const auto denominator=scene.value("camera").toObject().value("scaleDenominator").toDouble();
        const auto changed=scene.value("emboss").toObject().value("differentPixels").toInt(-1);
        if (scale<=0 || denominator<=0 || changed<0 || enc::isChartOverzoom(scale,denominator)!=(changed>0)) return 2;
    }
    const auto above=scenes.value("above").toObject();
    const auto camera=above.value("camera").toObject();
    const auto toolbar=camera.value("toolbarRect").toArray();
    const auto capturedBounds=above.value("emboss").toObject().value("bounds").toArray();
    if (toolbar.size()!=4 || capturedBounds.size()!=4) return 2;
    const int dpi=camera.value("windowDpi").toInt(), toolbarWidth=toolbar[2].toInt(-1);
    auto input=QImage(captures.filePath("overzoom-before.png")).convertToFormat(QImage::Format_RGB32);
    const auto expected=QImage(captures.filePath("overzoom-after.png")).convertToFormat(QImage::Format_RGB32);
    if (input.isNull() || expected.size()!=input.size() || dpi<=0 || toolbarWidth<0) {
        qCritical()<<"Invalid capture or camera"<<input.size()<<expected.size()<<"windowDpi"<<dpi<<"toolbarWidth"<<toolbarWidth;
        return 2;
    }
    // 原版窗口是 RGB10_A2。先将原图写入 RGBA8，再以原版的 blit 方式传送到表示缓冲。
    QOpenGLContext context;
    if (!context.create() || context.isOpenGLES()) return 2;
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    if (!context.makeCurrent(&surface)) return 2;
    auto& gl=*context.functions();
    const QSize size=input.size();
    QOpenGLFramebufferObjectFormat fmt;
    fmt.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
    fmt.setInternalTextureFormat(GL_RGBA8);
    QOpenGLFramebufferObject base(size,fmt);
    fmt.setInternalTextureFormat(GL_RGB10_A2);
    QOpenGLFramebufferObject window(size,fmt);
    if (!base.isValid() || !window.isValid() || !base.bind()) return 2;
    enc::qt::ChartFrameDevice device(size,1,dpi,dpi,dpi,dpi);
    {
        QPainter painter(&device);
        painter.drawImage(QPoint(0,0),input);
    }
    enc::qt::presentChartGraphics(*context.extraFunctions(),base,window.handle());
    const auto previous=input;
    {
        QPainter painter(&device);
        enc::qt::CoveragePortrayal::overzoom(painter,{toolbarWidth,0},enc::ColorScheme::Day);
    }
    QImage pixels(size,QImage::Format_RGBA8888);
    gl.glReadPixels(0,0,size.width(),size.height(),GL_RGBA,GL_UNSIGNED_BYTE,pixels.bits());
    input=pixels.mirrored(false,true).convertToFormat(QImage::Format_RGB32);
    int differences=0,referenceChanges=0;
    QRect ink,actual,reference;
    for (int y=0; y<input.height(); ++y) for (int x=0; x<input.width(); ++x) {
        const QRect pixel(x,y,1,1);
        if (input.pixel(x,y)!=previous.pixel(x,y)) actual|=pixel;
        if (expected.pixel(x,y)!=previous.pixel(x,y)) { ++referenceChanges; reference|=pixel; }
        if (input.pixel(x,y)!=expected.pixel(x,y)) { ++differences; ink|=pixel; }
    }
    qInfo()<<"RGB differences"<<differences<<"bounds"<<ink<<"actual ink"<<actual<<"reference ink"<<reference;
    // 采集器用左闭右开的矩形和全部 RGB 改变数记录真实浮雕；防止裁窗遗漏笔画。
    const QRect measured(capturedBounds[0].toInt(),capturedBounds[1].toInt(),
                         capturedBounds[2].toInt()-capturedBounds[0].toInt(),capturedBounds[3].toInt()-capturedBounds[1].toInt());
    return differences || reference.isEmpty() || reference!=measured ||
           referenceChanges!=above.value("emboss").toObject().value("differentPixels").toInt(-1) ? 1 : 0;
}
