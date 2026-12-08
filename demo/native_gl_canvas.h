// Qt 只提供当前上下文、屏幕和相机，海图三角形由原生 GPU 渲染器提交。
#pragma once

#include <enc/qt/native_objects.h>
#include <enc/qt/chart_overlay.h>
#include <enc/gl/chart_base_layer.h>
#include <QOpenGLWidget>

class QLabel;
class OverlayCanvas;

// 同一组原始要素在两种宿主后端间切换时保留控制点和相机。
class NativeGlCanvas final : public QOpenGLWidget {
public:
    NativeGlCanvas(OverlayCanvas& host, std::shared_ptr<const enc::qt::NativeObjects> objects,
                   std::shared_ptr<const enc::gl::ChartBase> base, QLabel* status);
    ~NativeGlCanvas() override;
    // 栅格参考路径和 GL 宿主使用相同的底色、裁剪区和已知地理标位。
    void paintReferenceBase(QPainter& painter, const enc::qt::OverlayFrame& view) const;
    void updateStatus(bool native);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent* event) override;

private:
    // 上下文仍有效时释放资源；底层上下文已失去时只作废句柄。
    void releaseContext();
    OverlayCanvas& host_;
    std::shared_ptr<const enc::qt::NativeObjects> objects_;
    std::unique_ptr<enc::gl::ChartBaseLayer> base_;
    QLabel* status_;
    enc::gl::OverlayRenderer renderer_;
    QMetaObject::Connection destruction_;
    QString driver_, error_;
    bool uploaded_ = false, drawn_ = false;
};
