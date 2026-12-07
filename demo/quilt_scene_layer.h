// 多图幅宿主的异步帧请求、缓存统计及已发布图层。
#pragma once

#include <enc/qt/quilt_overlay.h>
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
    void request(const enc::qt::OverlayFrame& frame);
    // 隐藏时立即作废所有旧结果。
    void clear();
    // 绘制和点选始终使用同一次发布，掩膜与比例尺有效性由 SDK 判断。
    void paint(QPainter& painter, const enc::qt::OverlayFrame& frame, const enc::DepthDisplaySettings& settings) const;
    std::vector<enc::qt::FeatureHit> featuresAt(const QPointF& point, const enc::qt::OverlayFrame& frame,
                                               double dpi, const enc::DepthDisplaySettings& settings) const;

private:
    // 启动当前最新的相机，一个窗口同时最多有一个正在运行的请求。
    void start();
    // 发布本帧的可见单元、真实累计解码次数及读取问题。
    void showStatus(bool pending);
    struct Worker;
    std::shared_ptr<Worker> worker_;
    std::shared_ptr<const enc::qt::QuiltOverlay> overlay_;
    std::shared_ptr<std::atomic_bool> active_;
    enc::qt::ViewportCharts published_;
    std::optional<enc::qt::OverlayFrame> latest_;
    QTimer timer_;
    QThreadPool& workers_;
    QLabel* status_;
    OverlayCanvas* canvas_;
};
