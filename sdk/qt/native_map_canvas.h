// Qt 只托管控件与当前 GL 上下文，海图数据和提交由 ChartQuiltLayer 负责。
#pragma once

#include <enc/gl/chart_quilt_layer.h>
#include <QMetaObject>
#include <QOpenGLWidget>
#include <QStringList>
#include <memory>
#include <optional>

class QOpenGLFramebufferObject;

namespace enc::qt {

class MapView;

// 日常 PC 地图的原生 GL 宿主。可见帧由后台准备，切换目录时在原 GL 上下文中释放资源。
class NativeMapCanvas final : public QOpenGLWidget {
public:
    explicit NativeMapCanvas(MapView& map);
    ~NativeMapCanvas() override;
    void setFrame(std::shared_ptr<gl::ChartQuiltLayer>,std::shared_ptr<const gl::ChartQuiltFrame>);
    void clearFrame();
    const gl::ChartQuiltFrame* currentFrame() const;
    std::vector<gl::QuiltFeature> featuresAt(QPointF logical) const;
    QString renderer() const { return driver_; }

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent*) override;

private:
    void releaseContext();
    void releaseLayer();
    void report(bool ready,const QString& reason={},const QStringList& cells={},bool preview=false);
    bool drawCoverage(const gl::ChartBaseView& view,const std::array<int,4>& clip);
    void rememberChart(const gl::ChartBaseView& view,const QSize& extent,GLuint window);
    bool drawPreview(const gl::ChartBaseView& view,GLuint window);
    bool initializeOverlay(std::unique_ptr<gl::OverlayRenderer>& overlay,std::string& failure);
    bool drawOverzoom(const std::array<int,4>& clip,std::string& failure);
    void clearTarget(const std::array<std::uint8_t,3>& rgb);

    MapView& map_;
    std::shared_ptr<gl::ChartQuiltLayer> layer_;
    std::shared_ptr<const gl::ChartQuiltFrame> frame_;
    std::unique_ptr<QOpenGLFramebufferObject> graphics_;
    std::unique_ptr<QOpenGLFramebufferObject> preview_;
    std::optional<gl::ChartBaseView> previewView_;
    DepthDisplaySettings previewSettings_;
    std::unique_ptr<gl::OverlayRenderer> coverage_,overzoom_;
    qint64 overzoomImageKey_=0;
    std::shared_ptr<const gl::HazardSymbols> symbols_;
    ColorScheme scheme_=ColorScheme::Day;
    QMetaObject::Connection destruction_;
    QString driver_;
    QString contextError_;
    bool initialized_=false;
    bool drawn_=false;
};

} // namespace enc::qt
