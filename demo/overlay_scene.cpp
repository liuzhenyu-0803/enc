// 用宿主绘制经纬网和控制点，将同一帧的地理变换交给单元叠加层和点选。
#include "overlay_scene.h"
#include <enc/day_chart.h>
#include <enc/qt/chart_overlay.h>

#include <QApplication>
#include <QCheckBox>
#include <QFutureWatcher>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtConcurrentRun>
#include <algorithm>
#include <cmath>

namespace {
// 与 PC 参考相机一致，以视口中心纬度换算水平方向一经度对应的地面米数。
double scalePerDegree(double worldY, int dpi)
{
    const double radians = std::clamp(worldY, -89.0, 89.0) * 0.0174532925199433;
    return 111319.49 * std::cos(radians) * dpi / 0.0254;
}

// 测试底图保留四周刻度。红色刻度给出控制点在两轴上的落点，即使水域盖住底图也能核对。
void drawBasemap(QPainter& painter, const QRectF& canvas, const enc::qt::OverlayFrame& frame,
                 const QPointF& anchor)
{
    const auto& plot = frame.screenRect;
    const auto& projection = frame.worldToScreen;
    const auto bounds = projection.inverted().mapRect(plot);
    const double target = 115.0 / projection.m11();
    const double magnitude = std::pow(10., std::floor(std::log10(target)));
    const double ratio = target / magnitude;
    const double step = magnitude * (ratio < 2 ? 2 : ratio < 5 ? 5 : 10);
    const int precision = std::max(0, static_cast<int>(-std::floor(std::log10(step))));
    const QColor grid("#a6bfbd"), ink("#305355"), marker("#ad2949");
    painter.fillRect(canvas, QColor("#e2ebe7"));
    painter.fillRect(plot, QColor("#f3f6ef"));
    for (double x = std::ceil(bounds.left() / step) * step; x <= bounds.right(); x += step) {
        const double px = projection.map(QPointF(x, 0)).x();
        const double lon = std::remainder(x, 360.);
        painter.setPen(grid);
        painter.drawLine(QPointF(px, plot.top() - 3), QPointF(px, plot.bottom()));
        painter.setPen(ink);
        painter.drawText(QRectF(px - 50, 0, 100, plot.top() - 2), Qt::AlignCenter,
                         QString::number(std::abs(lon), 'f', precision) + (lon < 0 ? "°W" : "°E"));
    }
    for (double y = std::ceil(std::max(-90., bounds.top()) / step) * step;
         y <= std::min(90., bounds.bottom()); y += step) {
        const double py = projection.map(QPointF(0, y)).y();
        painter.setPen(grid);
        painter.drawLine(QPointF(plot.left() - 3, py), QPointF(plot.right(), py));
        painter.save();
        painter.setPen(ink);
        painter.translate(plot.left() * .5, py);
        painter.rotate(-90.);
        painter.drawText(QRectF(-45, -10, 90, 20), Qt::AlignCenter,
                         QString::number(std::abs(y), 'f', precision) + (y < 0 ? "°N" : "°S"));
        painter.restore();
    }
    const double wrap = std::round((bounds.center().x() - anchor.x()) / 360.) * 360.;
    const auto p = projection.map(anchor + QPointF(wrap, 0));
    painter.setPen(QPen(marker, 2));
    if (p.x() >= plot.left() && p.x() <= plot.right()) {
        painter.drawLine(QPointF(p.x(), plot.top() - 7), QPointF(p.x(), plot.top()));
        painter.drawLine(QPointF(p.x(), plot.bottom()), QPointF(p.x(), plot.bottom() + 7));
    }
    if (p.y() >= plot.top() && p.y() <= plot.bottom()) {
        painter.drawLine(QPointF(plot.left() - 7, p.y()), QPointF(plot.left(), p.y()));
        painter.drawLine(QPointF(plot.right(), p.y()), QPointF(plot.right() + 7, p.y()));
    }
    painter.save();
    painter.setClipRect(plot);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.drawEllipse(p, 7, 7);
    painter.drawLine(p - QPointF(12, 0), p + QPointF(12, 0));
    painter.drawLine(p - QPointF(0, 12), p + QPointF(0, 12));
    painter.restore();
}
}

