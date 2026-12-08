// 在 Qt OpenGL 帧缓冲内直接绘制地图，输入仍由父视口处理。
#pragma once

#include <QOpenGLWidget>
#include <QOpenGLFramebufferObject>
#include <memory>

namespace enc::qt {
class MapView;

// 管理实验视口的 OpenGL 生命周期并检测软件回退。
class GpuMapCanvas final : public QOpenGLWidget {
public:
    explicit GpuMapCanvas(MapView& map);
    // 硬件绘图引擎开始绘制后才返回驱动名称。
    QString renderer() const { return renderer_; }

protected:
    // 每次重建上下文时重新检查实际显卡。
    void initializeGL() override;
    // 将海图绘制操作直接交给 OpenGL 2 绘图引擎。
    void paintGL() override;
    // Qt 首次显示时在 resizeEvent 中创建上下文；若创建失败，接下来不会进入 paintGL。
    void resizeEvent(QResizeEvent* event) override;

private:
    // 等绘图调用返回再切回普通 QWidget，避免在 Qt 的绘图栈中拆除视口。
    void reject(const QString& reason);

    MapView& map_;
    QString driver_;
    QString renderer_;
    std::unique_ptr<QOpenGLFramebufferObject> graphics_; // 尺寸或上下文变化时重建图面附件。
    bool failed_ = false;
};
} // namespace enc::qt
