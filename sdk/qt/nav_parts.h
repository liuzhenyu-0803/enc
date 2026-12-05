// 航标与灯光共享的日间颜色和矢量部件构建函数，仅供 Qt 绘制后端使用。
#pragma once

#include "nav_symbols.h"
#include <enc/feature_info.h>

namespace enc::qt::nav {
inline const QColor black{7, 7, 7}, red{241, 84, 105}, green{104, 228, 86};
inline const QColor yellow{244, 218, 72}, magenta{197, 69, 195}, grey{125, 137, 140};

// 保留源枚举列表的输入顺序，未给出的属性返回空串。
QString attribute(const FeatureInfo& feature, const char* key);
// 追加填充和笔迹，同时更新整组符号的有效屏幕范围。
void fill(NavSymbol& symbol, const QPainterPath& path, const QColor& ink);
void stroke(NavSymbol& symbol, const QPainterPath& path, const QColor& ink, double width = 1.2);
// 无法判定具体图形时，在标位旁显示查找表的缺资料问号。
void question(NavSymbol& symbol, QPointF at);
// 由给定顶点闭合构造轮廓。
QPainterPath polygon(std::initializer_list<QPointF> points);
// 画短程灯芒、全周灯或扇形灯，并保留指向与标位关系。
void addLight(NavSymbol& symbol, const FeatureInfo& feature, int colocatedLightIndex);
}
