// 共享父视口的地图数据、相机与绘制顺序，OpenGL 只替换最终绘图设备。
#include "gpu_map_canvas.h"
#include "gl_chart_frame.h"
#include <enc/qt/map_view.h>

#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPaintEngine>
#include <QPainter>
#include <QTimer>

namespace enc::qt {

GpuMapCanvas::GpuMapCanvas(MapView& map) : QOpenGLWidget(&map), map_(map)
{
    setObjectName("gpuMapCanvas");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    auto requested = format();
    requested.setStencilBufferSize(8); // 海图覆盖区及孔洞需要任意裁剪路径。
    // 本窗口绘制不透明地图。RGB10_A2 可保留同版 OpenCPN 实窗的文字混合精度。
    requested.setSamples(0);
    setFormat(requested);
    setTextureFormat(GL_RGB10_A2);
}

void GpuMapCanvas::initializeGL()
{
    renderer_.clear();
    graphics_.reset();
    auto* functions = context()->functions();
    const auto* raw = functions->glGetString(GL_RENDERER);
    driver_ = raw ? QString::fromLatin1(reinterpret_cast<const char*>(raw)) : QString();
    if (driver_.isEmpty()) {
        reject(tr("无法取得 OpenGL 渲染设备名称"));
        return;
    }
    // 软件光栅器同样能创建 GL 上下文，不能把它的计时当成显卡结果。
    for (auto token : {"llvmpipe", "softpipe", "swiftshader", "software", "basic render",
                       "gdi generic", "warp", "lavapipe"}) {
        if (driver_.contains(QString::fromLatin1(token), Qt::CaseInsensitive)) {
            reject(tr("检测到软件 OpenGL 设备：%1").arg(driver_));
            return;
        }
    }
}

void GpuMapCanvas::paintGL()
{
    if (failed_)
        return;
    const auto ready = [&] {
        if (!renderer_.isEmpty()) return;
        renderer_ = driver_;
        emit map_.gpuRenderingChanged(true, renderer_);
    };
    const auto ratio = devicePixelRatioF();
    const auto extent = size() * ratio;
    const auto window = defaultFramebufferObject();
    if (!graphics_ || graphics_->size() != extent) {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        format.setInternalTextureFormat(GL_RGBA8);
        graphics_ = std::make_unique<QOpenGLFramebufferObject>(extent,format);
    }
    if (QOpenGLFramebufferObject::hasOpenGLFramebufferBlit() && graphics_->bind()) {
        ChartFrameDevice device(extent,ratio,logicalDpiX(),logicalDpiY(),physicalDpiX(),physicalDpiY());
        QPainter geometry(&device);
        if (geometry.isActive() && geometry.paintEngine()->type() == QPaintEngine::OpenGL2) {
            ready();
            const bool covered = map_.paintMap(geometry,ChartPass::Graphics);
            presentChartGraphics(*context()->extraFunctions(),*graphics_,window);
            QPainter text(this);
            if (text.isActive()) {
                map_.paintMap(text,ChartPass::Text,covered);
                return;
            }
        }
    }
    // 无法提供独立图面附件的驱动仍可在宿主窗口上完成整幅图。
    context()->functions()->glBindFramebuffer(GL_FRAMEBUFFER,window);
    QPainter painter(this);
    if (painter.isActive() && painter.paintEngine()->type() == QPaintEngine::OpenGL2) {
        ready();
        map_.paintMap(painter);
    } else reject(tr("Qt 未启用 OpenGL 2 绘图引擎"));
}

void GpuMapCanvas::resizeEvent(QResizeEvent* event)
{
    QOpenGLWidget::resizeEvent(event);
    if (!size().isEmpty() && (!isValid() || !defaultFramebufferObject()))
        reject(tr("无法创建 OpenGL 上下文或帧缓冲"));
}

void GpuMapCanvas::reject(const QString& reason)
{
    if (failed_)
        return;
    failed_ = true;
    QTimer::singleShot(0, this, [this, reason] {
        if (map_.gpuCanvas_ == this)
            map_.stopGpuRendering(reason);
    });
}
} // namespace enc::qt
