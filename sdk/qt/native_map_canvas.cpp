// 与固定版 OpenCPN 一样先提交 RGBA8 海图图面，再在窗口附件叠加注记。
#include "native_map_canvas.h"
#include "gl_chart_frame.h"
#include "coverage_portrayal.h"
#include "portrayal_profile.h"
#include <enc/chart_palette.h>
#include <enc/qt/map_view.h>
#include <enc/qt/native_resources.h>
#include <enc/qt/native_sounding_font.h>

#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QScreen>
#include <QScopedValueRollback>
#include <QVariant>
#include <cmath>

namespace enc::qt {

NativeMapCanvas::NativeMapCanvas(MapView& map) : QOpenGLWidget(&map), map_(map)
{
    setObjectName("nativeChartCanvas");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    auto requested=format();
    requested.setVersion(3,0);
    requested.setStencilBufferSize(8);
    requested.setSamples(0);
    setFormat(requested);
    setTextureFormat(GL_RGB10_A2);
    setProperty("nativeReady",false);
    setProperty("nativeError",QString());
    setProperty("nativeCells",QStringList());
}

NativeMapCanvas::~NativeMapCanvas()
{
    releaseContext();
}

// 对外发布确实提交成功的画面状态，过期相机和失败附件均不显示旧点选数据。
void NativeMapCanvas::report(bool ready,const QString& reason,const QStringList& cells)
{
    const bool changed=drawn_!=ready || property("nativeError").toString()!=reason;
    drawn_=ready;
    setProperty("nativeReady",ready);
    setProperty("nativeError",reason);
    setProperty("nativeCells",cells);
    if (changed) emit map_.gpuRenderingChanged(ready,ready ? driver_ : reason);
}

void NativeMapCanvas::setFrame(std::shared_ptr<gl::ChartQuiltLayer> layer,std::shared_ptr<const gl::ChartQuiltFrame> frame)
{
    if (layer!=layer_) {
        releaseLayer();
        layer_=std::move(layer);
    }
    frame_=std::move(frame);
    report(false,contextError_);
    update();
}

void NativeMapCanvas::clearFrame()
{
    frame_.reset();
    report(false,contextError_);
    update();
}

// 使用已实际绘制的物理像素世界相机。相机变化和附件失败期间不拾取旧帧。
const gl::ChartQuiltFrame* NativeMapCanvas::currentFrame() const
{
    return drawn_ && frame_ && frame_->matchesView(map_.nativeView()) ? frame_.get() : nullptr;
}

std::vector<gl::QuiltFeature> NativeMapCanvas::featuresAt(QPointF logical) const
{
    const auto ratio=devicePixelRatioF();
    return currentFrame() && rect().contains(logical.toPoint()) ?
        layer_->featuresAt(logical.x()*ratio,logical.y()*ratio) : std::vector<gl::QuiltFeature>{};
}

void NativeMapCanvas::initializeGL()
{
    contextError_.clear();
    auto* ctx=context();
    const auto* name=ctx->functions()->glGetString(GL_RENDERER);
    driver_=QString::fromLatin1(reinterpret_cast<const char*>(name));
    if (driver_.isEmpty()) contextError_=tr("无法取得 OpenGL 渲染设备");
    destruction_=connect(ctx,&QOpenGLContext::aboutToBeDestroyed,this,&NativeMapCanvas::releaseContext,Qt::DirectConnection);
}

void NativeMapCanvas::resizeEvent(QResizeEvent* event)
{
    QOpenGLWidget::resizeEvent(event);
    if (!size().isEmpty() && (!isValid() || !defaultFramebufferObject())) {
        contextError_=tr("无法创建 OpenGL 上下文或帧缓冲");
        report(false,contextError_);
    }
}

void NativeMapCanvas::releaseLayer()
{
    if (!layer_ || !initialized_) return;
    if (context() && context()->isValid()) makeCurrent();
    if (context() && QOpenGLContext::currentContext()==context()) {
        layer_->release();
        doneCurrent();
    } else layer_->contextLost();
    initialized_=false;
}

void NativeMapCanvas::releaseContext()
{
    disconnect(destruction_);
    releaseLayer();
    if (context() && context()->isValid()) makeCurrent();
    for (auto* overlay:{&coverage_,&overzoom_}) {
        if (!*overlay) continue;
        if (context() && QOpenGLContext::currentContext()==context()) (*overlay)->release();
        else (*overlay)->contextLost();
        overlay->reset();
    }
    overzoomImageKey_=0;
    graphics_.reset();
    if (context() && QOpenGLContext::currentContext()==context()) doneCurrent();
    drawn_=false;
    driver_.clear();
}

void NativeMapCanvas::clearTarget(const std::array<std::uint8_t,3>& rgb)
{
    auto& gl=*context()->functions();
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    gl.glClearColor(rgb[0]/255.f,rgb[1]/255.f,rgb[2]/255.f,1);
    gl.glClear(GL_COLOR_BUFFER_BIT);
}

// 目录边界也用 GL 提交，在关闭详图或等待新视口时仍可看见覆盖位置。
bool NativeMapCanvas::drawCoverage(const gl::ChartBaseView& view,const std::array<int,4>& clip)
{
    if (!map_.quilt_ || view.width<=0 || view.height<=0) return false;
    const auto bounds=map_.viewport().bounds;
    const auto scheme=map_.colorScheme();
    const double ratio=devicePixelRatioF();
    std::vector<gl::Vertex> vertices;
    const auto& quilt=*map_.quilt_;
    for (const auto index:quilt.overviewOrder()) {
        const auto& path=quilt.paths()[index];
        const auto box=path.boundingRect();
        if (box.isEmpty() || box.bottom()<bounds.top() || box.top()>bounds.bottom()) continue;
        const int first=int(std::ceil((bounds.left()-box.right())/360));
        const int last=int(std::floor((bounds.right()-box.left())/360));
        if (first>last) continue;
        const bool selected=index==map_.selected_;
        const auto rgb=scheme==ColorScheme::Day
            ? (selected ? std::array<std::uint8_t,3>{157,82,12} : std::array<std::uint8_t,3>{38,100,120})
            : colorRgb(scheme,selected ? ChartColor::UINFO : ChartColor::UINFB);
        const auto append=[&](QPointF p) {
            vertices.push_back({float(p.x()),float(p.y()),0,0,rgb[0]/255.f,rgb[1]/255.f,rgb[2]/255.f,1});
        };
        const auto halfWidth=(selected ? 1.2 : .625)*ratio;
        for (const auto& ring:path.toSubpathPolygons()) {
            for (int copy=first;copy<=last;++copy) {
                const auto projected=[&](QPointF point) {
                    return QPointF((.5+point.x()/360+copy-view.centerX)*view.worldPixels,
                                   (.5+point.y()/360-view.centerY)*view.worldPixels);
                };
                for (int i=1;i<ring.size();++i) {
                    const auto a=projected(ring[i-1]),b=projected(ring[i]);
                    const auto d=b-a;
                    const auto length=std::hypot(d.x(),d.y());
                    if (length<=0) continue;
                    const auto n=QPointF(-d.y(),d.x())*(halfWidth/length);
                    append(a+n); append(a-n); append(b+n);
                    append(b+n); append(a-n); append(b-n);
                }
            }
        }
    }
    if (vertices.empty()) return false;
    std::string failure;
    if (!initializeOverlay(coverage_,failure) || !coverage_->upload(vertices,failure)) return false;
    gl::Frame frame;
    frame.localToClip={float(2/view.width),0,0,0, 0,float(-2/view.height),0,0, 0,0,1,0, 0,0,0,1};
    frame.scissor=clip;
    coverage_->draw(frame);
    return true;
}

// 宿主画布边界和提示图层共用着色器接口，各自持有网格及纹理。
bool NativeMapCanvas::initializeOverlay(std::unique_ptr<gl::OverlayRenderer>& overlay,std::string& failure)
{
    if (overlay) return true;
    auto renderer=std::make_unique<gl::OverlayRenderer>();
    auto* ctx=context();
    if (!renderer->initialize([ctx](const char* key){return ctx->getProcAddress(key);},ctx->isOpenGLES(),failure))
        return false;
    overlay=std::move(renderer);
    return true;
}

// 在窗口颜色附件叠加原版过比例浮雕，避免 Qt 的画布着色器改写 GL 状态。
bool NativeMapCanvas::drawOverzoom(const std::array<int,4>& clip,std::string& failure)
{
    const auto image=CoveragePortrayal::overzoomImage(logicalDpiY()*devicePixelRatioF(),map_.colorScheme());
    if (image.isNull()) return true;
    if (!initializeOverlay(overzoom_,failure)) return false;
    if (overzoomImageKey_!=image.cacheKey()) {
        const auto rgba=image.convertToFormat(QImage::Format_RGBA8888);
        const auto count=rgba.width()*rgba.height()*4;
        const auto* begin=rgba.constBits();
        const gl::SymbolAtlas atlas{rgba.width(),rgba.height(),{begin,begin+count},false,true};
        constexpr float left=4;
        const float right=left+rgba.width(),bottom=float(rgba.height());
        const gl::Vertex a{left,0,0,0,1,1,1,1,0,0},b{right,0,0,0,1,1,1,1,1,0};
        const gl::Vertex c{left,bottom,0,0,1,1,1,1,0,1},d{right,bottom,0,0,1,1,1,1,1,1};
        if (!overzoom_->upload({a,b,c,c,b,d},failure,atlas)) return false;
        overzoomImageKey_=image.cacheKey();
    }
    gl::Frame frame;
    frame.localToClip={2.f/clip[2],0,0,0, 0,-2.f/clip[3],0,0, 0,0,1,0, -1,1,0,1};
    frame.scissor=clip;
    overzoom_->draw(frame);
    return true;
}

void NativeMapCanvas::paintGL()
{
    const auto view=map_.nativeView();
    const auto window=defaultFramebufferObject();
    auto& gl=*context()->functions();
    const QSize extent(int(view.width),int(view.height));
    const std::array<int,4> clip{0,0,extent.width(),extent.height()};
    gl.glBindFramebuffer(GL_FRAMEBUFFER,window);
    gl.glViewport(0,0,clip[2],clip[3]);
    const auto scheme=map_.colorScheme();
    const auto background=colorRgb(scheme,ChartColor::NODTA);
    clearTarget(background);
    if (!contextError_.isEmpty()) {
        report(false,contextError_);
        return;
    }
    if (profile::frame) profile::frame->paintStart=profile::Clock::now();
    if (!frame_ || !frame_->matchesView(view)) {
        const bool coverage=drawCoverage(view,clip);
        report(false);
        map_.nativeFramePainted(coverage);
        return;
    }
    if (frame_->visibleCells().empty()) {
        const bool coverage=!frame_->errors().empty() && drawCoverage(view,clip);
        report(false);
        map_.nativeFramePainted(coverage);
        return;
    }
    try {
        if (!initialized_) {
            const bool es=context()->isOpenGLES();
            layer_->initialize([ctx=context()](const char* key){return ctx->getProcAddress(key);},es);
            layer_->setTextRasterizer(nativeChartText);
            layer_->setSoundingFontProvider(nativeSoundingFont);
            initialized_=true;
        }
        if (!symbols_ || scheme!=scheme_) {
            symbols_=std::make_shared<gl::HazardSymbols>(gl::HazardSymbols::load(portrayalDataDirectory(),scheme));
            scheme_=scheme;
        }
        if (!graphics_ || graphics_->size()!=extent) {
            QOpenGLFramebufferObjectFormat format;
            format.setInternalTextureFormat(GL_RGBA8);
            format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
            graphics_=std::make_unique<QOpenGLFramebufferObject>(extent,format);
        }
        if (!graphics_->isValid() || !graphics_->bind()) {
            gl.glBindFramebuffer(GL_FRAMEBUFFER,window);
            report(false,tr("无法创建海图帧缓冲"));
            return;
        }
        clearTarget(background);
        const auto ratio=devicePixelRatioF();
        double dpi=logicalDpiX()*ratio;
        auto settings=map_.depthDisplaySettings();
        if (const auto* monitor=screen(); monitor && monitor->physicalSize().width()>0) {
            if (settings.displayWidthMm<=0) settings.displayWidthMm=monitor->physicalSize().width();
            if (settings.displayPixelsPerMm<=0)
                settings.displayPixelsPerMm=monitor->geometry().width()*monitor->devicePixelRatio()/settings.displayWidthMm;
        }
        const auto label=nativeWreckLabel(logicalDpiX(),ratio,scheme);
        std::string failure;
        const auto submit=[&] {
            if (!layer_->drawGraphics(frame_,clip,settings,scheme,dpi,symbols_,label,failure)) return false;
            presentChartGraphics(*context()->extraFunctions(),*graphics_,window);
            layer_->drawText(clip);
            return true;
        };
        bool submitted=false;
        if (auto* timing=profile::frame) {
            const auto start=profile::Clock::now();
            const QScopedValueRollback<gl::profile::Totals*> trace(gl::profile::active,&timing->nativeStages);
            submitted=submit();
            timing->drawMs=profile::milliseconds(start);
        } else submitted=submit();
        if (!submitted) {
            gl.glBindFramebuffer(GL_FRAMEBUFFER,window);
            report(false,QString::fromStdString(failure));
            return;
        }
        if (frame_->overzoom() && !drawOverzoom(clip,failure)) {
            clearTarget(background);
            report(false,QString::fromStdString(failure));
            return;
        }
        const auto error=gl.glGetError();
        if (error!=GL_NO_ERROR) {
            clearTarget(background);
            report(false,tr("海图 OpenGL 提交失败（%1）").arg(error));
            return;
        }
        QStringList cells;
        for (const auto& cell:frame_->visibleCells()) cells.append(QString::fromStdString(cell));
        report(true,{},cells);
        map_.nativeFramePainted(true);
    } catch (const std::exception& error) {
        gl.glBindFramebuffer(GL_FRAMEBUFFER,window);
        clearTarget(background);
        report(false,QString::fromUtf8(error.what()));
    }
}

} // namespace enc::qt
