// 图形着色器绘制 AC、LS 时采用的 RGB8 色值，位图仍取图集原像素。
#pragma once
#include <enc/gl/color.h>
#include <QColor>
#include <QPainter>
#include <QPaintEngine>

namespace enc::qt {
// 和固定版 RenderToGLAC_GLSL、RenderGLLS 一致，仅转换 OpenGL 图元的三个色通道。
inline QColor glChartColor(const QPainter& painter, QColor color)
{
    if (painter.paintEngine()->type() != QPaintEngine::OpenGL2) return color;
    return QColor(gl::shaderColorByte(color.red()),gl::shaderColorByte(color.green()),
                  gl::shaderColorByte(color.blue()),color.alpha());
}
}
