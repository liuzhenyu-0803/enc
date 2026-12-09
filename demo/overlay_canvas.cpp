// 宿主独立管理相机，只在视图发生变化时请求新的多图幅帧。
#include "overlay_canvas.h"
#include "native_gl_canvas.h"
#include "quilt_scene_layer.h"

#include <QApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

// 宿主统一管理相机和鼠标手势。
OverlayCanvas::OverlayCanvas(OverlayBasemap basemap, double scale, QLabel* hit, QWidget* parent)
    : QWidget(parent), basemap_(std::move(basemap)), initialScale_(scale), hit_(hit), settings_(referenceSettings())
{
    setObjectName("overlayCanvas");
    setMinimumSize(340, 240);
    setCursor(Qt::OpenHandCursor);
    resetCamera();
}

// 安全等深线与安全水深均为 10 米，关闭独立测深及可选地名。
enc::DepthDisplaySettings OverlayCanvas::referenceSettings()
{
    enc::DepthDisplaySettings settings;
    settings.safetyContour = settings.safetyDepth = 10;
    settings.showSoundings = false;
    settings.textGroups.clear();
    return settings;
}

// 单幅场景的画布只持有不可变的已编译海图。
OverlayCanvas::OverlayCanvas(std::shared_ptr<const enc::qt::ChartOverlay> overlay, enc::GeoPoint anchor, double scale,
                             enc::qt::OverlayProjection projection, QLabel* hit, QWidget* parent)
    : OverlayCanvas(OverlayBasemap(projection, anchor), scale, hit, parent)
{
    overlay_ = std::move(overlay);
}

// 多幅场景的请求和结果只属于本画布，离开后不可发布到新窗口。
OverlayCanvas::OverlayCanvas(std::shared_ptr<const enc::Catalog> catalog, enc::GeoPoint anchor, double scale, QThreadPool& workers,
                             QLabel* hit, QLabel* status, QWidget* parent)
    : OverlayCanvas(OverlayBasemap(enc::qt::OverlayProjection::WebMercator, anchor, OverlayBasemap::Marks::Quilt),
                    scale, hit, parent)
{
    quilt_ = new QuiltSceneLayer(std::move(catalog), workers, status, this);
}

// 两个绘制后端读取相同帧和独立解码的源记录，点选复用 SDK 的空间查询。
OverlayCanvas::OverlayCanvas(std::shared_ptr<const enc::qt::ChartOverlay> reference,
                             std::shared_ptr<const enc::qt::NativeObjects> objects, enc::GeoPoint anchor,
                             double scale, QLabel* hit, QLabel* status, QWidget* parent,
                             std::shared_ptr<const enc::gl::ChartBase> base, std::shared_ptr<enc::gl::ChartLayer> layer,
                             std::shared_ptr<const enc::gl::HazardSymbols> symbols, std::string cellId)
    : OverlayCanvas(OverlayBasemap(enc::qt::OverlayProjection::WebMercator, anchor, OverlayBasemap::Marks::Wreck),
                    scale, hit, parent)
{
    overlay_ = std::move(reference);
    if (layer) {
        settings_.textGroups={-1};
        settings_.declutterText=true;
        settings_.symbolizedBoundaries=true;
        settings_.showAtonText=false;
        settings_.showAnchorInfo=false;
    }
    native_ = new NativeGlCanvas(*this, std::move(objects), std::move(base), status,
                                 std::move(layer), std::move(symbols), std::move(cellId));
    native_->setGeometry(rect());
}

void OverlayCanvas::setChartPalette(enc::ColorScheme scheme, std::shared_ptr<const enc::gl::HazardSymbols> symbols)
{
    scheme_=scheme;
    if (native_) native_->setSymbols(std::move(symbols));
    update();
}

void OverlayCanvas::setShowMeta(bool enabled)
{
    settings_.showMeta=enabled;
    if (native_) native_->update();
    update();
}

// 独立测深点沿用原生与 Qt 共用的显示设置。
void OverlayCanvas::setSoundings(bool enabled)
{
    settings_.showSoundings=enabled;
    if (native_) native_->update();
    update();
}

// 调整独立航海员设置，绘制及拾取同时采用新的规则。
void OverlayCanvas::setSafety(double contour, double depth)
{
    settings_.safetyContour=contour;
    settings_.safetyDepth=depth;
    changed();
}

// 切换仅替换显示表面；宿主持有的相机和当前图层状态可直接复用。
void OverlayCanvas::setNativeBackend(bool enabled)
{
    native_->setVisible(enabled);
    native_->updateStatus(enabled);
    if (enabled) native_->update();
    update();
}

// 关闭图层同时取消挂起的海图请求及点选。
void OverlayCanvas::setLayerVisible(bool visible)
{
    layerVisible_ = visible;
    if (quilt_ && !visible)
        quilt_->clear();
    changed();
}

// 用户可以从任意位置恢复指定的参考比例尺和中心。
void OverlayCanvas::resetCamera(double scale)
{
    if (scale > 0)
        initialScale_ = scale;
    atInitialView_ = true;
    center_ = basemap_.initialCenter();
    pixelsPerUnit_ = basemap_.initialZoom(plotRect(), initialScale_, logicalDpiX());
    changed();
}

// 使用窗口完成布局后的实际尺寸发起首帧请求。
void OverlayCanvas::showEvent(QShowEvent*)
{
    changed();
}

