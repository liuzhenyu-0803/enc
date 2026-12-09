// 多图幅场景独立的串行任务队列，只在界面线程发布与当前相机匹配的帧。
#include "quilt_scene_layer.h"
#include "overlay_canvas.h"
#include "senc_build_settings.h"
#include <enc/catalog.h>
#include <QFutureWatcher>
#include <QLabel>
#include <QVariant>
#include <QtConcurrentRun>

// 一次场景持有自己的覆盖索引和解码缓存。后台任务完成前独立持有其生命周期。
struct QuiltSceneLayer::Worker {
    std::shared_ptr<const enc::Catalog> catalog;
    std::shared_ptr<enc::qt::QuiltOverlay> overlay;
};

// 一次事件循环内的连续操作合并后，再于后台准备最新相机。
QuiltSceneLayer::QuiltSceneLayer(std::shared_ptr<const enc::Catalog> catalog, QThreadPool& workers, QLabel* status, OverlayCanvas* canvas)
    : QObject(canvas), worker_(std::make_shared<Worker>()), workers_(workers), status_(status), canvas_(canvas)
{
    worker_->catalog = std::move(catalog);
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &QuiltSceneLayer::start);
    showStatus(true);
}

// 窗口关闭时使后台任务尽快退出；工作线程不访问已销毁的窗口。
QuiltSceneLayer::~QuiltSceneLayer()
{
    if (active_)
        active_->store(true);
}

// 相机请求在手势处触发；已有同一帧的请求或结果均可直接复用。
void QuiltSceneLayer::request(const enc::qt::OverlayFrame& frame)
{
    if (latest_ && latest_->worldToScreen == frame.worldToScreen && latest_->screenRect == frame.screenRect &&
        latest_->scaleDenominator == frame.scaleDenominator)
        return;
    latest_ = frame;
    if (active_)
        active_->store(true);
    else if (!timer_.isActive())
        timer_.start(0);
    showStatus(true);
}

// 关层后不绘制也不点选，保留已解码图幅以供下次开启时复用。
void QuiltSceneLayer::clear()
{
    timer_.stop();
    latest_.reset();
    if (active_)
        active_->store(true);
    const auto stats = published_.stats;
    published_ = {};
    published_.stats = stats;
    showStatus(false);
}

// 每个窗口独立串行访问缓存，相机变化只覆盖待做请求，无需积压历史帧。
void QuiltSceneLayer::start()
{
    if (!latest_ || active_)
        return;
    const auto frame = *latest_;
    const auto token = std::make_shared<std::atomic_bool>(false);
    active_ = token;
    using Result = std::pair<std::shared_ptr<const enc::qt::QuiltOverlay>, enc::qt::ViewportCharts>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        watcher->deleteLater();
        active_.reset();
        if (token->load()) {
            if (latest_)
                start();
            return;
        }
        auto result = watcher->result();
        overlay_ = std::move(result.first);
        published_ = std::move(result.second);
        showStatus(false);
        canvas_->quiltFramePublished();
    });
    const double dpi=canvas_->physicalDpiX();
    watcher->setFuture(QtConcurrent::run(&workers_, [worker = worker_, frame, token, dpi, build=sencBuildSettings(*canvas_)]() -> Result {
        if (token->load())
            return {};
        if (!worker->overlay)
            worker->overlay = std::make_shared<enc::qt::QuiltOverlay>(worker->catalog,build);
        return {worker->overlay, worker->overlay->prepare(frame, [token] { return token->load(); },
                                                         OverlayCanvas::referenceSettings(),dpi)};
    }));
}

// 状态与已发布帧同步，等待选图时明确标示，读取问题保留原始单元信息。
void QuiltSceneLayer::showStatus(bool pending)
{
    if (pending && status_->property("pending").toBool())
        return;
    QStringList cells;
    for (const auto& layer : published_.layers)
        cells << QString::fromStdString(worker_->catalog->cells.at(layer.patch.index).id);
    const auto decodes = static_cast<qulonglong>(published_.stats.decodes);
    const auto hits = static_cast<qulonglong>(published_.stats.hits);
    status_->setProperty("pending", pending);
    status_->setProperty("cells", cells);
    status_->setProperty("decodes", decodes);
    status_->setProperty("hits", hits);
    status_->setProperty("scale", published_.viewport.scale);
    const auto summary = !latest_ && !pending ? tr("海图层已关闭") : pending ? tr("正在选图…")
        : cells.isEmpty() ? tr("本帧无海图覆盖") : tr("本帧图幅 %1").arg(cells.join(QStringLiteral("、")));
    auto line = tr("%1    累计解码 %2 次    缓存命中 %3 次").arg(summary).arg(decodes).arg(hits);
    if (!pending && latest_)
        line.prepend(tr("1:%1    ").arg(qRound(latest_->scaleDenominator)));
    QStringList errors;
    for (const auto& error : published_.errors)
        errors << QString::fromStdString(error);
    if (!errors.isEmpty())
        line += tr("    读取问题 %1 项").arg(errors.size());
    status_->setToolTip(errors.join('\n'));
    status_->setText(line);
}

// SDK 只使用当前比例尺有效且与新视口相交的已发布覆盖。
void QuiltSceneLayer::paint(QPainter& painter, const enc::qt::OverlayFrame& frame,
                           const enc::DepthDisplaySettings& settings) const
{
    if (overlay_)
        overlay_->paint(painter, frame, published_, settings);
}

// 查询与 paint 共用显示设置、当前宿主帧和已发布的图幅掩膜。
std::vector<enc::qt::FeatureHit> QuiltSceneLayer::featuresAt(const QPointF& point, const enc::qt::OverlayFrame& frame,
                                                            double dpi, const enc::DepthDisplaySettings& settings) const
{
    if (overlay_)
        return overlay_->featuresAt(point, frame, published_, dpi, settings);
    return {};
}
