// 共享父视口的地图数据、相机与绘制顺序，OpenGL 只替换最终绘图设备。
#include "gpu_map_canvas.h"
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
    requested.setSamples(4);
    setFormat(requested);
}

void GpuMapCanvas::initializeGL()
{
    renderer_.clear();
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
    QPainter painter(this);
    if (!painter.isActive() || painter.paintEngine()->type() != QPaintEngine::OpenGL2) {
        reject(tr("Qt 未启用 OpenGL 2 绘图引擎"));
        return;
    }
    if (renderer_.isEmpty()) {
        renderer_ = driver_;
        emit map_.gpuRenderingChanged(true, renderer_);
    }
    map_.paintMap(painter);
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
