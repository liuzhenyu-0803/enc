// 将宿主相机变换到当前帧缓冲，保留双精度世界原点，只把局部变换送给着色器。
#include "native_gl_canvas.h"
#include "../sdk/qt/gl_chart_frame.h"
#include "overlay_canvas.h"
#include <enc/qt/native_resources.h>
#include <enc/qt/native_sounding_font.h>

#include <QLabel>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QResizeEvent>
#include <QScreen>
#include <QVariant>
#include <cmath>

namespace {

// 选择离当前相机最近的世界副本。底图标位与海图源几何分别投影。
QPointF nearestCopy(QPointF point, const enc::qt::OverlayFrame& view)
{
    const auto center = view.worldToScreen.inverted().map(view.screenRect.center());
    point.rx() += std::round(center.x() - point.x());
    return point;
}

// 宿主底图只由矩形组成，便于用两种绘图表面得到相同的底色和像素标记。
template<class Fill>
void drawBase(QRect canvas, const enc::qt::OverlayFrame& view, QPointF anchor, Fill fill)
{
    const QRect plot = view.screenRect.toRect();
    fill(canvas, QColor("#dce6e2"));
    fill(plot, QColor("#f4f6ef"));
    const auto pixel = view.worldToScreen.map(nearestCopy(anchor, view));
    const QColor mark("#ad2949");
    if (pixel.x() >= plot.left() && pixel.x() <= plot.right()) {
        const int x = qRound(pixel.x());
        fill(QRect(x, plot.top() - 7, 2, 7), mark);
        fill(QRect(x, plot.bottom() + 1, 2, 7), mark);
    }
    if (pixel.y() >= plot.top() && pixel.y() <= plot.bottom()) {
        const int y = qRound(pixel.y());
        fill(QRect(plot.left() - 7, y, 7, 2), mark);
        fill(QRect(plot.right() + 1, y, 7, 2), mark);
    }
    if (view.screenRect.contains(pixel)) {
        const QPoint p = pixel.toPoint();
        fill(QRect(p.x() - 9, p.y(), 19, 1).intersected(plot), mark);
        fill(QRect(p.x(), p.y() - 9, 1, 19).intersected(plot), mark);
    }
}

// 对左右/上下两个边界分别取整，避免非整数 DPR 下相邻矩形间产生缝隙。
std::array<int, 4> framebufferRect(const QRect& rect, double dpr, int physicalHeight)
{
    const int left = qRound(rect.x() * dpr), right = qRound((rect.x() + rect.width()) * dpr);
    const int top = qRound(rect.y() * dpr), bottom = qRound((rect.y() + rect.height()) * dpr);
    return {left, physicalHeight - bottom, right - left, bottom - top};
}
}

// 鼠标事件由父画布统一处理；此控件只管理上下文生命周期和当前帧呈现。
NativeGlCanvas::NativeGlCanvas(OverlayCanvas& host, std::shared_ptr<const enc::qt::NativeObjects> objects,
                               std::shared_ptr<const enc::gl::ChartBase> base, QLabel* status, std::shared_ptr<enc::gl::ChartLayer> layer,
                               std::shared_ptr<const enc::gl::HazardSymbols> symbols, std::string cellId)
    : QOpenGLWidget(&host), host_(host), objects_(std::move(objects)), layer_(std::move(layer)),
      symbols_(std::move(symbols)), cellId_(std::move(cellId)), status_(status)
{
    if (layer_) {
        layer_->setTextRasterizer(enc::qt::nativeChartText);
        layer_->setSoundingFontProvider(enc::qt::nativeSoundingFont);
    }
    if (base) base_ = std::make_unique<enc::gl::ChartBaseLayer>(std::move(base));
    setObjectName("nativeGlCanvas");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    auto requested = format();
    if (QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES) {
        requested.setRenderableType(QSurfaceFormat::OpenGLES);
        requested.setVersion(3, 0);
    } else {
        requested.setRenderableType(QSurfaceFormat::OpenGL);
        requested.setVersion(3, 3);
    }
    requested.setSamples(layer_ ? 0 : 4);
    setFormat(requested);
    if (layer_) setTextureFormat(GL_RGB10_A2);
    updateStatus(true);
}

void NativeGlCanvas::setSymbols(std::shared_ptr<const enc::gl::HazardSymbols> symbols)
{
    symbols_=std::move(symbols);
    label_.reset();
    update();
}

NativeGlCanvas::~NativeGlCanvas()
{
    releaseContext();
}

