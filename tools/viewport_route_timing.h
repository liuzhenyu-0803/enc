// 真窗口的相机响应和详图发布时间均取实际绘制结束信号，避免将截图计入帧耗时。
#pragma once

#include <enc/qt/map_view.h>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <vector>

namespace route_probe {

// 测量前置条件或地理控制点失败时以非零状态退出。
inline void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

// 最近秩分位数保留真实采样值，便于多次独立启动后核对。
inline QJsonObject distribution(std::vector<double> times)
{
    require(!times.empty(), "no measured frames");
    std::sort(times.begin(), times.end());
    const auto percentile = [&](double fraction) {
        return times.at(static_cast<std::size_t>(std::ceil(fraction * times.size())) - 1);
    };
    return {{"n", int(times.size())}, {"p50", percentile(.5)}, {"p95", percentile(.95)}, {"max", times.back()}};
}

// 相机请求后可能先重画旧图层，等后台完成后才出现属于新相机的完整详图。
class FrameClock final : public QObject {
public:
    explicit FrameClock(enc::qt::MapView& view) : map(view)
    {
        clock_.start();
        connect(&map, &enc::qt::MapView::depthDisplayChanged, this, [this] { ++published_; });
        connect(&map, &enc::qt::MapView::coverageFramePainted, this, [this] { hasCoverage_ = true; });
        connect(&map, &enc::qt::MapView::chartFramePainted, this, [this] {
            if (map.gpuRenderingEnabled()) {
                auto* context = QOpenGLContext::currentContext();
                if (!context) syncFailed_ = true;
                else context->functions()->glFinish();
            }
            const double time = now();
            if (hasCoverage_ && coverageAt < 0) coverageAt = time;
            if (time >= since_ && firstAt < 0) firstAt = time;
            if (published_ > previous_ && detailAt < 0 && !map.frameSafetyContours().empty())
                detailAt = time;
            if (loop_ && finished_()) loop_->quit();
        });
    }

    // 新输入在主线程同步发起，此后旧相机的工作由正常主窗口的取消逻辑丢弃。
    double begin()
    {
        previous_ = published_;
        firstAt = detailAt = -1;
        since_ = now();
        return since_;
    }

    // 等待实际绘制而非固定睡眠。定时器只负责在渲染、数据或图形环境异常时退出。
    void wait(std::function<bool()> done)
    {
        if (!done()) {
            QEventLoop events;
            QTimer timeout;
            timeout.setSingleShot(true);
            connect(&timeout, &QTimer::timeout, &events, &QEventLoop::quit);
            loop_ = &events;
            finished_ = done;
            timeout.start(30000);
            events.exec();
            loop_ = nullptr;
            finished_ = {};
        }
        require(done(), "timed out waiting for a window frame");
        require(!syncFailed_, "missing OpenGL context at chart completion");
    }

    enc::qt::MapView& map;
    double coverageAt = -1, firstAt = -1, detailAt = -1;

private:
    // 单调时钟只在同一进程内计算差值，单位为毫秒。
    double now() const { return clock_.nsecsElapsed() * 1e-6; }
    QElapsedTimer clock_;
    QEventLoop* loop_ = nullptr;
    std::function<bool()> finished_;
    int previous_ = 0, published_ = 0;
    double since_ = 0;
    bool hasCoverage_ = false, syncFailed_ = false;
};
} // namespace route_probe
