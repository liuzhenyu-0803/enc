// Qt 海图视口，根据单元的有效覆盖多边形绘制并处理鼠标和触屏操作。
#pragma once

#include <enc/qt/chart_quilt.h>
#include <enc/qt/chart_pass.h>
#include <enc/qt/feature_hit.h>
#include <enc/color_scheme.h>
#include <enc/depth_display.h>
#include <QWidget>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

class QTouchEvent;

namespace enc {
struct Catalog;
struct DayChart;
struct GeoPoint;
namespace gl { struct ChartBaseView; class ChartQuiltLayer; class ChartQuiltFrame; }
}

namespace enc::qt {

class DayPortrayal;
class CoveragePortrayal;
class GpuMapCanvas;
class NativeMapCanvas;

// 显示 S-57 单元覆盖范围，绘制和点击查询共用同一份有效几何。
class MapView final : public QWidget {
    Q_OBJECT
public:
    // 创建地图视口。
    explicit MapView(QWidget* parent = nullptr);
    // 释放单元绘图缓存。
    ~MapView() override;
    // 展示一个单元的详图；传入空指针可返回覆盖概览。控件不保留外部指针。
    void setDayChart(int cellIndex, const enc::DayChart* chart);
    // 重建覆盖路径；刷新目录时可保留用户手动平移、缩放后的视野。
    void setCatalog(const enc::Catalog* catalog, bool keepManualView = false);
    // 直接显示后台已经建立的覆盖索引，并清除旧目录的所有海图图层。
    void setQuiltCatalog(std::shared_ptr<const ChartQuilt> quilt, bool keepManualView = false);
    // 返回实际地图控件对应的世界矩形和中心纬度的水平显示比例尺。
    QuiltViewport viewport() const;
    // 以经纬度定位中心，按中心纬度设置水平显示比例尺分母；超出缩放范围时取可显示的边界。
    void setView(const GeoPoint& center, double scaleDenominator);
    // 原子替换整幅拼图，按每个单元分得的有效范围显示和点选。
    void setQuiltFrame(std::vector<QuiltLayer> layers, int referenceScale = 0);
    // 关闭自动详图绘制，回到可点选的静态覆盖概览。
    void clearQuiltFrame();
    // 设置此视口的配色；复用已发布的几何，后续异步到达的帧也采用当前色表。
    void setColorScheme(ColorScheme scheme);
    // 返回当前视口的色表，默认为日间。
    ColorScheme colorScheme() const { return scheme_; }
    // 更新水深显示参数，复用各单元已解码的几何与测深点。
    void setDepthDisplaySettings(const DepthDisplaySettings& settings);
    // 返回当前用于绘制的深度设置。
    const DepthDisplaySettings& depthDisplaySettings() const { return depthSettings_; }
    // 给出当前帧中各单元的实际安全等深线；空值表示该单元没有足够深的线。
    std::vector<std::pair<int, std::optional<double>>> frameSafetyContours() const;
    // 以控件逻辑像素查询实际画面；同处多要素按图上从上到下的顺序返回。
    std::vector<FeatureHit> featuresAt(const QPointF& screen) const;
    // 更新图幅的选中状态，保留中心和缩放。传入负数清除选择。
    void setSelectedCell(int index);
    // 定位并高亮所选单元；刷新时可原位恢复高亮，传入负数只清除选择。
    void focusCell(int index, bool keepManualView = false);
    // 调整中心和缩放以展示目录的整体范围。
    void fitAll();
    // 允许单指拖动、双指捏合及通过轻触或长按查询海图。
    void enableTabletInteraction();
    // 用与滚轮相同的档位绕视口中心缩放。
    void zoomBySteps(int steps);
    // 切换同一视口的绘图设备，保留相机、已加载的单元和点选状态。
    void setGpuRenderingEnabled(bool enabled);
    // 日常 Demo 用同一窗口承载原生 GL，海图相机采用北向墨卡托。
    void enableNativeRendering();
    gl::ChartBaseView nativeView() const;
    QString nativeRenderError() const;
    // 参考场景可传入原版物理相机和屏幕密度。普通交互按视口和当前显示器计算。
    void setNativeViewPixels(GeoPoint center,double worldPixels,double scaleDenominator,double pixelsPerMm=0);
    void setNativeFrame(std::shared_ptr<gl::ChartQuiltLayer>,std::shared_ptr<const gl::ChartQuiltFrame>);
    // 在独立 PC 海图上选择项目的附加尺度辅助显示。
    void setScaleGuidesEnabled(bool enabled);
    // 首帧使用硬件 OpenGL 引擎后返回 true。
    bool gpuRenderingEnabled() const;
    // 返回当前硬件渲染器名称；普通 QWidget 绘图时返回空字符串。
    QString gpuRenderer() const;

signals:
    // 返回点选单元的目录下标，空白区域返回 -1。
    void cellPicked(int index);
    // 鼠标点击、轻触和长按都报告逻辑像素；拖动不会触发查询。
    void mapClicked(QPointF screen);
    // 目录设置后，首个带覆盖几何的绘制事件完成。
    void coverageFramePainted();
    // 视野中心、缩放或控件大小变化后请求一帧新规划。
    void viewportChanged();
    // 已发布的单元或深度设置发生变化，宿主可重新读取各单元的选线结果。
    void depthDisplayChanged();
    // GPU 生效时提供设备名称；失败切回普通绘制时提供原因。
    void gpuRenderingChanged(bool enabled, QString detail);
    // 场景指令已提交给当前绘图设备；GPU 完成时间需另外同步测量。
    void chartFramePainted();

protected:
    // 仅启用触屏时接管触摸事件，其他事件交由 Qt 正常分派。
    bool event(QEvent* event) override;
    // 根据当前视野裁剪并绘制覆盖边界。
    void paintEvent(QPaintEvent* event) override;
    // 保持自适应视图或用户已选择的缩放与中心。
    void resizeEvent(QResizeEvent* event) override;
    // 记录按下位置以区分拖动与点击。
    void mousePressEvent(QMouseEvent* event) override;
    // 拖动时移动视图中心。
    void mouseMoveEvent(QMouseEvent* event) override;
    // 点击时查询可见覆盖多边形。
    void mouseReleaseEvent(QMouseEvent* event) override;
    // 围绕鼠标位置缩放。
    void wheelEvent(QWheelEvent* event) override;

private:
    friend class GpuMapCanvas;
    friend class NativeMapCanvas;
    void nativeFramePainted(bool hasCoverage);
    double latitude() const;
    // 在当前附件绘制指定通路，返回是否画出覆盖；最终合成结束后才发出帧通知。
    bool paintMap(QPainter& painter, ChartPass pass = ChartPass::All, bool drewCoverage = false);
    // 切换回普通绘图并报告可能的 GPU 初始化失败原因。
    void stopGpuRendering(const QString& reason);
    // 仅刷新当前实际显示地图的绘图设备。
    void scheduleFrame();
    // 将指定的地理范围居中并留出屏幕边距。
    void fitBounds(const QRectF& bounds);
    // 当前视口中心及缩放确定的地理到屏幕变换。
    QTransform mapTransform() const;
    // 同一拼图共享选择区间；跨档时等待新归属后再绘制或点选。
    bool frameScaleMatches() const;
    // 只有独立 PC 宿主开启尺度辅助时，才计算用途接边和局部尺度区域。
    void rebuildScaleGuides();
    // 以屏幕坐标寻找处于当前绘制次序最上方的命中单元。
    int pickCell(const QPointF& screen) const;
    // 将鼠标和触摸查询通过同一个入口提交给宿主。
    void pickAt(const QPointF& screen);
    // 更新相机时共用经度循环、纬度限制和重绘通知。
    void moveCamera(QPointF center, double pixelsPerDegree);
    // 原生画布使用物理像素的整数中心，触控和滚轮沿用同一投影。
    QPointF cameraCenterOnScreen() const;
    void zoomAt(QPointF world, QPointF screen, double pixelsPerDegree);
    // 单指与双指之间切换时从当前相机重新建立锚点。
    void handleTouch(const QTouchEvent& event);

    struct TouchInteraction;

    std::unique_ptr<DayPortrayal> dayChart_;
    std::unique_ptr<CoveragePortrayal> coveragePortrayal_;
    std::unique_ptr<TouchInteraction> touch_;
    GpuMapCanvas* gpuCanvas_ = nullptr;
    NativeMapCanvas* nativeCanvas_ = nullptr;
    double nativeScale_=0;
    int dayIndex_ = -1;
    std::shared_ptr<const ChartQuilt> quilt_;
    int quiltReferenceScale_ = 0;
    std::vector<QuiltLayer> layers_;
    bool quiltFrame_ = false;
    bool scaleGuidesEnabled_ = false;
    ColorScheme scheme_ = ColorScheme::Day;
    DepthDisplaySettings depthSettings_;
    QPointF center_;
    double pixelsPerDegree_ = 1.0;
    int selected_ = -1;
    bool autoFit_ = true;
    int fitIndex_ = -1;
    bool awaitingFirstFrame_ = false;
    bool dragging_ = false;
    QPointF pressPosition_;
    QPointF pressCenter_;
};

} // namespace enc::qt
