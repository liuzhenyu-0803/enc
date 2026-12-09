// 在后台规划和读取，在 GUI 线程仅发布仍对应当前目录、比例尺和视口的结果。
#include "main_window.h"
#include "../sdk/qt/portrayal_profile.h"
#include <enc/qt/map_view.h>
#include <enc/qt/viewport_charts.h>

#include <QAction>
#include <QFutureWatcher>
#include <QLabel>
#include <QTimer>
#include <QtConcurrentRun>

using namespace enc::qt;

// 清空当前帧，并取消仍在排队的视口或邻近单元预读。
void MainWindow::clearDayChart()
{
    clearFeaturePick();
    if (dayCancellation_)
        dayCancellation_->store(true);
    dayCancellation_.reset();
    dayStatus_->clear();
    viewportStats_->clear();
    map_->clearQuiltFrame();
}

// 每个窗口最多维持一个活动的出图工作；连续拖动只留最后一个待处理视口。
void MainWindow::requestViewport()
{
    if (!catalog_ || catalog_->cells.empty())
        return;
    if (!dayAction_->isChecked()) {
        clearDayChart();
        return;
    }
    if (dayCancellation_)
        dayCancellation_->store(true);
    dayCancellation_ = std::make_shared<std::atomic_bool>(false);
    dayStatus_->setText(tr("正在按视口选择海图…"));
    if (!drawing_)
        startViewport();
}

// 读取与错误回补都在 SDK 完成；新相机优先于尚未开始的预读。
void MainWindow::startViewport()
{
    const auto token = dayCancellation_;
    const auto catalog = catalog_;
    const auto quilt = quilt_;
    const auto view = map_->viewport();
    const auto cache = chartCache_;
    const auto timing = profile::frame ? std::make_shared<profile::Read>() : nullptr;
    drawing_ = true;
    auto* watcher = new QFutureWatcher<std::shared_ptr<ViewportCharts>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token, view, catalog, quilt, cache, timing] {
        watcher->deleteLater();
        drawing_ = false;
        if (token != dayCancellation_) {
            if (dayCancellation_)
                startViewport();
            return;
        }
        auto frame = watcher->result();
        QStringList ids, errors;
        for (const auto& layer : frame->layers)
            ids.append(QString::fromStdString(catalog->cells.at(layer.patch.index).id));
        for (const auto& error : frame->errors)
            errors.append(QString::fromStdString(error));
        // 有效单元继续显示；只有错误且无法补图时可在覆盖概览中查看位置。
        const auto publishStart = timing ? profile::Clock::now() : profile::Time{};
        if (ids.isEmpty() && !errors.isEmpty())
            map_->clearQuiltFrame();
        else
            map_->setQuiltFrame(std::move(frame->layers),frame->referenceScale);
        if (timing && profile::frame) {
            profile::frame->read = *timing;
            profile::frame->publishMs = profile::milliseconds(publishStart);
        }
        QString description = ids.isEmpty() ? tr("当前视口没有可显示的海图。")
            : tr("正在显示 %1 的海图。").arg(ids.join(QStringLiteral("、")));
        if (!ids.isEmpty() && !frame->hasDayFeatures)
            description = tr("%1 未包含可绘制的海图要素。").arg(ids.join(QStringLiteral("、")));
        if (!errors.isEmpty())
            description += "\n" + errors.join("\n") + tr("\n可按 F5 刷新目录重试。");
        dayStatus_->setText(description);
        showCacheStats(view.scale, frame->stats);
        if (frame->prefetch.empty())
            return;
        // 等视口稳定后才预读，当前可见帧已经发布；下一次输入立即取消此批请求。
        QTimer::singleShot(160, this, [this, token, view, catalog, quilt, cache,
                                      nearby = std::move(frame->prefetch)] {
            if (token != dayCancellation_)
                return;
            auto* worker = new QFutureWatcher<ChartCacheStats>(this);
            connect(worker, &QFutureWatcherBase::finished, this, [this, worker, token, view] {
                worker->deleteLater();
                if (token == dayCancellation_)
                    showCacheStats(view.scale, worker->result());
            });
            worker->setFuture(QtConcurrent::run(&workers_, [token, catalog, quilt, cache, nearby] {
                const auto cancelled = [token] { return token->load(); };
                for (const int index : nearby) {
                    if (cancelled())
                        break;
                    cache->prefetch(catalog->cells.at(index), quilt->referenceLongitude(index), cancelled);
                }
                return cache->stats();
            }));
        });
    });
    watcher->setFuture(QtConcurrent::run(&workers_, [token, catalog, quilt, view, cache, timing] {
        profile::ReadingScope scope(timing.get());
        if (timing) timing->started = profile::Clock::now();
        auto result = std::make_shared<ViewportCharts>(readViewportCharts(*catalog, *quilt, view, *cache,
                                                                    [token] { return token->load(); }));
        if (timing) timing->ended = profile::Clock::now();
        return result;
    }));
}

// 分别展示已解析单元的缓存预算和复用计数，便于原位核对往返平移。
void MainWindow::showCacheStats(double scale, const ChartCacheStats& stats)
{
    constexpr double mib = 1024.0 * 1024.0;
    QString summary = tr("视口比例尺约 1:%1\n解码 %2 次（含预读 %3）　命中 %4 次\n"
                         "缓存 %5 幅　%6 / %7 MiB")
        .arg(qRound64(scale)).arg(stats.decodes).arg(stats.prefetchDecodes).arg(stats.hits)
        .arg(stats.entries).arg(stats.bytes / mib, 0, 'f', 1).arg(stats.budgetBytes / mib, 0, 'f', 0);
    if (stats.frameBytes)
        summary += tr("\n活动画面另持有 %1 MiB").arg(stats.frameBytes / mib, 0, 'f', 1);
    viewportStats_->setText(summary);
}
