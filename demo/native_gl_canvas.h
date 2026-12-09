// Qt 只提供当前上下文、屏幕和相机，海图三角形由原生 GPU 渲染器提交。
#pragma once

#include <enc/qt/native_objects.h>
#include <enc/qt/chart_overlay.h>
#include <enc/gl/chart_base_layer.h>
#include <enc/gl/chart_layer.h>
#include <QOpenGLWidget>

class QLabel;
class QOpenGLFramebufferObject;
class OverlayCanvas;

// 同一组原始要素在两种宿主后端间切换时保留控制点和相机。
class NativeGlCanvas final : public QOpenGLWidget {
public:
    NativeGlCanvas(OverlayCanvas& host, std::shared_ptr<const enc::qt::NativeObjects> objects,
                   std::shared_ptr<const enc::gl::ChartBase> base, QLabel* status, std::shared_ptr<enc::gl::ChartLayer> layer,
                   std::shared_ptr<const enc::gl::HazardSymbols> symbols, std::string cellId);
    ~NativeGlCanvas() override;
    // 宿主已在准备线程读取同版图集，切换时更新文字资源。
    void setSymbols(std::shared_ptr<const enc::gl::HazardSymbols> symbols);
    // 栅格参考路径和 GL 宿主使用相同的底色、裁剪区和已知地理标位。
    void paintReferenceBase(QPainter& painter, const enc::qt::OverlayFrame& view) const;
    void updateStatus(bool native);
    // 完整基础图层直接查询原生上一帧。专用两要素对照场景继续使用其原始参考入口。
    std::optional<std::vector<enc::qt::FeatureHit>> featuresAt(QPointF point) const;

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
    std::shared_ptr<enc::gl::ChartLayer> layer_;
    std::unique_ptr<QOpenGLFramebufferObject> graphics_;
    std::shared_ptr<const enc::gl::HazardSymbols> symbols_;
    std::shared_ptr<const enc::gl::WreckLabelImage> label_;
    std::string cellId_;
    double labelDpi_=0, labelRatio_=0;
    QLabel* status_;
    enc::gl::OverlayRenderer renderer_;
    QMetaObject::Connection destruction_;
    QString driver_, error_;
    bool uploaded_ = false, drawn_ = false;
};
