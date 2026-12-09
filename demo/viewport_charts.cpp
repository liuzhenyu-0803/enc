// 在串行后台准备原生拼图。GUI 线程只发布仍与当前目录和相机匹配的帧。
#include "main_window.h"
#include "../sdk/qt/portrayal_profile.h"
#include <enc/gl/chart_quilt_layer.h>
#include <enc/qt/map_view.h>
#include <QAction>
#include <QFutureWatcher>
#include <QLabel>
#include <QTimer>
#include <QtConcurrentRun>

namespace {
struct Prepared {
    std::shared_ptr<const enc::gl::ChartQuiltFrame> frame;
    enc::gl::QuiltCacheStats stats;
    QString error;
};
}

// 清空当前帧和原生拾取，取消排队的解码与预读。
void MainWindow::clearDayChart()
{
    clearFeaturePick();
    if (dayCancellation_) dayCancellation_->store(true);
    dayCancellation_.reset();
    preparedStatus_.clear();
    dayStatus_->clear();
    viewportStats_->clear();
    map_->clearQuiltFrame();
}

// 每个窗口最多有一个正在进行的视口请求。连续移动只保留最后一次相机。
void MainWindow::requestViewport()
{
    if (!catalog_ || !nativeQuilt_) return;
    if (!dayAction_->isChecked()) {
        clearDayChart();
        showMapNotice(tr("海图图层已隐藏"));
        return;
    }
    showMapNotice({});
    if (dayCancellation_) dayCancellation_->store(true);
    dayCancellation_=std::make_shared<std::atomic_bool>(false);
    preparedStatus_.clear();
    dayStatus_->setText(tr("正在按视口选择海图…"));
    if (!drawing_) startViewport();
}

void MainWindow::startViewport()
{
    const auto token=dayCancellation_;
    const auto layer=nativeQuilt_;
    const auto camera=map_->nativeView();
    const auto timing=enc::qt::profile::frame ? std::make_shared<enc::qt::profile::Read>() : nullptr;
    if (!layer || !token || camera.width<1 || camera.height<1) return;
    drawing_=true;
    auto* watcher=new QFutureWatcher<Prepared>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,token,layer,camera,timing] {
        watcher->deleteLater();
        drawing_=false;
        if (token!=dayCancellation_) {
            if (dayCancellation_) startViewport();
            return;
        }
        const auto accepted=timing ? enc::qt::profile::Clock::now() : enc::qt::profile::Time{};
        const auto ready=watcher->result();
        if (!ready.frame) {
            map_->clearQuiltFrame();
            dayStatus_->setText(ready.error);
            showMapNotice(tr("无法显示此处的海图。请检查本地海图文件。"));
            return;
        }
        QStringList ids,errors;
        for (const auto& cell:ready.frame->visibleCells()) ids.append(QString::fromStdString(cell));
        for (const auto& message:ready.frame->errors())
            errors.append(tr("海图未显示：%1").arg(QString::fromStdString(message)));
        auto description=ids.isEmpty() ? tr("当前视口没有可显示的海图。")
                                      : tr("正在显示 %1 的海图。").arg(ids.join(QStringLiteral("、")));
        if (!errors.isEmpty()) description+="\n"+errors.join("\n")+tr("\n修复本地文件后会自动重读。");
        // 非空帧要等原生提交完成才显示「正在显示」。解码成功无法证明 GL 已绘制。
        if (ids.isEmpty()) {
            dayStatus_->setText(description);
            showMapNotice(errors.isEmpty() ? tr("当前视口没有可显示的海图") : tr("无法显示此处的海图。请检查本地海图文件。"));
        } else preparedStatus_=description;
        map_->setNativeFrame(layer,ready.frame);
        const auto contextError=map_->nativeRenderError();
        if (!contextError.isEmpty()) {
            dayStatus_->setText(tr("原生 OpenGL 无法绘制海图：%1").arg(contextError));
            showMapNotice(tr("海图暂时无法显示。%1").arg(contextError));
        }
        showCacheStats(camera.scaleDenominator,ready.stats);
        if (timing && enc::qt::profile::frame) {
            enc::qt::profile::frame->read=*timing;
            enc::qt::profile::frame->publishMs=enc::qt::profile::milliseconds(accepted);
        }
        QTimer::singleShot(160,this,[this,token,layer,camera,frame=ready.frame] {
            if (token!=dayCancellation_) return;
            auto* prefetch=new QFutureWatcher<enc::gl::QuiltCacheStats>(this);
            connect(prefetch,&QFutureWatcherBase::finished,this,[this,token,camera,prefetch] {
                prefetch->deleteLater();
                if (token==dayCancellation_) showCacheStats(camera.scaleDenominator,prefetch->result());
            });
            prefetch->setFuture(QtConcurrent::run(&workers_,[token,layer,frame] {
                layer->prefetch(*frame,[token]{return token->load();});
                return layer->cacheStats();
            }));
        });
    });
    watcher->setFuture(QtConcurrent::run(&workers_,[token,layer,camera,timing] {
        Prepared result;
        if (timing) timing->started=enc::qt::profile::Clock::now();
        try {
            result.frame=layer->prepare(camera,[token]{return token->load();});
            result.stats=layer->cacheStats();
        } catch (const std::exception& error) {
            result.error=QString::fromUtf8(error.what());
        }
        if (timing) timing->ended=enc::qt::profile::Clock::now();
        return result;
    }));
}

// 展示原生层自身的缓存规模和计数，避免统计已退出日常路径的 Qt 解码缓存。
void MainWindow::showCacheStats(double scale,const enc::gl::QuiltCacheStats& stats)
{
    constexpr double mib=1024.0*1024.0;
    viewportStats_->setText(tr("视口比例尺约 1:%1\n解码 %2 次（含预读 %3）　命中 %4 次\n缓存 %5 幅　%6 / %7 MiB")
        .arg(qRound64(scale)).arg(stats.decodes).arg(stats.prefetchDecodes).arg(stats.hits)
        .arg(stats.entries).arg(stats.bytes/mib,0,'f',1).arg(stats.budgetBytes/mib,0,'f',1));
}
