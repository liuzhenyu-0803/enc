// OpenCPN 5.14.2 海上 ENC 拼图的参考图与比例尺决策，共用于 Qt 和原生 GL。
#pragma once

#include <enc/catalog.h>
#include <array>
#include <cstddef>
#include <limits>
#include <vector>

namespace enc::quilt {

// 中心栈沿用 OpenCPN 的地理外环与 float32 射线判断。
class CenterCoverage {
public:
    explicit CenterCoverage(const Cell&);
    bool contains(GeoPoint) const;
private:
    struct Point { float x,y; };
    struct Outer { std::vector<Point> points; std::array<float,4> bounds; };
    std::vector<Outer> rings_;
};

// 候选编号与源目录一致。有效面相交和中心栈由调用方按当前投影计算。
struct Candidate {
    int index;
    int scale;
    bool intersects;
    bool central;
};

// 只有已发布的帧更新此状态，取消请求不会改变下一帧的缩放方向。
struct State {
    int reference = -1;
    int lost = -1;
    double pixelsPerWorld = 0;
    std::vector<Candidate> extended;
};

struct Selection {
    State next;
    std::vector<int> order;
    int allocationScale = 0;
    double minDenominator = 0, maxDenominator = std::numeric_limits<double>::infinity();
};

// 视口相交、比例尺相同的图允许继续补齐未覆盖区域，范围容差取自 ChartTableEntry。
bool scaleAtLeast(int scale, int reference);

// denominator 为投影米对应的比例尺分母，供候选及缩放区间使用。
Selection select(const std::vector<Candidate>& nearby,const State& previous,double denominator,double pixelsPerWorld,int zoomModifier=0);

} // namespace enc::quilt
