// 航标与灯光共享的矢量部件构建函数，仅供 Qt 绘制后端使用。
#pragma once

#include "nav_symbols.h"
#include <enc/feature_info.h>
#include <enc/light_procedure.h>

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
// 灯弧先按本帧物理参数排版，再转回符号共用的 96 DPI 坐标。独立图例使用默认尺寸。
void addLight(NavSymbol& symbol, const LightGraphic& graphic, double density=96./25.4, double displayMm=0,
              double worldPixels=0, int scamin=0, double pixelsPerUnit=1);
// 用于文字组 23 的图面灯质；原始扇区角另外保留在对象详情。
QString lightChartText(const FeatureInfo& feature);
}
