// 海图单元覆盖多边形的投影、显示和选取。
#include <enc/qt/map_view.h>
#include "portrayal_profile.h"
#include <enc/catalog.h>
#include <enc/chart_scale.h>
#include "day_portrayal.h"
#include "chart_palette.h"
#include "geo_path.h"
#include "coverage_portrayal.h"
#include "boundary_marks.h"
#include "gpu_map_canvas.h"
#include "native_map_canvas.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QVariant>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
using enc::qt::geo::period;
constexpr double degree=0.01745329251994329577;

// 根据中心纬度和逻辑像素密度换算水平比例尺，读写相机共用同一项地面距离。
double scaleAtOnePixelPerDegree(double latitude, int dpi)
{
    const double radians = std::clamp(latitude, -89.0, 89.0) * 0.0174532925199433;
    return 111319.49 * std::cos(radians) * dpi / 0.0254;
}

// 非海图区域的底色、经纬网和目录边界。日间沿用原来的概览，暗色环境使用对应界面色。
struct OverviewColors {
    QColor background, grid, text, boundary, selection, fill, selectedFill;
};

// 单幅预览同时绘有目录中的其它图幅，外伸标记也要避开这些轮廓内的区域。
QPainterPath overviewFootprint(const enc::qt::ChartQuilt& quilt, const QRectF& area)
{
    QPainterPath blocked;
    for (int index : quilt.overviewOrder()) {
        const auto nearby = enc::qt::nearbyCoverage(quilt.footprint(index), area);
        if (!nearby.isEmpty())
            blocked = blocked.isEmpty() ? nearby : blocked.united(nearby);
    }
    return blocked;
}

// 目录轮廓使用半透明填充，让覆盖区下方的地理参照仍然可见。
OverviewColors overviewColors(enc::ColorScheme scheme)
{
    using namespace enc::qt;
    if (scheme == enc::ColorScheme::Day)
        return {QColor("#edf4f5"), QColor("#c4d6da"), QColor("#476970"), QColor("#266478"),
                QColor("#9d520c"), QColor(62, 149, 151, 55), QColor(228, 152, 69, 86)};
    const auto boundary = chartColor(scheme, ChartColor::UINFB);
    const auto selection = chartColor(scheme, ChartColor::UINFO);
    auto fill = boundary;
    fill.setAlpha(55);
    auto selectedFill = selection;
    selectedFill.setAlpha(86);
    return {chartColor(scheme, ChartColor::UIBCK), chartColor(scheme, ChartColor::UIBDR),
            chartColor(scheme, ChartColor::UINFD), boundary, selection, fill, selectedFill};
}

// 在地图上用经纬度网格给真实覆盖边界提供位置参照。
void drawGraticule(QPainter& painter, const QTransform& transform, const QRectF& viewport,
                   const OverviewColors& colors)
{
    const QRectF area = transform.inverted().mapRect(viewport);
    const double target = 110.0 / transform.m11();
    const double magnitude = std::pow(10.0, std::floor(std::log10(target)));
    const double ratio = target / magnitude;
    const double step = magnitude * (ratio < 2 ? 2 : ratio < 5 ? 5 : 10);
    const int precision = std::max(0, static_cast<int>(-std::floor(std::log10(step))));
    painter.setPen(colors.grid);
    for (double x = std::ceil(area.left() / step) * step; x <= area.right(); x += step) {
        const double px = transform.map(QPointF(x, 0)).x();
        painter.drawLine(QPointF(px, 0), QPointF(px, viewport.height()));
        painter.save();
        painter.setPen(colors.text);
        const double longitude = std::remainder(x, period);
        painter.drawText(QPointF(px + 4, 16), QString::number(std::abs(longitude), 'f', precision) +
                         (longitude < 0 ? QStringLiteral("°W") : QStringLiteral("°E")));
        painter.restore();
    }
    const double top = std::max(-90.0, area.top());
    const double bottom = std::min(90.0, area.bottom());
    for (double y = std::ceil(top / step) * step; y <= bottom; y += step) {
        const double py = transform.map(QPointF(0, y)).y();
        painter.drawLine(QPointF(0, py), QPointF(viewport.width(), py));
        painter.save();
        painter.setPen(colors.text);
        painter.drawText(QPointF(5, py - 3), QString::number(std::abs(y), 'f', precision) +
                         (y > 0 ? QStringLiteral("°S") : QStringLiteral("°N")));
        painter.restore();
    }
}

