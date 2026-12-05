// 单个海图单元的日间绘制命令和二维包围盒索引，仅供 Qt 视口使用。
#pragma once

#include <enc/depth_display.h>
#include <QPainterPath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

class QPainter;
namespace enc { struct DayChart; }

namespace enc::qt {

// 绘制指令由 SDK 持有，解码数据释放后仍可重绘。
class DayPortrayal {
public:
    // 编译与显示设置无关的几何和属性，以覆盖区域的经度为参照。
    DayPortrayal(const DayChart& chart, double longitude);
    // 返回本单元确有几何的等深线中等于请求或紧邻其深侧的值。
    std::optional<double> effectiveSafetyContour(double requested) const;
    // 返回实际提交的候选图元数，含伸入视口的线宽、图案与日期线副本。
    std::size_t paint(QPainter& painter, const QPainterPath& coverage, const QRectF& viewport,
                      const DepthDisplaySettings& settings = {}, double displayScale = 0) const;
    // 编译得到的独立面、线和点的数量。
    std::size_t itemCount() const { return items_.size(); }
    // 估算常驻绘图路径和索引占用，用于单元缓存的字节预算。
    std::size_t estimatedBytes() const;

private:
    // 独立几何片段的样式；缺测水深区有底色、图案和边线三部分。
    enum class Style { Water, Unsurveyed, Land, Coast, DashedCoast, RadarCoast, LowAccuracyCoast,
                       Contour, DashedContour, Sounding };

    // 单段线或一个含内环的面。索引保留原始绘制顺序的下标。
    struct Item {
        QPainterPath path;
        QRectF bounds;
        Style style;
        double depth = std::numeric_limits<double>::quiet_NaN(); // 点深、等深值或水深区浅端
        double upper = std::numeric_limits<double>::quiet_NaN(); // 水深区深端
        int scaleMinimum = 0;
        bool swept = false, unreliable = false;
        bool depthAreaLine = false;
    };

    // 内部节点引用左右子树，叶节点持有次序表中的一段连续图元。
    struct Node {
        QRectF bounds;
        std::size_t first = 0, count = 0;
        std::size_t left = 0, right = 0;
        int largestScaleMinimum = 0; // 子树中最大 SCAMIN，含不受限图元则为零。
    };
    // 沿较长的轴将图元按中心的中位数划分，保存两维边界以便裁剪整个子树。
    std::size_t buildNode(std::size_t first, std::size_t count);
    // 同时纳入两轴相交的片段，水平线、垂直线与边界接触均算命中。
    void queryNode(std::size_t index, const QRectF& area, int copy, double displayScale,
                   std::vector<std::pair<std::size_t, int>>& result) const;
    std::vector<Item> items_;
    std::vector<std::size_t> order_;
    std::vector<Node> nodes_;
    std::optional<std::size_t> geometryRoot_, soundingsRoot_;
    std::vector<double> contourLevels_;
};

} // namespace enc::qt
