// PC 海图图层在桌面 OpenGL 和普通 QWidget 上共享相同的字体、基线和字号。
#pragma once

#include <QPointF>
class QPainter;
class QString;

namespace enc::qt {
// 在不透明 GPU 海图上保留桌面字体的彩色子像素边缘；其他目标沿用 Qt 的文字绘制。
void drawChartLabel(QPainter& painter, QPointF baseline, const QString& text);
}
