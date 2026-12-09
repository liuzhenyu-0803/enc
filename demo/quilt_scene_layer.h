// 多图幅宿主的异步帧请求、缓存统计及已发布图层。
#pragma once

#include <enc/gl/chart_quilt_layer.h>
#include <QObject>
#include <QTimer>
#include <atomic>
#include <memory>
#include <optional>

class QLabel;
class QThreadPool;
class OverlayCanvas;

// 界面只保留最新相机请求，单个工作队列独占 SDK 的选图缓存。
class QuiltSceneLayer final : public QObject {
public:
    QuiltSceneLayer(std::shared_ptr<const enc::Catalog> catalog, QThreadPool& workers, QLabel* status, OverlayCanvas* canvas);
    ~QuiltSceneLayer() override;
    // 相机相同的重绘不会重新选图。
    void request(const enc::gl::ChartBaseView& frame);
    // 隐藏时立即作废所有旧结果。
    void clear();
    // 界面线程读取已发布的 SDK 图层与同一相机的只读帧。
    const auto& layer() const { return layer_; }
    const auto& symbols() const { return symbols_; }
    std::shared_ptr<const enc::gl::ChartQuiltFrame> frame(const enc::gl::ChartBaseView& view) const {
        return published_ && published_->matchesView(view) ? published_ : nullptr;
    }

private:
    // 启动当前最新的相机，一个窗口同时最多有一个正在运行的请求。
    void start();
    // 发布本帧的可见单元、真实累计解码次数及读取问题。
    void showStatus(bool pending);
    struct Worker;
    std::shared_ptr<Worker> worker_;
    std::shared_ptr<enc::gl::ChartQuiltLayer> layer_;
    std::shared_ptr<const enc::gl::HazardSymbols> symbols_;
    std::shared_ptr<std::atomic_bool> active_;
    std::shared_ptr<const enc::gl::ChartQuiltFrame> published_;
    enc::gl::QuiltCacheStats stats_;
    QString error_;
    std::optional<enc::gl::ChartBaseView> latest_;
    QTimer timer_;
    QThreadPool& workers_;
    QLabel* status_;
    OverlayCanvas* canvas_;
};
