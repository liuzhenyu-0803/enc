// 单个 S-57 海图单元中用于首组 S-52 日间绘制的要素和属性。
#pragma once

#include "enc/catalog.h"

#include <optional>

namespace enc {

// 三类对象仅包含任务 02 支持的几何形式。
enum class DayObject { DepthArea, LandArea, Coastline };

// 岸线有不同空间质量时按连续同质量段分组，原始属性供显示规则解释。
struct DayFeature {
    DayObject object = DayObject::DepthArea;
    std::vector<Polygon> areas;
    std::vector<Ring> lines;
    std::optional<double> depthMin, depthMax;
    int coastCategory = 0;
    int radarConspicuous = 0;
    int positionQuality = 0;
};

// 完整的已解码单元。读取失败只返回错误，不发布部分数据。
struct DayChart {
    std::vector<DayFeature> features;
    std::string error;
};

// 读取指定基础单元并应用相邻更新；取消时返回空结果，调用者可复用取消标记。
DayChart readDayChart(const std::filesystem::path& file,
                      const std::function<bool()>& cancelled = {});

// 从目录选中单元时核对索引所用的整条更新链，来源变化后要求重新扫描目录。
DayChart readDayChart(const Cell& cell, const std::function<bool()>& cancelled = {});

} // namespace enc
