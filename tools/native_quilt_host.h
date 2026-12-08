// 为多单元原生绘制的功能验收和连续平移计时提供同一真实 GL 宿主。
#pragma once
#include <enc/gl/chart_quilt_layer.h>
#include <QImage>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <cmath>

namespace enc::reference::quilt {
constexpr enc::GeoPoint seam{-76.575,39.222},west{-76.576,39.222},east{-76.574,39.222},north{-76.575,39.227};
constexpr double pi=3.14159265358979323846;
// 使用独立闭式墨卡托把测试点换算为帧缓冲左上原点的物理像素。
inline QPointF world(enc::GeoPoint p) {
    return {(p.lon+180.)/360.,.5-std::log(std::tan(pi/4.+p.lat*pi/360.))/(2*pi)};
}
inline enc::gl::ChartBaseView view(enc::GeoPoint center,double scale,QSize size={800,600},double dpi=96) {
    const auto c=world(center);
    return {c.x(),c.y(),40075016.68557849*std::cos(center.lat*pi/180.)*dpi/(.0254*scale),double(size.width()),double(size.height()),scale};
}
inline QPointF pixel(const enc::gl::ChartBaseView& v,enc::GeoPoint p) {
    const auto w=world(p);
    return {v.width/2+std::remainder(w.x()-v.centerX,1.)*v.worldPixels,v.height/2+(w.y()-v.centerY)*v.worldPixels};
}
inline enc::Polygon box(double lon,double lat,double dx,double dy) {
    return {{{lon-dx,lat-dy},{lon+dx,lat-dy},{lon+dx,lat+dy},{lon-dx,lat+dy},{lon-dx,lat-dy}},{}};
}
// 测试宿主只分配上下文和颜色附件，图幅选择、图面与点选均走可交付 SDK。
struct Host {
    QOpenGLContext ctx;
    QOffscreenSurface surface;
    std::unique_ptr<QOpenGLFramebufferObject> target;
    std::shared_ptr<const enc::gl::HazardSymbols> symbols;
    std::shared_ptr<const enc::gl::WreckLabelImage> label;
    std::array<int,4> clip;
    double dpi;
    enc::DepthDisplaySettings display;
    explicit Host(QSize size={800,600},double physicalDpi=96) : clip{0,0,size.width(),size.height()},dpi(physicalDpi) {
        display.showSoundings=false;
        display.textGroups.clear();
        QSurfaceFormat f;
        const bool es=QOpenGLContext::openGLModuleType()==QOpenGLContext::LibGLES;
        f.setRenderableType(es?QSurfaceFormat::OpenGLES:QSurfaceFormat::OpenGL);
        f.setVersion(3,0);
        ctx.setFormat(f);
        if (!ctx.create()) throw std::runtime_error("Cannot create hardware GL context");
        surface.setFormat(ctx.format()); surface.create();
        if (!ctx.makeCurrent(&surface)) throw std::runtime_error("Cannot make GL current");
        target=std::make_unique<QOpenGLFramebufferObject>(size);
        if (!target->isValid()) throw std::runtime_error("Cannot allocate framebuffer");
        symbols=std::make_shared<enc::gl::HazardSymbols>(
            enc::gl::HazardSymbols::load(ENC_S52_TEST_DATA_DIR,enc::ColorScheme::Day));
    }
    void attach(enc::gl::ChartQuiltLayer& q) {
        q.initialize([&](const char* n){return ctx.getProcAddress(n);},ctx.isOpenGLES());
    }
    void draw(enc::gl::ChartQuiltLayer& q,const std::shared_ptr<const enc::gl::ChartQuiltFrame>& frame) {
        auto& gl=*ctx.functions(); target->bind();
        gl.glViewport(0,0,clip[2],clip[3]); gl.glClearColor(0,0,0,0); gl.glClear(GL_COLOR_BUFFER_BIT);
        std::string error;
        if (!q.drawGraphics(frame,clip,display,enc::ColorScheme::Day,dpi,symbols,label,error)) throw std::runtime_error(error);
        q.drawText(clip);
    }
    QImage paint(enc::gl::ChartQuiltLayer& q,const std::shared_ptr<const enc::gl::ChartQuiltFrame>& frame) {
        draw(q,frame);
        auto image=target->toImage();
        if (auto error=ctx.functions()->glGetError())
            throw std::runtime_error("Native quilt framebuffer GL error "+std::to_string(error));
        return image;
    }
};
}