// 控制点来自参考场景的已知经纬度。海图从源图读取自己的沉船几何，两者共用宿主相机。
class OverlayCanvas final : public QWidget {
public:
    // 渲染状态只保留编译后的单元、显示设置和宿主相机。
    OverlayCanvas(std::shared_ptr<const enc::qt::ChartOverlay> overlay, enc::GeoPoint anchor,
                  double scale, QLabel* hit, QWidget* parent)
        : QWidget(parent), overlay_(std::move(overlay)), anchor_(anchor.lon, -anchor.lat),
          initialScale_(scale), hit_(hit)
    {
        setObjectName("overlayCanvas");
        setMinimumSize(340, 240);
        setCursor(Qt::OpenHandCursor);
        settings_.safetyContour = settings_.safetyDepth = 10;
        // 收起独立测深和可选地名，沉船图示自身仍保留其 3.1 米标注。
        settings_.showSoundings = false;
        settings_.textGroups.clear();
        resetCamera();
    }

    // 切换只影响绘制和命中，两次切换之间始终保留当前相机。
    void setLayerVisible(bool visible)
    {
        layerVisible_ = visible;
        hit_->clear();
        update();
    }

    // 用户可以从任意位置恢复同一参考比例尺和中心。
    void resetCamera()
    {
        center_ = anchor_;
        pixelsPerDegree_ = scalePerDegree(center_.y(), logicalDpiX()) / initialScale_;
        hit_->clear();
        update();
    }

protected:
    // 先绘制宿主底图，再在可绘区域合成透明海图。
    void paintEvent(QPaintEvent*) override
    {
        const auto view = frame();
        QPainter painter(this);
        drawBasemap(painter, rect(), view, anchor_);
        if (layerVisible_)
            overlay_->paint(painter, view, settings_);
    }

    // 记录按下时的相机和手势原点，用于稳定的拖动。
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        press_ = event->localPos();
        pressCenter_ = center_;
        dragging_ = false;
        setCursor(Qt::ClosedHandCursor);
    }

    // 小于桌面拖动阈值的轻微抖动仍按点击处理。
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (event->buttons() & Qt::LeftButton)
            dragTo(event->localPos());
    }

    // 点击和绘制读取相同的视口，小于鼠标移动阈值时才查询要素。
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton)
            return;
        setCursor(Qt::OpenHandCursor);
        const auto screen = event->localPos();
        dragTo(screen);
        if (dragging_ || !layerVisible_)
            return;
        QStringList records;
        for (const auto& hit : overlay_->featuresAt(screen, frame(), logicalDpiX(), settings_))
            records << QStringLiteral("%1 #%2").arg(QString::fromStdString(hit.feature.objectClass)).arg(hit.feature.recordId);
        hit_->setText(records.isEmpty() ? tr("此处未命中海图要素") : records.join(QStringLiteral("  ·  ")));
    }

    // 鼠标下的地理位置在滚轮缩放前后保持不动。
    void wheelEvent(QWheelEvent* event) override
    {
        const double steps = event->pixelDelta().y() ? event->pixelDelta().y() / 80. : event->angleDelta().y() / 120.;
        if (steps == 0)
            return;
        const auto screen = event->position();
        const auto fixed = frame().worldToScreen.inverted().map(screen);
        pixelsPerDegree_ = std::clamp(pixelsPerDegree_ * std::pow(1.35, steps), 20., 10000000.);
        moveCenter(fixed - (screen - QRectF(rect()).center()) / pixelsPerDegree_);
        event->accept();
    }