// 保持 Qt 5 和 Qt 6 鼠标事件位置的浮点精度。
QPointF mousePosition(const QMouseEvent* event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->position();
#else
    return event->localPos();
#endif
}
} // namespace

namespace enc::qt {

MapView::MapView(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(240, 180);
    setCursor(Qt::OpenHandCursor);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

// 绘制缓存独立于解码结果，目录变化或清除时立刻释放。
MapView::~MapView() = default;

// 保留同一个 MapView 和帧数据，只在启用时创建可接收硬件绘图指令的子视口。
void MapView::setGpuRenderingEnabled(bool enabled)
{
    if (nativeCanvas_ || enabled == (gpuCanvas_ != nullptr))
        return;
    if (!enabled) {
        stopGpuRendering({});
        return;
    }
    gpuCanvas_ = new GpuMapCanvas(*this);
    gpuCanvas_->setGeometry(rect());
    gpuCanvas_->show();
}

// 启用独立的 GL 海图宿主，鼠标和窗口事件仍由 MapView 处理。
void MapView::enableNativeRendering()
{
    if (nativeCanvas_) return;
    if (gpuCanvas_) stopGpuRendering({});
    nativeCanvas_=new NativeMapCanvas(*this);
    nativeCanvas_->setGeometry(rect());
    nativeCanvas_->show();
}

gl::ChartBaseView MapView::nativeView() const
{
    const double ratio=devicePixelRatioF();
    const int w=qRound(width()*ratio),h=qRound(height()*ratio);
    const double pixels=pixelsPerDegree_*period*ratio;
    const double scale=nativeScale_>0 ? nativeScale_ : scaleAtOnePixelPerDegree(latitude(),logicalDpiX())/pixelsPerDegree_;
    // 原版图面使用整数半宽高，奇数附件的地理中心在宿主中心左上半个物理像素。
    return {.5+center_.x()/period+(w%2)*.5/pixels,
            .5+center_.y()/period+(h%2)*.5/pixels,pixels,double(w),double(h),scale,
            111319.49079327358*.9996*logicalDpiX()/(.0254*pixelsPerDegree_)};
}

void MapView::setNativeViewPixels(GeoPoint center,double pixels,double scale,double pixelsPerMm)
{
    if (!nativeCanvas_ || !std::isfinite(center.lon) || !std::isfinite(center.lat) ||
        !(pixels>0 && scale>0) || !std::isfinite(pixels+scale+pixelsPerMm) || pixelsPerMm<0) return;
    center_=geo::projectAnchor(center,center.lon,OverlayProjection::WebMercator);
    pixelsPerDegree_=pixels/(period*devicePixelRatioF());
    nativeScale_=scale;
    autoFit_=false;
    fitIndex_=-1;
    if (pixelsPerMm>0) depthSettings_.displayPixelsPerMm=pixelsPerMm;
    scheduleFrame();
    emit viewportChanged();
}

// 当前渲染器报告的失败原因可随目录刷新显示。
QString MapView::nativeRenderError() const
{
    return nativeCanvas_ ? nativeCanvas_->property("nativeError").toString() : QString();
}

void MapView::setNativeFrame(std::shared_ptr<gl::ChartQuiltLayer> layer,std::shared_ptr<const gl::ChartQuiltFrame> frame)
{
    if (nativeCanvas_) nativeCanvas_->setFrame(std::move(layer),std::move(frame));
}

// 先完成图形和文字的提交，再让宿主更新当前帧的选线、计时和属性。
void MapView::nativeFramePainted(bool hasCoverage)
{
    if (hasCoverage && awaitingFirstFrame_) {
        awaitingFirstFrame_=false;
        emit coverageFramePainted();
    }
    emit chartFramePainted();
}

double MapView::latitude() const
{
    return nativeCanvas_ ? std::atan(std::sinh(-center_.y()*degree))/degree : -center_.y();
}

bool MapView::gpuRenderingEnabled() const
{
    return !gpuRenderer().isEmpty();
}

QString MapView::gpuRenderer() const
{
    if (nativeCanvas_) return nativeCanvas_->currentFrame() ? nativeCanvas_->renderer() : QString();
    return gpuCanvas_ ? gpuCanvas_->renderer() : QString();
}

void MapView::stopGpuRendering(const QString& reason)
{
    auto* previous = std::exchange(gpuCanvas_, nullptr);
    previous->hide();
    previous->setObjectName({});
    previous->deleteLater();
    update();
    emit gpuRenderingChanged(false, reason);
}

void MapView::scheduleFrame()
{
    if (nativeCanvas_)
        nativeCanvas_->update();
    else if (gpuCanvas_)
        gpuCanvas_->update();
    else
        update();
}

void MapView::setDayChart(int cellIndex, const enc::DayChart* chart)
{
    if (nativeCanvas_) return;
    dayChart_.reset();
    coveragePortrayal_.reset();
    dayIndex_ = -1;
    layers_.clear();
    quiltFrame_ = false;
    if (chart && lookupEngine().ready() && quilt_ && cellIndex >= 0 && static_cast<std::size_t>(cellIndex) < quilt_->paths().size()
        && !quilt_->paths()[cellIndex].isEmpty()) {
        const double longitude = quilt_->referenceLongitude(cellIndex);
        dayChart_ = std::make_unique<DayPortrayal>(*chart, longitude);
        dayIndex_ = cellIndex;
        rebuildScaleGuides();
    }
    emit depthDisplayChanged();
    scheduleFrame();
}

void MapView::setCatalog(const enc::Catalog* catalog, bool keepManualView)
{
    setQuiltCatalog(catalog ? std::make_shared<ChartQuilt>(*catalog,nativeCanvas_ ? OverlayProjection::WebMercator :
                                                         OverlayProjection::Geographic) : nullptr, keepManualView);
}

void MapView::setQuiltCatalog(std::shared_ptr<const ChartQuilt> quilt, bool keepManualView)
{
    quilt_ = std::move(quilt);
    clearQuiltFrame();
    selected_ = -1;
    awaitingFirstFrame_ = quilt_ && !quilt_->bounds().isEmpty();
    if (keepManualView && !autoFit_) {
        fitIndex_ = -1;
        scheduleFrame();
        emit viewportChanged();
    } else {
        fitAll();
    }
}

void MapView::setQuiltFrame(std::vector<QuiltLayer> layers, int referenceScale)
{
    if (nativeCanvas_) return;
    quiltReferenceScale_=referenceScale;
    dayChart_.reset();
    dayIndex_ = -1;
    layers_ = std::move(layers);
    quiltFrame_ = true;
    rebuildScaleGuides();
    emit depthDisplayChanged();
    scheduleFrame();
}

void MapView::setScaleGuidesEnabled(bool enabled)
{
    if (enabled == scaleGuidesEnabled_) return;
    scaleGuidesEnabled_ = enabled;
    rebuildScaleGuides();
    scheduleFrame();
}

void MapView::rebuildScaleGuides()
{
    coveragePortrayal_.reset();
    if (!scaleGuidesEnabled_ || !quilt_) return;
    if (dayChart_) {
        coveragePortrayal_ = std::make_unique<CoveragePortrayal>(std::vector<CoverageSource>{
            {dayIndex_, quilt_->compilationScale(dayIndex_), quilt_->usage(dayIndex_),
             quilt_->paths()[dayIndex_], dayChart_.get()}});
        return;
    }
    std::vector<CoverageSource> sources;
    for (const auto& layer : layers_) {
        const auto i = layer.patch.index;
        if (layer.portrayal && i >= 0 && size_t(i) < quilt_->paths().size())
            sources.push_back({i,quilt_->compilationScale(i),quilt_->usage(i),layer.patch.drawingMask(),layer.portrayal.get()});
    }
    coveragePortrayal_ = std::make_unique<CoveragePortrayal>(sources);
}

void MapView::clearQuiltFrame()
{
    if (nativeCanvas_) nativeCanvas_->clearFrame();
    quiltReferenceScale_=0;
    dayChart_.reset();
    coveragePortrayal_.reset();
    dayIndex_ = -1;
    layers_.clear();
    quiltFrame_ = false;
    emit depthDisplayChanged();
    scheduleFrame();
}

// 切换色表只安排重绘，保持视口、解码缓存和点选状态。
void MapView::setColorScheme(ColorScheme scheme)
{
    if (scheme_ == scheme)
        return;
    scheme_ = scheme;
    scheduleFrame();
}

// 设置变化只触发本地重绘；后台发布新帧时同样使用控件的当前值。
void MapView::setDepthDisplaySettings(const DepthDisplaySettings& settings)
{
    if (!std::isfinite(settings.safetyContour) || settings.safetyContour < 0 || !std::isfinite(settings.safetyDepth) ||
        settings.safetyDepth < 0 || !std::isfinite(settings.displayPixelsPerMm) || settings.displayPixelsPerMm < 0 ||
        !std::isfinite(settings.shallowContour) || settings.shallowContour < 0 ||
        !std::isfinite(settings.deepContour) || settings.deepContour < 0 ||
        settings.depthUnit < DepthUnit::Feet || settings.depthUnit > DepthUnit::Fathoms ||
        settings.displayCategory < 0 || settings.displayCategory > 3)
        return;
    if (settings == depthSettings_) return;
    depthSettings_ = settings;
    emit depthDisplayChanged();
    scheduleFrame();
}

// 与当前画面共享同一个选线入口，避免侧栏与地图采用不同水深。
std::vector<std::pair<int, std::optional<double>>> MapView::frameSafetyContours() const
{
    std::vector<std::pair<int, std::optional<double>>> result;
    if (nativeCanvas_) {
        const auto* frame=nativeCanvas_->currentFrame();
        if (!frame || !quilt_) return result;
        const auto levels=frame->effectiveSafetyContours(depthSettings_.safetyContour,depthSettings_.deepContour);
        for (std::size_t i=0;i<levels.size();++i)
            for (auto index:quilt_->overviewOrder())
                if (quilt_->cellId(index)==frame->visibleCells()[i]) {result.emplace_back(index,levels[i]);break;}
        return result;
    }
    if (quiltFrame_ && !frameScaleMatches())
        return result;
    if (dayChart_)
        result.emplace_back(dayIndex_, dayChart_->effectiveSafetyContour(depthSettings_.safetyContour,depthSettings_.deepContour));
    for (const auto& layer : layers_) {
        if (layer.portrayal)
            result.emplace_back(layer.patch.index, layer.portrayal->effectiveSafetyContour(depthSettings_.safetyContour,depthSettings_.deepContour));
    }
    return result;
}

QuiltViewport MapView::viewport() const
{
    // 等经纬度显示的水平地面长度随纬度缩短。逻辑 DPI 与 Qt 的鼠标和绘图坐标配对。
    const double scale = nativeCanvas_ ? nativeView().scaleDenominator : scaleAtOnePixelPerDegree(latitude(), logicalDpiX()) / pixelsPerDegree_;
    const double ppmm =
        (depthSettings_.displayPixelsPerMm > 0 ? depthSettings_.displayPixelsPerMm : physicalDpiX() / 25.4) /
        devicePixelRatioF();
    return {mapTransform().inverted().mapRect(QRectF(rect())), scale, pixelsPerDegree_,
            nativeCanvas_ ? 0 : lookupEngine().boundaryMarkReach(ppmm)};
}

// 与手动缩放相同，此后改变控件尺寸时保留中心及缩放等级。
void MapView::setView(const GeoPoint& center, double scaleDenominator)
{
    if (!std::isfinite(center.lon) || !std::isfinite(center.lat) || std::abs(center.lat) > 90 ||
        !std::isfinite(scaleDenominator) || scaleDenominator <= 0)
        return;
    nativeScale_=0;
    center_=nativeCanvas_ ? geo::projectAnchor(center,0,OverlayProjection::WebMercator) :
                            QPointF(std::remainder(center.lon,period),-center.lat);
    pixelsPerDegree_ = std::clamp(scaleAtOnePixelPerDegree(center.lat, logicalDpiX()) / scaleDenominator,
                                  width() / geo::maxViewportDegrees, geo::maxPixelsPerDegree);
    autoFit_ = false;
    fitIndex_ = -1;
    scheduleFrame();
    emit viewportChanged();
}

void MapView::focusCell(int index, bool keepManualView)
{
    if (index < 0) {
        selected_ = -1;
        scheduleFrame();
        return;
    }
    if (!quilt_ || static_cast<std::size_t>(index) >= quilt_->paths().size())
        return;
    selected_ = index;
    fitIndex_ = index;
    if (keepManualView && !autoFit_)
        scheduleFrame();
    else
        fitBounds(quilt_->paths()[index].boundingRect());
}

void MapView::fitAll()
{
    fitIndex_ = -1;
    const auto y=nativeCanvas_ ? 180. : 90.;
    fitBounds(!quilt_ || quilt_->bounds().isEmpty() ? QRectF(-180,-y,360,2*y) : quilt_->bounds());
}

void MapView::fitBounds(const QRectF& bounds)
{
    if (bounds.isEmpty())
        return;
    autoFit_ = true;
    nativeScale_=0;
    center_ = bounds.center();
    pixelsPerDegree_ = std::min(geo::maxPixelsPerDegree, 0.9 * std::min(width() / bounds.width(),
                                                        height() / bounds.height()));
    scheduleFrame();
    emit viewportChanged();
}

QTransform MapView::mapTransform() const
{
    QTransform transform;
    transform.translate(width() * 0.5, height() * 0.5);
    transform.scale(pixelsPerDegree_, pixelsPerDegree_);
    transform.translate(-center_.x(), -center_.y());
    return transform;
}

bool MapView::frameScaleMatches() const
{
    return layers_.empty() || layers_.front().patch.scales.contains(viewport());
}

int MapView::pickCell(const QPointF& screen) const
{
    const QPointF world = mapTransform().inverted().map(screen);
    if (!quilt_)
        return -1;
    if (nativeCanvas_) {
        if (const auto* frame=nativeCanvas_->currentFrame()) {
            // 奇数尺寸画布要沿用实际附件的半像素原点，接边点选与原生提交共用相机。
            const auto view=nativeView();
            const auto physical=screen*devicePixelRatioF();
            const double x=view.centerX+(physical.x()-view.width*.5)/view.worldPixels;
            const double y=view.centerY+(physical.y()-view.height*.5)/view.worldPixels;
            const auto lat=std::atan(std::sinh((.5-y)*period*degree))/degree;
            const auto cell=frame->cellAt({period*(x-.5),lat});
            for (auto index:quilt_->overviewOrder())
                if (quilt_->cellId(index)==cell) return index;
            return -1;
        }
    }
    if (quiltFrame_) {
        if (!frameScaleMatches()) return -1;
        // 拼图中的无数据孔洞可以归属下方沿岸图；命中实际绘制的同一片掩膜。
        for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
            if (it->portrayal && it->patch.drawingMask().contains(world))
                return it->patch.index;
        }
        return -1;
    }
    const auto contains = [&world](const QPainterPath& path) {
        const QRectF box = path.boundingRect();
        const int first = static_cast<int>(std::ceil((world.x() - box.right()) / period));
        const int last = static_cast<int>(std::floor((world.x() - box.left()) / period));
        for (int copy = first; copy <= last; ++copy) {
            const QPointF point(world.x() - copy * period, world.y());
            if (box.contains(point) && path.contains(point))
                return true;
        }
        return false;
    };
    // 当前日间单元置于概览之上，查询时保持相同的可见优先级。
    if (dayIndex_ >= 0 && contains(quilt_->paths()[dayIndex_]))
        return dayIndex_;
    for (auto it = quilt_->overviewOrder().rbegin(); it != quilt_->overviewOrder().rend(); ++it) {
        if (contains(quilt_->paths()[*it]))
            return *it;
    }
    return -1;
}

// 仅查询当前画面负责点击位置的图幅，沿用画图时的变换、掩膜和世界副本。
std::vector<FeatureHit> MapView::featuresAt(const QPointF& screen) const
{
    if (!quilt_ || !QRectF(rect()).contains(screen))
        return {};
    if (nativeCanvas_) {
        std::vector<FeatureHit> result;
        for (auto& hit:nativeCanvas_->featuresAt(screen))
            result.push_back({std::move(hit.feature),hit.soundingDepth,std::move(hit.cellId)});
        return result;
    }
    auto transform = mapTransform();
    const auto inverse = transform.inverted();
    const auto world = inverse.map(screen);
    // 控件边缘以外的笔迹会被设备裁掉，即便它处于鼠标的选取余量内也不可命中。
    const auto area = inverse.mapRect(QRectF(rect()));
    const auto query = [&](int index, const DayPortrayal& portrayal, const QPainterPath& mask, const QRectF& visible) {
        auto hits = portrayal.hitTest(screen, transform, mask, visible, depthSettings_, viewport().scale, logicalDpiX(),
                                      devicePixelRatioF(),gpuRenderingEnabled(),true);
        for (auto& hit : hits)
            hit.cellId = quilt_->cellId(index);
        return hits;
    };
    if (quiltFrame_) {
        if (!frameScaleMatches()) return {};
        for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
            const auto& patch = it->patch;
            const auto& mask = patch.drawingMask();
            if (it->portrayal && mask.contains(world))
                return query(patch.index, *it->portrayal, mask, mask.boundingRect().intersected(area));
        }
        const auto blocked = quiltFootprint(*quilt_, layers_, area);
        for (auto it = layers_.rbegin(); it != layers_.rend(); ++it)
            if (it->portrayal) {
                auto hits = pickBoundaryMarks(
                    *it->portrayal, {transform, QRectF(rect()), it->patch.drawingMask(), blocked, viewport().scale},
                    screen, depthSettings_, logicalDpiX(), devicePixelRatioF(), gpuRenderingEnabled());
                if (!hits.empty()) {
                    for (auto& hit : hits)
                        hit.cellId = quilt_->cellId(it->patch.index);
                    return hits;
                }
            }
    } else if (dayChart_) {
        const auto& mask = quilt_->paths()[dayIndex_];
        const auto box = mask.boundingRect();
        const int first = static_cast<int>(std::ceil((world.x() - box.right()) / period));
        const int last = static_cast<int>(std::floor((world.x() - box.left()) / period));
        for (int copy = first; copy <= last; ++copy) {
            const double shift = copy * period;
            if (mask.contains(QPointF(world.x() - shift, world.y()))) {
                transform.translate(shift, 0);
                return query(dayIndex_, *dayChart_, mask, area.translated(-shift, 0));
            }
        }
    }
    if (!quiltFrame_ && dayChart_ && dayChart_->hasBoundaryMarks()) {
        auto hits = pickBoundaryMarks(
            *dayChart_,
            {transform, QRectF(rect()), quilt_->paths()[dayIndex_], overviewFootprint(*quilt_, area), viewport().scale},
            screen, depthSettings_, logicalDpiX(), devicePixelRatioF(), gpuRenderingEnabled());
        for (auto& hit : hits)
            hit.cellId = quilt_->cellId(dayIndex_);
        return hits;
    }
    return {};
}

