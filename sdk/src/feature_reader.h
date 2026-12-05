// 将 GDAL 输出的要素记录关联到日间几何，供绘制器与点选接口复用。
#pragma once

#include "enc/day_chart.h"

class OGRFeature;

namespace enc::s57 {

// 复制已应用更新的源属性，返回单元内的元数据下标。
int appendFeatureInfo(const OGRFeature& feature, DayChart& chart);

// 读取单个航标或灯光要素，忽略其被显式掩蔽的空间引用。
void appendNavPoint(const OGRFeature& feature, DayChart& chart);

} // namespace enc::s57