std::optional<std::vector<enc::qt::FeatureHit>> NativeGlCanvas::featuresAt(QPointF point) const
{
    if ((!base_ && !layer_) || !isVisible()) return std::nullopt;
    std::vector<enc::qt::FeatureHit> hits;
    if (drawn_ && host_.layerVisible_) {
        const auto physical = point * devicePixelRatioF();
        auto rows = layer_ ? layer_->featuresAt(physical.x(),physical.y()) : base_->featuresAt(physical.x(),physical.y());
        for (auto& info : rows)
            hits.push_back({std::move(info),{},layer_ ? cellId_ : base_->cellId()});
    }
    return hits;
}

// 每次创建上下文都重新编译着色器并上传一次不可变网格。
void NativeGlCanvas::initializeGL()
{
    auto* ctx = context();
    drawn_ = false;
    error_.clear();
    auto* gl = ctx->functions();
    driver_ = QString::fromLatin1(reinterpret_cast<const char*>(gl->glGetString(GL_RENDERER)));
    destruction_ = connect(ctx, &QOpenGLContext::aboutToBeDestroyed, this,
                           &NativeGlCanvas::releaseContext, Qt::DirectConnection);
    std::string reason;
    const auto resolve = [ctx](const char* name) { return ctx->getProcAddress(name); };
    uploaded_ = layer_ ? layer_->initialize(resolve,ctx->isOpenGLES(),reason) : base_ ? base_->initialize(resolve,ctx->isOpenGLES(),reason)
                      : renderer_.initialize(resolve,ctx->isOpenGLES(),reason) &&
                        renderer_.upload(objects_->vertices,reason,objects_->atlas);
    if (!uploaded_)
        error_ = QString::fromStdString(reason);
    updateStatus(true);
}

// QOpenGLWidget 在无法创建上下文时不会进入 initializeGL，仍向窗口显示失败原因。
void NativeGlCanvas::resizeEvent(QResizeEvent* event)
{
    QOpenGLWidget::resizeEvent(event);
    if (!size().isEmpty() && (!isValid() || !defaultFramebufferObject())) {
        error_ = tr("无法创建 OpenGL 上下文或帧缓冲");
        updateStatus(true);
    }
}

void NativeGlCanvas::releaseContext()
{
    disconnect(destruction_);
    if (context() && context()->isValid())
        makeCurrent();
    if (context() && QOpenGLContext::currentContext() == context()) {
        graphics_.reset();
        if (layer_) layer_->release();
        else if (base_) base_->release();
        else renderer_.release();
        doneCurrent();
    } else {
        graphics_.reset();
        if (layer_) layer_->contextLost();
        else if (base_) base_->contextLost();
        else renderer_.contextLost();
    }
    uploaded_ = drawn_ = false;
}

// 参考画布独立用 QPainter 填充同一组宿主矩形。
void NativeGlCanvas::paintReferenceBase(QPainter& painter, const enc::qt::OverlayFrame& view) const
{
    drawBase(host_.rect(), view, host_.basemap_.initialCenter(),
             [&painter](const QRect& rect, QColor color) { painter.fillRect(rect, color); });
}

