// 无图形依赖的模拟航行测试，覆盖航点切换、跨日期线与输入边界。
#include "enc/navigation.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using enc::GeoPoint;
using enc::nav::simulate;
using Route = std::vector<GeoPoint>;

// 在 Release 构建中也执行所有断言。
void check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

// 检查数值并拒绝 NaN。
void near(double actual, double expected, const char* message, double tolerance = 1e-7)
{
    check(std::abs(actual - expected) <= tolerance, message);
}

// 两段各一度的等长航线，先正东、后正北。
void turnAndFinish()
{
    const Route route{{0, 0}, {1, 0}, {1, 1}};
    const double degreeMeters = 111195.080233533;
    const double legSeconds = degreeMeters / 1852.0 * 3600.0 / 12.0;
    const auto initial = simulate(route, 12, 0);
    check(!initial.arrived && initial.nextIndex == 1, "预览必须指向第一段终点");
    near(initial.position.lon, 0, "起点经度");
    near(initial.totalMeters, degreeMeters * 2, "总航程");
    near(initial.remainingMeters, initial.totalMeters, "预览剩余航程");
    near(initial.bearingDegrees, 90, "首段正东");

    const auto second = simulate(route, 12, 1.5 * legSeconds);
    check(!second.arrived && second.nextIndex == 2, "跨航段采样");
    near(second.position.lon, 1, "第二段经度");
    near(second.position.lat, 0.5, "第二段纬度");
    near(second.remainingMeters, degreeMeters / 2, "第二段剩余航程");
    const auto turn = simulate(route, 12, legSeconds);
    check(turn.nextIndex == 2 && !turn.arrived, "回退到转向点时应选择下一段");
    near(turn.position.lon, 1, "转向点经度");
    near(turn.position.lat, 0, "转向点纬度");
    near(turn.bearingDegrees, 0, "转向后正北");

    for (double seconds : {2 * legSeconds, 20 * legSeconds}) {
        const auto end = simulate(route, 12, seconds);
        check(end.arrived && end.nextIndex == 2, "到达后保留终点下标");
        check(end.position.lon == 1 && end.position.lat == 1, "到达后保持精确终点");
        check(end.remainingMeters == 0, "到达后剩余航程为零");
        near(end.bearingDegrees, 0, "抵达方位");
    }
}

// 日期线走短弧，较高纬度的大圆航向随位置改变。
void datelineAndArc()
{
    const Route west{{-179.99, 0}, {179.99, 0}};
    const auto preview = simulate(west, 10, 0);
    near(preview.totalMeters, 2223.90160467, "跨日期线取短弧");
    const auto middle = simulate(west, 10, preview.totalMeters * 0.5 * 3600 / 18520);
    near(std::abs(middle.position.lon), 180, "日期线交点");
    near(middle.bearingDegrees, 270, "西行方位");
    const Route arc{{-45, 60}, {45, 60}};
    const auto start = simulate(arc, 20, 0);
    const double halfTime = start.totalMeters * 0.5 * 3600 / 37040;
    const auto top = simulate(arc, 20, halfTime);
    near(top.position.lon, 0, "对称大圆中点经度");
    near(top.position.lat, 67.792345702, "大圆向北弯曲");
    near(top.bearingDegrees, 90, "最高纬处正东");
    near(simulate(arc, 20, 2 * halfTime).bearingDegrees, 180 - start.bearingDegrees, "到达方位与出发方位对称");
}

// 无效输入不能部分生效，即使错误位于初始船位之后。
void invalidInputs()
{
    // 所有输入问题统一由调用方捕获 invalid_argument。
    const auto rejects = [](const Route& route, double knots, double seconds) {
        try {
            simulate(route, knots, seconds);
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("未拒绝无效航线、航速或经过时间");
    };
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    rejects({}, 12, 0);
    rejects({{1, 2}}, 12, 0);
    for (const GeoPoint p : Route{{0, 0}, {0.000001, 0}, {180, 0}, {181, 1}, {0, -91}, {nan, 3}, {1, infinity}})
        rejects({{1, 0}, {0, 0}, p}, 12, 0);
    const Route valid{{0, 0}, {0.00001, 0}};
    check(simulate(valid, 1, 0).totalMeters > 1.0, "超过一米的短段有效");
    for (double value : {-1.0, nan, infinity}) {
        rejects(valid, value, 0);
        rejects(valid, 1, value);
    }
    rejects(valid, 0, 1);
}

} // namespace

// 单个测试程序失败时把具体断言输出给 CTest。
int main()
{
    try {
        turnAndFinish();
        datelineAndArc();
        invalidInputs();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
