// 航标与灯光共享的矢量部件构建函数，仅供 Qt 绘制后端使用。
#pragma once

#include "nav_symbols.h"
#include <enc/feature_info.h>

namespace enc::qt::nav {
// 保留源枚举列表的输入顺序，未给出的属性返回空串。
QString attribute(const FeatureInfo& feature, const char* key);
// 追加填充和笔迹，同时更新整组符号的有效屏幕范围。
void fill(NavSymbol& symbol, const QPainterPath& path, ChartColor ink);
void stroke(NavSymbol& symbol, const QPainterPath& path, ChartColor ink, double width = 1.2);
// 无法判定具体图形时，在标位旁显示查找表的缺资料问号。
void question(NavSymbol& symbol, QPointF at);
// 由给定顶点闭合构造轮廓。
QPainterPath polygon(std::initializer_list<QPointF> points);
// 画短程灯芒、全周灯或扇形灯，并保留指向与标位关系。
void addLight(NavSymbol& symbol, const FeatureInfo& feature, int colocatedLightIndex,
              bool colocatedLights = false, bool extendedArc = false);
// 当前灯在与较宽的同位灯扇区相交时，需要将弧移到外圈。
bool extendSectorArc(const FeatureInfo& light, const FeatureInfo& other);
// 用于文字组 23 的图面灯质；原始扇区角另外保留在对象详情。
QString lightChartText(const FeatureInfo& feature);
}