void MapView::paintEvent(QPaintEvent*)
{
    if (nativeCanvas_) {
        // Qt 父控件只填界面底色，真实海图在子 GL 画布中独立提交。
        QPainter background(this);
        background.fillRect(rect(),palette().window());
        return;
    }
    if (gpuCanvas_)
        return;
    QPainter painter(this);
    paintMap(painter);
}

bool MapView::paintMap(QPainter& painter, ChartPass pass, bool drewCoverage)
{
    const bool graphics = pass != ChartPass::Text;
    if (profile::frame && graphics) profile::frame->paintStart = profile::Clock::now();
    const QTransform transform = mapTransform();
    const QRectF area = transform.inverted().mapRect(QRectF(rect()).adjusted(-2, -2, 2, 2));
    const auto colors = overviewColors(scheme_);
    if (graphics && (quiltFrame_ || dayChart_)) {
        CoveragePortrayal::noData(painter,rect(),logicalDpiX(),scheme_);
    } else if (graphics) {
        painter.fillRect(rect(), colors.background);
        drawGraticule(painter, transform, rect(), colors);
    }
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setTransform(transform);
    const double displayScale = viewport().scale;
    const QRectF displayed = transform.inverted().mapRect(QRectF(rect()));
    int finest = 0, referenceScale = quiltReferenceScale_;
    bool hasCentralReference = false;
    if (quiltFrame_ && frameScaleMatches()) {
        if (coveragePortrayal_) finest = coveragePortrayal_->finestScale(displayed);
        const auto blocked = graphics ? quiltFootprint(*quilt_, layers_, displayed) : QPainterPath{};
        for (const auto& layer : layers_) {
            const auto& mask = layer.patch.drawingMask();
            const auto visible = mask.boundingRect().intersected(area);
            if (layer.portrayal && !visible.isEmpty()) {
                if (!hasCentralReference && mask.intersects(displayed)) {
                    hasCentralReference = mask.contains(displayed.center());
                    if (!quiltReferenceScale_ && (!referenceScale || hasCentralReference)) referenceScale = quilt_->compilationScale(layer.patch.index);
                }
                const auto overlay = [&](QPainter& target) {
                    if (coveragePortrayal_ && depthSettings_.displayCategory >= 1)
                        coveragePortrayal_->draw(target,layer.patch.index,transform,rect(),displayScale,finest,
                                                 logicalDpiX(),scheme_);
                };
                layer.portrayal->paint(painter,mask,visible,depthSettings_,displayScale,scheme_,overlay,true,pass);
                drewCoverage = true;
            }
            if (graphics && layer.portrayal)
                paintBoundaryMarks(painter, *layer.portrayal, {transform, QRectF(rect()), mask, blocked, displayScale},
                                   depthSettings_, scheme_);
        }
    } else if (graphics && !quiltFrame_ && quilt_) {
        for (int index : quilt_->overviewOrder()) {
            if (index == dayIndex_)
                continue;
            const auto& path = quilt_->paths()[index];
            const QRectF box = path.boundingRect();
            if (box.isEmpty() || area.top() > box.bottom() || area.bottom() < box.top())
                continue;
            const bool active = index == selected_;
            QPen pen(active ? colors.selection : colors.boundary);
            pen.setCosmetic(true);
            pen.setWidthF(active ? 2.4 : 1.25);
            painter.setPen(pen);
            painter.setBrush(active ? colors.selectedFill : colors.fill);
            const int first = static_cast<int>(std::ceil((area.left() - box.right()) / period));
            const int last = static_cast<int>(std::floor((area.right() - box.left()) / period));
            for (int copy = first; copy <= last; ++copy) {
                painter.save();
                painter.translate(copy * period, 0);
                painter.drawPath(path);
                painter.restore();
                drewCoverage = true;
            }
        }
    }
    // 详图单元最后绘制，用其真实有效覆盖裁剪，概览描边不会压在海图颜色之上。
    if (dayChart_) {
        referenceScale = quilt_->compilationScale(dayIndex_);
        const auto& coverage = quilt_->paths()[dayIndex_];
        const QRectF box = coverage.boundingRect();
        if (area.bottom() >= box.top() && area.top() <= box.bottom()) {
            const int first = static_cast<int>(std::ceil((area.left() - box.right()) / period));
            const int last = static_cast<int>(std::floor((area.right() - box.left()) / period));
            for (int copy = first; copy <= last; ++copy) {
                const double shift = copy * period;
                painter.save();
                painter.translate(shift, 0);
                const auto local = area.translated(-shift,0);
                const int visibleScale = coveragePortrayal_ ? coveragePortrayal_->finestScale(displayed.translated(-shift,0)) : 0;
                if (visibleScale && (!finest || visibleScale < finest)) finest = visibleScale;
                const auto projection = painter.worldTransform();
                const auto overlay = [&](QPainter& target) {
                    if (coveragePortrayal_ && depthSettings_.displayCategory >= 1)
                        coveragePortrayal_->draw(target,dayIndex_,projection,rect(),displayScale,visibleScale,
                                                 logicalDpiX(),scheme_);
                };
                dayChart_->paint(painter,coverage,local,depthSettings_,displayScale,scheme_,overlay,true,pass);
                painter.restore();
                drewCoverage = true;
            }
        }
    }
    if (graphics && !quiltFrame_ && dayChart_ && dayChart_->hasBoundaryMarks())
        paintBoundaryMarks(painter, *dayChart_,
                           {transform, QRectF(rect()), quilt_->paths()[dayIndex_],
                            overviewFootprint(*quilt_, displayed), displayScale},
                           depthSettings_, scheme_);
    if (pass != ChartPass::Graphics) {
        if (scaleGuidesEnabled_) CoveragePortrayal::indication(painter,rect(),displayScale,finest,scheme_);
        else if (isChartOverzoom(referenceScale, displayScale))
            CoveragePortrayal::overzoom(painter,rect().topLeft(),scheme_);
    }
    painter.end();
    if (pass == ChartPass::Graphics) return drewCoverage;
    if (awaitingFirstFrame_ && drewCoverage) {
        awaitingFirstFrame_ = false;
        emit coverageFramePainted();
    }
    emit chartFramePainted();
    return drewCoverage;
}