// 先以设备像素清底和画标位，再把绑定好的宿主 FBO 留给 SDK 绘制真实面与符号。
void NativeGlCanvas::paintGL()
{
    const auto view = host_.frame();
    const double dpr = devicePixelRatioF();
    const int physicalHeight = qRound(height() * dpr);
    auto* gl = context()->functions();
    const QSize extent(qRound(width()*dpr),physicalHeight);
    const auto window=defaultFramebufferObject();
    if (layer_ && uploaded_ && host_.layerVisible_) {
        // 固定版先缓存 RGBA8 图面，再将文字直接叠到宿主窗口的颜色附件。
        if (!graphics_ || graphics_->size()!=extent) {
            QOpenGLFramebufferObjectFormat format;
            format.setInternalTextureFormat(GL_RGBA8);
            format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
            graphics_=std::make_unique<QOpenGLFramebufferObject>(extent,format);
        }
        if (!graphics_->isValid() || !graphics_->bind()) {
            gl->glBindFramebuffer(GL_FRAMEBUFFER,window);
            drawn_=false;
            error_=tr("无法创建海图帧缓冲");
            updateStatus(true);
            return;
        }
    }
    gl->glViewport(0, 0, extent.width(), extent.height());
    gl->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl->glEnable(GL_SCISSOR_TEST);
    drawBase(rect(), view, host_.basemap_.initialCenter(), [&](const QRect& rect, const QColor& color) {
        const auto box = framebufferRect(rect, dpr, physicalHeight);
        gl->glScissor(box[0], box[1], box[2], box[3]);
        gl->glClearColor(float(color.redF()), float(color.greenF()), float(color.blueF()), 1.f);
        gl->glClear(GL_COLOR_BUFFER_BIT);
    });
    gl->glDisable(GL_SCISSOR_TEST);
    if (!uploaded_ || !host_.layerVisible_)
        return;
    const auto& camera = view.worldToScreen;
    if (base_ || layer_) {
        const auto center = camera.inverted().map(QPointF(width()*.5,height()*.5));
        const enc::gl::ChartBaseView physical{center.x(),center.y(),camera.m11()*dpr,
            double(qRound(width()*dpr)),double(physicalHeight),view.scaleDenominator};
        std::string error;
        auto settings = host_.settings_;
        const auto* monitor = screen();
        if (monitor && monitor->physicalSize().width()>0) {
            settings.displayWidthMm = monitor->physicalSize().width();
            settings.displayPixelsPerMm = monitor->geometry().width()*monitor->devicePixelRatio()/settings.displayWidthMm;
        }
        const auto clip=framebufferRect(view.screenRect.toRect(),dpr,physicalHeight);
        bool ready=false;
        if (layer_) {
            if (!label_ || labelDpi_!=logicalDpiX() || labelRatio_!=dpr) {
                labelDpi_=logicalDpiX();
                labelRatio_=dpr;
                label_=enc::qt::nativeWreckLabel(labelDpi_,dpr,host_.scheme_);
            }
            ready=layer_->drawGraphics(physical,clip,settings,host_.scheme_,labelDpi_*dpr,symbols_,label_,error);
            enc::qt::presentChartGraphics(*context()->extraFunctions(),*graphics_,window);
            if (ready) layer_->drawText(clip);
        } else {
            ready=base_->draw(physical,clip,settings,host_.scheme_,error);
        }
        const auto detail = QString::fromStdString(error);
        if (drawn_ != ready || error_ != detail) {
            drawn_ = ready;
            error_ = detail;
            updateStatus(true);
        }
        return;
    }
    const auto origin = camera.map(nearestCopy(objects_->origin, view));
    const double xToClip = 2. / width(), yToClip = -2. / height();
    enc::gl::Frame frame;
    frame.localToClip = {float(camera.m11() * xToClip), 0, 0, 0, 0, float(camera.m22() * yToClip), 0, 0,
                         0, 0, 1, 0, float(origin.x() * xToClip - 1), float(origin.y() * yToClip + 1), 0, 1};
    const double dpiScale = logicalDpiX() / 96.;
    frame.symbolToClip = {float(xToClip * dpiScale), float(yToClip * dpiScale)};
    frame.scissor = framebufferRect(view.screenRect.toRect(), dpr, physicalHeight);
    if (objects_->areaPeriod.allows(objects_->display.visibility))
        renderer_.draw(frame,objects_->areaVertexCount);
    const auto scale=objects_->wreckScale(view.scaleDenominator);
    if (scale>0 && objects_->areaVertexCount<objects_->vertices.size()) {
        auto marks=frame;
        for (auto& unit:marks.symbolToClip) unit*=float(scale);
        if (scale==1 || !objects_->labelCount)
            renderer_.drawRange(marks,objects_->areaVertexCount,objects_->vertices.size()-objects_->areaVertexCount);
        else {
            renderer_.drawRange(marks,objects_->areaVertexCount,objects_->labelFirst-objects_->areaVertexCount);
            renderer_.drawRange(frame,objects_->labelFirst,objects_->labelCount);
            const auto rest=objects_->labelFirst+objects_->labelCount;
            renderer_.drawRange(marks,rest,objects_->vertices.size()-rest);
        }
    }
    if (!drawn_) {
        drawn_ = true;
        updateStatus(true);
    }
}

// 显示实际 GL 设备和失败信息，清晰区分与 Qt 参考路径的切换。
void NativeGlCanvas::updateStatus(bool native)
{
    status_->setProperty("renderer", driver_);
    status_->setProperty("ready", native ? drawn_ && error_.isEmpty() : true);
    status_->setProperty("error", error_);
    if (!native)
        status_->setText(tr("QPainter 栅格对照"));
    else if (!error_.isEmpty())
        status_->setText(tr("原生 OpenGL 绘制失败：%1").arg(error_));
    else if (!drawn_)
        status_->setText(tr("正在准备原生 OpenGL…"));
    else {
        const auto actual = context()->format();
        status_->setText(tr("%1 %2.%3 · %4").arg(context()->isOpenGLES() ? tr("OpenGL ES") : tr("OpenGL"))
                         .arg(actual.majorVersion()).arg(actual.minorVersion()).arg(driver_));
    }
    status_->setToolTip(status_->text());
}
