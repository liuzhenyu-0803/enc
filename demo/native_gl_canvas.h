// Qt 只提供当前上下文、屏幕和相机，海图三角形由原生 GPU 渲染器提交。
#pragma once

#include <enc/gl/chart_quilt_layer.h>
#include <enc/qt/chart_overlay.h>
#include <enc/gl/chart_base_layer.h>
#include <enc/gl/chart_layer.h>
#include <QOpenGLWidget>

class QLabel;
class QOpenGLFramebufferObject;
class OverlayCanvas;

// 同一宿主将单幅或拼图的图形和文字提交到当前帧缓冲。
class NativeGlCanvas final : public QOpenGLWidget {
public:
    NativeGlCanvas(OverlayCanvas& host, std::shared_ptr<const enc::gl::ChartBase> base, QLabel* status, std::shared_ptr<enc::gl::ChartLayer> layer,
                   std::shared_ptr<const enc::gl::HazardSymbols> symbols, std::string cellId);
    ~NativeGlCanvas() override;
    // 宿主已在准备线程读取同版图集，切换时更新文字资源。
    void setSymbols(std::shared_ptr<const enc::gl::HazardSymbols> symbols);
    // 只查询已提交到当前窗口的原生帧。
    std::vector<enc::qt::FeatureHit> featuresAt(QPointF point) const;

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent* event) override;

private:
    // 上下文仍有效时释放资源；底层上下文已失去时只作废句柄。
    void releaseContext();
    void updateStatus();
    OverlayCanvas& host_;
    std::shared_ptr<enc::gl::ChartQuiltLayer> quilt_;
    std::unique_ptr<enc::gl::ChartBaseLayer> base_;
    std::shared_ptr<enc::gl::ChartLayer> layer_;
    std::unique_ptr<QOpenGLFramebufferObject> graphics_;
    std::shared_ptr<const enc::gl::HazardSymbols> symbols_;
    std::shared_ptr<const enc::gl::WreckLabelImage> label_;
    std::string cellId_;
    double labelDpi_=0, labelRatio_=0;
    QLabel* status_;
    enc::gl::ChartBaseView lastDrawn_{};
    QMetaObject::Connection destruction_;
    QString driver_, error_;
    bool uploaded_ = false, drawn_ = false;
};
