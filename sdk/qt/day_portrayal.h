// 单个海图单元的日间绘制命令和经度区间索引，仅供 Qt 视口使用。
#pragma once

#include <QColor>
#include <QPainterPath>
#include <vector>

class QPainter;
namespace enc { struct DayChart; }

namespace enc::qt {

// 绘制指令由 SDK 持有，解码数据释放后仍可重绘。
class DayPortrayal {
public:
    // 根据四级水深着色和岸线属性生成绘制指令，以覆盖区域的经度为参照。
    DayPortrayal(const DayChart& chart, double longitude);
    // 在当前画面内查找要素并按面、岸线优先级绘制，输出裁剪到覆盖路径。
    void paint(QPainter& painter, const QPainterPath& coverage, const QRectF& viewport) const;

private:
    // 独立几何片段的样式；缺测水深区有底色、图案和边线三部分。
    enum class Style { Water, Unsurveyed, Land, Coast, DashedCoast, RadarCoast, LowAccuracyCoast };

    // 单段线或一个含内环的面。经度索引保留原始绘制顺序的下标。
    struct Item {
        QPainterPath path;
        QRectF bounds;
        Style style;
        QColor color;
    };

    std::vector<Item> items_;
    std::vector<std::size_t> byWest_;
    std::vector<double> maxEast_;
    double west_ = 0;
    double east_ = 0;
};

} // namespace enc::qt
