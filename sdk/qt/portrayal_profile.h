// 真窗口探针只在选定的相机输入期间接收计时；正常绘图不读取时钟。
#pragma once

#include "../gl/frame_profile.h"
#include <array>
#include <chrono>
#include <map>
#include <string>

namespace enc::qt::profile {

using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;

// 同一单调时钟计算主线程、后台工作和显卡同步的经过时间。
inline double milliseconds(Time from, Time to = Clock::now())
{
    return std::chrono::duration<double, std::milli>(to - from).count();
}

// 只将后台实际接受并发布的结果归入对应的新视口。
struct Read {
    Time started, ended;
    double planMs = 0, loadMs = 0;
};

// 按绘制样式及 S-57 对象类分别累计同一批绘制命令。
struct ItemTime {
    int count = 0;
    double ms = 0;
    void add(double duration) { ++count; ms += duration; }
};

// 图层准备、候选精筛、绘制和后台工作分开记录，后台可以和 GUI 绘制重叠。
struct Frame {
    Time paintStart;
    Read read;
    double publishMs = 0, prepareMs = 0, drawMs = 0;
    int labelHits = 0;
    ItemTime labelBuilds;
    std::array<ItemTime, 12> styles{};
    std::map<std::string, ItemTime> objects;
    gl::profile::Totals nativeStages{};
};

inline thread_local Frame* frame = nullptr;
inline thread_local Read* reading = nullptr;

// 每个后台请求有自己的记录，线程池复用线程时清除这次借用。
struct ReadingScope {
    explicit ReadingScope(Read* current) : previous(reading) { reading = current; }
    ~ReadingScope() { reading = previous; }
    Read* previous;
};
} // namespace enc::qt::profile
