// 完整图面先缓存为 RGBA8，再在宿主窗口的颜色精度上叠加海图文字。
#pragma once
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLPaintDevice>

namespace enc::qt {
// 离屏图面的屏幕逻辑 DPI 与最终窗口一致；Qt 的纹理像素尺寸使用物理像素。
class ChartFrameDevice final : public QOpenGLPaintDevice {
public:
    ChartFrameDevice(QSize size, double ratio, int dpiX, int dpiY, int physicalX, int physicalY)
        : QOpenGLPaintDevice(size), dpiX_(dpiX), dpiY_(dpiY), physicalX_(physicalX), physicalY_(physicalY)
    {
        setDevicePixelRatio(ratio);
    }
protected:
    int metric(PaintDeviceMetric m) const override
    {
        if (m == PdmDpiX) return dpiX_;
        if (m == PdmDpiY) return dpiY_;
        if (m == PdmPhysicalDpiX) return physicalX_;
        if (m == PdmPhysicalDpiY) return physicalY_;
        return QOpenGLPaintDevice::metric(m);
    }
private:
    int dpiX_, dpiY_, physicalX_, physicalY_;
};

// 等尺寸逐像素传送图面，颜色由目标附件按其实际精度转换。返回时窗口 FBO 已绑定。
inline void presentChartGraphics(QOpenGLExtraFunctions& gl, const QOpenGLFramebufferObject& graphics, GLuint window)
{
    const auto size = graphics.size();
    const bool scissor = gl.glIsEnabled(GL_SCISSOR_TEST);
    if (scissor) gl.glDisable(GL_SCISSOR_TEST);
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER,graphics.handle());
    gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,window);
    gl.glBlitFramebuffer(0,0,size.width(),size.height(),0,0,size.width(),size.height(),GL_COLOR_BUFFER_BIT,GL_NEAREST);
    gl.glBindFramebuffer(GL_FRAMEBUFFER,window);
    if (scissor) gl.glEnable(GL_SCISSOR_TEST);
}
} // namespace enc::qt
