// 真窗口的相机响应和详图发布时间均取实际绘制结束信号，避免将截图计入帧耗时。
#pragma once

#include <enc/qt/map_view.h>
#include "../sdk/qt/portrayal_profile.h"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonObject>
#include <QJsonArray>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <vector>

namespace route_probe {
namespace profile = enc::qt::profile;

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
    explicit FrameClock(enc::qt::MapView& view, bool profileStops = false) : map(view), profileStops_(profileStops)
    {
        clock_.start();
        connect(&map, &enc::qt::MapView::depthDisplayChanged, this, [this] { ++published_; });
        connect(&map, &enc::qt::MapView::coverageFramePainted, this, [this] { hasCoverage_ = true; });
        connect(&map, &enc::qt::MapView::chartFramePainted, this, [this] {
            const auto submitted = profile::frame ? profile::Clock::now() : profile::Time{};
            if (map.gpuRenderingEnabled()) {
                auto* context = QOpenGLContext::currentContext();
                if (!context) syncFailed_ = true;
                else context->functions()->glFinish();
            }
            const auto finished = profile::frame ? profile::Clock::now() : profile::Time{};
            const double time = now();
            const bool current = detailAt < 0 && published_ > previous_ && !map.frameSafetyContours().empty();
            if (profile::frame && detailAt < 0) {
                samples_.push_back({std::move(sample_), submitted, finished, current});
                sample_ = {};
            }
            if (hasCoverage_ && coverageAt < 0) coverageAt = time;
            if (time >= since_ && firstAt < 0) firstAt = time;
            if (current)
                detailAt = time;
            if (loop_ && finished_()) loop_->quit();
        });
    }

    // 新输入在主线程同步发起，此后旧相机的工作由正常主窗口的取消逻辑丢弃。
    double begin(bool stop = false)
    {
        profile::frame = nullptr;
        if (profileStops_ && stop) {
            samples_.clear();
            sample_ = {};
            profile::frame = &sample_;
            input_ = profile::Clock::now();
        }
        previous_ = published_;
        firstAt = detailAt = -1;
        since_ = now();
        return since_;
    }

    // 探针只在本相机请求到其详图之间借用 GUI 线程计数器。
    ~FrameClock() override { profile::frame = nullptr; }

    // 在停靠点绘图完成后才构造 JSON，让序列化远离首帧和后台发布之间的计时区间。
    QJsonArray frameProfile() const
    {
        QJsonArray records;
        if (!profileStops_) return records;
        const char* const names[] = {"water","unsurveyed","land","coast","dashed_coast","radar_coast",
            "low_accuracy_coast","contour","dashed_contour","sounding","navigation","hazard","lookup","seabed_boundary"};
        static_assert(std::size(names) == std::tuple_size<decltype(sample_.styles)>::value);
        for (const auto& entry : samples_) {
            const auto& sample = entry.data;
            require(sample.paintStart != profile::Time{}, "missing start of profiled chart paint");
            QJsonObject styles, classes;
            const auto measured = [](const profile::ItemTime& t) {
                return QJsonObject{{"count",t.count},{"ms",t.ms}};
            };
            for (size_t i=0; i<sample.styles.size(); ++i)
                if (sample.styles[i].count) styles[names[i]] = measured(sample.styles[i]);
            for (const auto& item : sample.objects)
                classes[QString::fromStdString(item.first)] = measured(item.second);
            QJsonObject frame{{"latest",entry.latest},{"paint_start_ms",profile::milliseconds(input_,sample.paintStart)},
                {"label_hits",sample.labelHits},{"label_builds",measured(sample.labelBuilds)},
                {"end_ms",profile::milliseconds(input_,entry.ended)},
                {"paint_ms",profile::milliseconds(sample.paintStart,entry.submitted)},{"prepare_ms",sample.prepareMs},
                {"draw_ms",sample.drawMs},{"finish_ms",map.gpuRenderingEnabled() ?
                    profile::milliseconds(entry.submitted,entry.ended) : 0.0},{"styles",styles},{"objects",classes}};
            if (entry.latest) {
                const auto& read = sample.read;
                require(read.started != profile::Time{}, "missing worker timings for published frame");
                frame["worker_start_ms"] = profile::milliseconds(input_,read.started);
                frame["worker_end_ms"] = profile::milliseconds(input_,read.ended);
                frame["plan_ms"] = read.planMs;
                frame["load_ms"] = read.loadMs;
                frame["publish_ms"] = sample.publishMs;
            }
            records.append(frame);
        }
        require(!records.isEmpty() && samples_.back().latest, "missing final paint in stop profile");
        return records;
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
    // 所有时点使用单调时钟；分组计时为每个绘图调用在 CPU 线程上的经过时间。
    struct Sample { profile::Frame data; profile::Time submitted, ended; bool latest; };
    bool profileStops_;
    profile::Time input_;
    profile::Frame sample_;
    std::vector<Sample> samples_;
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