void MapView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (nativeCanvas_) nativeCanvas_->setGeometry(rect());
    if (gpuCanvas_)
        gpuCanvas_->setGeometry(rect());
    if (autoFit_) {
        if (fitIndex_ >= 0)
            fitBounds(quilt_->paths()[fitIndex_].boundingRect());
        else
            fitAll();
    } else {
        emit viewportChanged();
    }
}

void MapView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    pressPosition_ = mousePosition(event);
    pressCenter_ = center_;
    dragging_ = false;
    setCursor(Qt::ClosedHandCursor);
}

void MapView::mouseMoveEvent(QMouseEvent* event)
{
    if (!(event->buttons() & Qt::LeftButton))
        return;
    const QPointF delta = mousePosition(event) - pressPosition_;
    if (!dragging_ && delta.manhattanLength() < QApplication::startDragDistance())
        return;
    dragging_ = true;
    autoFit_ = false;
    nativeScale_=0;
    center_ = pressCenter_ - delta / pixelsPerDegree_;
    center_.setX(std::remainder(center_.x(), period));
    const auto limit=nativeCanvas_ ? 180. : 90.;
    center_.setY(std::clamp(center_.y(),-limit,limit));
    scheduleFrame();
    emit viewportChanged();
}

void MapView::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    setCursor(Qt::OpenHandCursor);
    if (!dragging_) {
        const auto screen = mousePosition(event);
        selected_ = pickCell(screen);
        scheduleFrame();
        emit cellPicked(selected_);
        emit mapClicked(screen);
    }
    dragging_ = false;
}

void MapView::wheelEvent(QWheelEvent* event)
{
    const double steps = event->pixelDelta().y() ? event->pixelDelta().y() / 80.0
                                                  : event->angleDelta().y() / 120.0;
    if (steps == 0)
        return;
    const QPointF screen = event->position();
    const QPointF anchor = mapTransform().inverted().map(screen);
    autoFit_ = false;
    nativeScale_=0;
    pixelsPerDegree_ = std::clamp(pixelsPerDegree_ * std::pow(1.35, steps),
                                  width() / geo::maxViewportDegrees, geo::maxPixelsPerDegree);
    center_ = anchor - (screen - QPointF(width() * 0.5, height() * 0.5)) / pixelsPerDegree_;
    center_.setX(std::remainder(center_.x(), period));
    const auto limit=nativeCanvas_ ? 180. : 90.;
    center_.setY(std::clamp(center_.y(),-limit,limit));
    scheduleFrame();
    emit viewportChanged();
    event->accept();
}

} // namespace enc::qt
