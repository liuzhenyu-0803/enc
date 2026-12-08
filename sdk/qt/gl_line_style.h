// 将 LS 名义宽度映射到 Qt OpenGL 绘图设备的逻辑坐标。
#pragma once
#include <enc/gl/line_style.h>
#include "gl_chart_primitives.h"
#include <QPaintDevice>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <utility>

namespace enc::qt {
// 用户校准过显示器物理宽度时优先使用该密度。
inline double physicalPixelsPerMm(const QPainter& painter, double calibrated)
{
    return calibrated > 0 ? calibrated : painter.device()->physicalDpiX() / 25.4;
}

// 返回 Qt 逻辑像素中的实线宽度。
inline double glLineWidth(const QPainter& painter, double nominal, double pixelsPerMm)
{
    // 未启用多重采样的 GL_LINE_STRIP 将普通线宽舍入成整数物理像素。
    return std::round(gl::cartographicLineWidth(nominal, physicalPixelsPerMm(painter, pixelsPerMm)))
           / painter.device()->devicePixelRatioF();
}

// 无平滑的 GL 宽线沿短轴复制像素，每列（或每行）保持相同厚度。
// 以四边形提交这些条带，使 Qt 的视口裁剪、覆盖孔洞和已有模板掩膜继续生效。
inline void fillGlLineStrips(QPainter& painter, const QPainterPath& path, QColor color, double width)
{
    const bool clipped = painter.hasClipping();
    const auto clip = clipped ? painter.clipBoundingRect().adjusted(-width, -width, width, width) : QRectF{};
    QPainterPath strips;
    strips.setFillRule(Qt::WindingFill);
    for (const auto& part : path.toSubpathPolygons()) {
        for (int i = 1; i < part.size(); ++i) {
            auto a = part[i - 1], b = part[i];
            if (a == b || (clipped && (std::max(a.x(), b.x()) < clip.left() ||
                std::min(a.x(), b.x()) > clip.right() || std::max(a.y(), b.y()) < clip.top() ||
                std::min(a.y(), b.y()) > clip.bottom()))) continue;
            const bool xMajor = std::abs(b.x() - a.x()) >= std::abs(b.y() - a.y());
            const auto minor = xMajor ? QPointF(0, width / 2) : QPointF(width / 2, 0);
            if (xMajor ? a.x() > b.x() : a.y() < b.y()) std::swap(a, b);
            strips.moveTo(a - minor);
            strips.lineTo(b - minor);
            strips.lineTo(b + minor);
            strips.lineTo(a + minor);
            strips.closeSubpath();
        }
    }
    painter.fillPath(strips, color);
}

// 只绘有效区间时，渐变仍以原始线段起点计距，保持被裁虚线的相位。
inline void fillGlDashSegment(QPainter& painter, QRadialGradient& gradient, QPointF origin,
                              QPointF a, QPointF b, double width)
{
    const bool xMajor = std::abs(b.x()-a.x()) >= std::abs(b.y()-a.y());
    const auto minor = xMajor ? QPointF(0,width/2) : QPointF(width/2,0);
    QPainterPath strip;
    strip.moveTo(a-minor);
    strip.lineTo(b-minor);
    strip.lineTo(b+minor);
    strip.lineTo(a+minor);
    strip.closeSubpath();
    gradient.setCenter(origin);
    gradient.setFocalPoint(origin);
    painter.fillPath(strip,gradient);
}

// 重复径向渐变在 Qt 的 GL 着色器中计算片元到真实起点的距离。每个可见源线段只提交一条带。
inline void fillGlDashes(QPainter& painter, const QPainterPath& path, QColor color, double width,
                         double period, double fraction, const QPainterPath* ownedBoundary = nullptr)
{
    const QRectF clip = painter.hasClipping() ? painter.clipBoundingRect().adjusted(-width,-width,width,width)
                                              : QRectF(painter.window()).adjusted(-width,-width,width,width);
    if (clip.isEmpty() || !(period > 0)) return;
    QRadialGradient gradient(QPointF(),period);
    gradient.setSpread(QGradient::RepeatSpread);
    gradient.setColorAt(0, color);
    gradient.setColorAt(fraction - .000001, color);
    gradient.setColorAt(fraction, Qt::transparent);
    gradient.setColorAt(1, Qt::transparent);
    // 外半幅只属于与本图覆盖边界重合的源线段，预先剔除当前裁剪窗以外的覆盖边。
    QVector<QLineF> borders;
    if (ownedBoundary) {
        for (const auto& ring : ownedBoundary->toSubpathPolygons()) for (int i = 1; i < ring.size(); ++i) {
            const QLineF edge(ring[i-1], ring[i]);
            if (clip.intersects(QRectF(edge.p1(),edge.p2()).normalized().adjusted(-width,-width,width,width)))
                borders.append(edge);
        }
        if (borders.isEmpty()) return;
    }
    for (const auto& part : path.toSubpathPolygons()) for (int i = 1; i < part.size(); ++i) {
        const auto a = part[i-1], b = part[i];
        if (a == b || std::max(a.x(), b.x()) < clip.left() || std::min(a.x(), b.x()) > clip.right() ||
                      std::max(a.y(), b.y()) < clip.top()  || std::min(a.y(), b.y()) > clip.bottom()) continue;
        if (!ownedBoundary) {
            fillGlDashSegment(painter,gradient,a,a,b,width);
            continue;
        }
        const auto delta = b-a;
        const auto length = std::hypot(delta.x(),delta.y());
        const auto unit = delta / length;
        const auto normal = QPointF(-unit.y(),unit.x());
        for (const auto& border : borders) {
            const auto u = border.p1()-a, v = border.p2()-a;
            // 同一地理边经投影和面布尔运算后可能有浮点舍入，阈值远小于一个物理像素。
            if (std::abs(QPointF::dotProduct(u,normal)) > 1.e-5 ||
                std::abs(QPointF::dotProduct(v,normal)) > 1.e-5) continue;
            const auto p = QPointF::dotProduct(u,unit), q = QPointF::dotProduct(v,unit);
            const auto first = std::max(0.,std::min(p,q)), last = std::min(length,std::max(p,q));
            if (first < last)
                fillGlDashSegment(painter,gradient,a,a+unit*first,a+unit*last,width);
        }
    }
}

// RenderLS_Dash_GLSL 分别向每段提交起点；各段虚线相位由本段起点独立确定。
inline void strokeGlCartographicLine(QPainter& painter, const QPainterPath& path, QColor color,
                                     double nominal, Qt::PenStyle style, double pixelsPerMm,
                                     const QPainterPath* ownedBoundary = nullptr, const GlLinePlacement* placement = nullptr)
{
    const double width = glLineWidth(painter, nominal, pixelsPerMm);
    const bool dash = style == Qt::DashLine, dot = style == Qt::DotLine;
    const double density = physicalPixelsPerMm(painter, pixelsPerMm);
    const double period = dash || dot ? density * (dash ? 3. : 1.) : 0.;
    if (!ownedBoundary && drawChartGlLines(painter, path, color, gl::cartographicLineWidth(nominal, density),
                                           period, dash ? .66 : .5, placement))
        return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    if (style == Qt::DashLine || style == Qt::DotLine) {
        const bool dashed = style == Qt::DashLine;
        const double logicalPeriod = period / painter.device()->devicePixelRatioF();
        const double fraction = dashed ? 0.66 : 0.5;
        fillGlDashes(painter,path,color,width,logicalPeriod,fraction,ownedBoundary);
    } else {
        fillGlLineStrips(painter, path, color, width);
    }
    painter.restore();
}
}
