// 用宿主绘制经纬网和控制点，将同一帧的地理变换交给单元叠加层和点选。
#include "overlay_scene.h"
#include "overlay_basemap.h"
#include <enc/day_chart.h>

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

// 控制点来自参考场景的已知经纬度。海图从源图读取自己的沉船几何，两者共用宿主相机。
class OverlayCanvas final : public QWidget {
public:
    // 渲染状态只保留编译后的单元、显示设置和宿主相机。
    OverlayCanvas(std::shared_ptr<const enc::qt::ChartOverlay> overlay, enc::GeoPoint anchor,
                  double scale, enc::qt::OverlayProjection projection, QLabel* hit, QWidget* parent)
        : QWidget(parent), overlay_(std::move(overlay)), basemap_(projection, anchor),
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
        atInitialView_ = true;
        center_ = basemap_.initialCenter();
        pixelsPerUnit_ = basemap_.initialZoom(plotRect(), initialScale_, logicalDpiX());
        hit_->clear();
        update();
    }

protected:
    // 初次布局和重新定位时让控制点适合真实可绘面积，手动操作后保持相机缩放。
    void resizeEvent(QResizeEvent*) override
    {
        if (atInitialView_)
            resetCamera();
    }

    // 先绘制宿主底图，再在可绘区域合成透明海图。
    void paintEvent(QPaintEvent*) override
    {
        const auto view = frame();
        QPainter painter(this);
        basemap_.paint(painter, rect(), view);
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
        const double perUnit = 360. / basemap_.period();
        pixelsPerUnit_ = std::clamp(pixelsPerUnit_ * std::pow(1.35, steps),
                                    std::max(20., plotRect().width() / 720.) * perUnit, 10000000. * perUnit);
        moveCenter(fixed - (screen - QRectF(rect()).center()) / pixelsPerUnit_);
        event->accept();
    }

private:
    // 经纬网标签与控制点刻度位于海图绘制区外。
    QRectF plotRect() const { return QRectF(rect()).adjusted(24, 24, -24, -24); }

    // 使用当前画布的逻辑像素尺寸；窗口大小变化无需通知或重建海图对象。
    enc::qt::OverlayFrame frame() const
    {
        const QRectF canvas(rect());
        const QPointF origin = canvas.center() - center_ * pixelsPerUnit_;
        QTransform transform(pixelsPerUnit_, 0, 0, pixelsPerUnit_, origin.x(), origin.y());
        return {transform, plotRect(), basemap_.scaleAt(center_.y(), logicalDpiX()) / pixelsPerUnit_};
    }

    // 按住左键平移可在松开时补上系统合并掉的最后一次移动。
    void dragTo(const QPointF& screen)
    {
        const auto delta = screen - press_;
        if (!dragging_ && delta.manhattanLength() < QApplication::startDragDistance())
            return;
        dragging_ = true;
        moveCenter(pressCenter_ - delta / pixelsPerUnit_);
    }

    // 限制纬度范围，并让经度沿国际日期线连续回绕。
    void moveCenter(const QPointF& center)
    {
        atInitialView_ = false;
        center_ = basemap_.boundedCenter(center);
        hit_->clear();
        update();
    }

    std::shared_ptr<const enc::qt::ChartOverlay> overlay_;
    OverlayBasemap basemap_;
    QPointF center_, press_, pressCenter_;
    double initialScale_, pixelsPerUnit_ = 0;
    QLabel* hit_;
    enc::DepthDisplaySettings settings_;
    bool layerVisible_ = true, dragging_ = false, atInitialView_ = true;
};

// 窗口立即可见；读完源单元后才创建画布和启用交互。
OverlayScene::OverlayScene(const enc::Cell& cell, enc::GeoPoint anchor, double scale, enc::qt::OverlayProjection projection,
                           QThreadPool& workers, QWidget* parent)
    : QDialog(parent), projection_(projection), cancelled_(std::make_shared<std::atomic_bool>(false))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("overlayScene");
    const bool mercator = projection == enc::qt::OverlayProjection::WebMercator;
    setWindowTitle(mercator ? tr("Web Mercator · 港图三点对照") : tr("底图叠加 · 沉船 #352"));
    resize(930, 670);
    auto* layout = new QVBoxLayout(this);
    auto* bar = new QHBoxLayout;
    visible_ = new QCheckBox(tr("显示海图层"), this);
    visible_->setObjectName("overlayVisible");
    visible_->setChecked(true);
    visible_->setEnabled(false);
    bar->addWidget(visible_);
    auto* reset = new QPushButton(mercator ? tr("定位三个控制点") : tr("定位沉船"), this);
    reset->setEnabled(false);
    bar->addWidget(reset);
    bar->addStretch();
    bar->addWidget(new QLabel(tr("%1  ·  第 %2 版  ·  更新 %3")
        .arg(QString::fromStdString(cell.id)).arg(cell.edition).arg(cell.update), this));
    layout->addLayout(bar);
    auto* progress = new QLabel(tr("正在读取海图…"), this);
    progress->setAlignment(Qt::AlignCenter);
    layout->addWidget(progress, 1);
    const auto guide = mercator
        ? tr("底图刻度：红色为沉船 #352，绿色为 12 号灯浮标，紫色为 15.2 米安全等深线。关闭海图可看十字标位。")
        : tr("红色刻度标记底图控制点 %1°W，%2°N。拖动平移，滚轮缩放，点击查看海图要素。")
              .arg(-anchor.lon, 0, 'f', 7).arg(anchor.lat, 0, 'f', 7);
    auto* legend = new QLabel(guide, this);
    legend->setWordWrap(true);
    layout->addWidget(legend);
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
        canvas_ = new OverlayCanvas(result.first, anchor, scale, projection, hit, this);
        layout->insertWidget(1, canvas_, 1);
        delete progress;
        visible_->setEnabled(true);
        reset->setEnabled(true);
        connect(visible_, &QCheckBox::toggled, canvas_, &OverlayCanvas::setLayerVisible);
    });
    watcher->setFuture(QtConcurrent::run(&workers, [cell, projection, token = cancelled_]() -> Read {
        const auto chart = enc::readDayChart(cell, [token] { return token->load(); });
        if (!chart.error.empty() || token->load())
            return {nullptr, chart.error};
        return {std::make_shared<enc::qt::ChartOverlay>(cell, chart, projection), {}};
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