// 重新布局后按实际可绘面积复位控制点，用户手动操作后保留缩放。
void OverlayCanvas::resizeEvent(QResizeEvent*)
{
    if (native_)
        native_->setGeometry(rect());
    if (atInitialView_)
        resetCamera();
    else
        changed();
}

// 先绘制宿主底图，再调用 SDK 在可绘区域合成透明海图。
void OverlayCanvas::paintEvent(QPaintEvent*)
{
    if (native_ && !native_->isHidden())
        return;
    const auto view = frame();
    QPainter painter(this);
    if (native_)
        native_->paintReferenceBase(painter, view);
    else
        basemap_.paint(painter, rect(), view);
    if (layerVisible_) {
        if (quilt_)
            quilt_->paint(painter, view, settings_);
        else
            overlay_->paint(painter, view, settings_, scheme_);
    }
}

// 记录按下时的相机和手势原点，用于稳定的拖动。
void OverlayCanvas::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    press_ = event->localPos();
    pressCenter_ = center_;
    dragging_ = false;
    setCursor(Qt::ClosedHandCursor);
}

// 小于桌面拖动阈值的轻微抖动仍按点击处理。
void OverlayCanvas::mouseMoveEvent(QMouseEvent* event)
{
    if (event->buttons() & Qt::LeftButton)
        dragTo(event->localPos());
}

// 点选和绘制读取同一份帧，拼图的每条结果附有源单元标识。
void OverlayCanvas::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    setCursor(Qt::OpenHandCursor);
    const auto screen = event->localPos();
    dragTo(screen);
    if (dragging_ || !layerVisible_)
        return;
    picked_ = screen;
    showPick(screen);
}

// 对当前发布的图层查询与点击位置对应的源单元和记录。
void OverlayCanvas::showPick(const QPointF& screen)
{
    const auto view = frame();
    const auto displayed = native_ ? native_->featuresAt(screen) : std::nullopt;
    const auto hits = displayed ? *displayed : quilt_ ? quilt_->featuresAt(screen, view, logicalDpiX(), settings_)
                             : overlay_->featuresAt(screen, view, logicalDpiX(), settings_);
    QStringList records;
    for (const auto& hit : hits) {
        auto record = QStringLiteral("%1 #%2").arg(QString::fromStdString(hit.feature.objectClass)).arg(hit.feature.recordId);
        if (quilt_)
            record.prepend(QString::fromStdString(hit.cellId) + QStringLiteral(" · "));
        records << record;
    }
    hit_->setText(records.isEmpty() ? tr("此处未命中海图要素") : records.join(QStringLiteral("  ·  ")));
}

// 用户可以在后台选图期间点击已画出的缓冲区域，新帧到达后用最新归属更新记录。
void OverlayCanvas::quiltFramePublished()
{
    if (picked_)
        showPick(*picked_);
    update();
}

// 鼠标下的地理位置在滚轮缩放前后保持不动。
void OverlayCanvas::wheelEvent(QWheelEvent* event)
{
    const double steps = event->pixelDelta().y() ? event->pixelDelta().y() / 80. : event->angleDelta().y() / 120.;
    if (steps == 0)
        return;
    const auto screen = event->position();
    const auto fixed = frame().worldToScreen.inverted().map(screen);
    const double perUnit = 360. / basemap_.period();
    pixelsPerUnit_ = std::clamp(pixelsPerUnit_ * std::pow(1.35, steps),
                                std::max(20., plotRect().width() / 720.) * perUnit, 10000000. * perUnit);
    moveCenter(fixed - (screen - QRectF(rect()).center()) / pixelsPerUnit_);
    event->accept();
}

// 经纬网标签和控制点刻度位于海图绘制区外。
QRectF OverlayCanvas::plotRect() const { return QRectF(rect()).adjusted(24, 24, -24, -24); }

// 取当前画布逻辑像素的变换与实际比例尺。
enc::qt::OverlayFrame OverlayCanvas::frame() const
{
    const QPointF origin = QRectF(rect()).center() - center_ * pixelsPerUnit_;
    QTransform transform(pixelsPerUnit_, 0, 0, pixelsPerUnit_, origin.x(), origin.y());
    return {transform, plotRect(), basemap_.scaleAt(center_.y(), logicalDpiX()) / pixelsPerUnit_,devicePixelRatioF()};
}

// 图层或相机变化时原点选作废；普通重绘不触发后台请求。
void OverlayCanvas::changed()
{
    picked_.reset();
    hit_->clear();
    if (quilt_ && layerVisible_ && isVisible())
        quilt_->request(frame());
    if (native_ && !native_->isHidden())
        native_->update();
    update();
}

// 按住左键平移可在松开时补上系统合并掉的最后一次移动。
void OverlayCanvas::dragTo(const QPointF& screen)
{
    const auto delta = screen - press_;
    if (!dragging_ && delta.manhattanLength() < QApplication::startDragDistance())
        return;
    dragging_ = true;
    moveCenter(pressCenter_ - delta / pixelsPerUnit_);
}

// 限制纬度范围，并让经度沿国际日期线连续回绕。
void OverlayCanvas::moveCenter(const QPointF& center)
{
    atInitialView_ = false;
    center_ = basemap_.boundedCenter(center);
    changed();
}