private:
    // 使用当前画布的逻辑像素尺寸；窗口大小变化无需通知或重建海图对象。
    enc::qt::OverlayFrame frame() const
    {
        const QRectF canvas(rect());
        const QPointF origin = canvas.center() - center_ * pixelsPerDegree_;
        QTransform transform(pixelsPerDegree_, 0, 0, pixelsPerDegree_, origin.x(), origin.y());
        return {transform, canvas.adjusted(24, 24, -24, -24), scalePerDegree(center_.y(), logicalDpiX()) / pixelsPerDegree_};
    }

    // 按住左键平移可在松开时补上系统合并掉的最后一次移动。
    void dragTo(const QPointF& screen)
    {
        const auto delta = screen - press_;
        if (!dragging_ && delta.manhattanLength() < QApplication::startDragDistance())
            return;
        dragging_ = true;
        moveCenter(pressCenter_ - delta / pixelsPerDegree_);
    }

    // 限制纬度范围，并让经度沿国际日期线连续回绕。
    void moveCenter(const QPointF& center)
    {
        center_ = {std::remainder(center.x(), 360.), std::clamp(center.y(), -90., 90.)};
        hit_->clear();
        update();
    }

    std::shared_ptr<const enc::qt::ChartOverlay> overlay_;
    QPointF anchor_, center_, press_, pressCenter_;
    double initialScale_, pixelsPerDegree_ = 0;
    QLabel* hit_;
    enc::DepthDisplaySettings settings_;
    bool layerVisible_ = true, dragging_ = false;
};

// 窗口立即可见；读完源单元后才创建画布和启用交互。
OverlayScene::OverlayScene(const enc::Cell& cell, enc::GeoPoint anchor, double scale,
                           QThreadPool& workers, QWidget* parent)
    : QDialog(parent), cancelled_(std::make_shared<std::atomic_bool>(false))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("overlayScene");
    setWindowTitle(tr("底图叠加 · 沉船 #352"));
    resize(930, 670);
    auto* layout = new QVBoxLayout(this);
    auto* bar = new QHBoxLayout;
    visible_ = new QCheckBox(tr("显示海图层"), this);
    visible_->setObjectName("overlayVisible");
    visible_->setChecked(true);
    visible_->setEnabled(false);
    bar->addWidget(visible_);
    auto* reset = new QPushButton(tr("定位沉船"), this);
    reset->setEnabled(false);
    bar->addWidget(reset);
    bar->addStretch();
    bar->addWidget(new QLabel(tr("%1  ·  第 %2 版  ·  更新 %3")
        .arg(QString::fromStdString(cell.id)).arg(cell.edition).arg(cell.update), this));
    layout->addLayout(bar);
    auto* progress = new QLabel(tr("正在读取海图…"), this);
    progress->setAlignment(Qt::AlignCenter);
    layout->addWidget(progress, 1);
    layout->addWidget(new QLabel(tr("红色刻度标记底图控制点 %1°W，%2°N。拖动平移，滚轮缩放，点击查看海图要素。")
        .arg(-anchor.lon, 0, 'f', 7).arg(anchor.lat, 0, 'f', 7), this));
    auto* hit = new QLabel(this);
    hit->setObjectName("overlayHit");
    hit->setTextFormat(Qt::PlainText);
    hit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    hit->setTextInteractionFlags(Qt::TextSelectableByMouse);
    hit->setMinimumHeight(hit->fontMetrics().height());
    layout->addWidget(hit);
    connect(reset, &QPushButton::clicked, this, &OverlayScene::resetView);
    using Read = std::pair<std::shared_ptr<const enc::qt::ChartOverlay>, std::string>;
    auto* watcher = new QFutureWatcher<Read>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [=] {
        watcher->deleteLater();
        const auto result = watcher->result();
        if (!result.first) {
            progress->setText(tr("无法读取海图：%1").arg(QString::fromStdString(result.second)));
            return;
        }
        canvas_ = new OverlayCanvas(result.first, anchor, scale, hit, this);
        layout->insertWidget(1, canvas_, 1);
        delete progress;
        visible_->setEnabled(true);
        reset->setEnabled(true);
        connect(visible_, &QCheckBox::toggled, canvas_, &OverlayCanvas::setLayerVisible);
    });
    watcher->setFuture(QtConcurrent::run(&workers, [cell, token = cancelled_]() -> Read {
        const auto chart = enc::readDayChart(cell, [token] { return token->load(); });
        if (!chart.error.empty() || token->load())
            return {nullptr, chart.error};
        return {std::make_shared<enc::qt::ChartOverlay>(cell, chart), {}};
    }));
}

// 停止已失去窗口的读取，工作线程仅访问自己的输入快照。
OverlayScene::~OverlayScene()
{
    cancelled_->store(true);
}

// 重新打开场景和定位按钮复用同一规则。
void OverlayScene::resetView()
{
    visible_->setChecked(true);
    if (canvas_)
        canvas_->resetCamera();
}
