// 固定版 OpenCPN 的 LIGHTS06 点标位、灯质、全周圈及扇区，跨宿主使用物理像素。
#pragma once
#include <enc/gl/point_marks.h>

namespace enc::gl {
// 每个对象只保留一次不可变属性，按纬度索引。帧输出与其他点共用优先级、文字避让和图集提交。
class LightMarks {
public:
    explicit LightMarks(const DayChart& chart);
    std::size_t estimatedCpuBytes() const;
    std::vector<PointMark> layout(const ChartBaseView& view, const DepthDisplaySettings& settings,
                                  double physicalDpi, const HazardSymbols& symbols) const;
private:
    struct Light {
        FeatureInfo info;
        int index, scamin, row;
        double x, y;
        std::string description;
    };
    std::vector<Light> lights_;
    double maxTextWidth96_ = 0;
};
}
