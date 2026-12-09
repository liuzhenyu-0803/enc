// 航标在各色表下共用的图形、标注与点选轮廓。
#pragma once

#include "chart_palette.h"
#include <QPainterPath>
#include <QString>
#include <vector>
#include <set>

class QPainter;
namespace enc {
struct FeatureInfo;
}

namespace enc::qt {
// 各部件以标位为原点、96 DPI 逻辑像素为单位；笔迹也预编译成可填充轮廓。
struct NavSymbol {
    // 笔迹保留显示库色名，换表时复用同一套符号与字形几何。
    struct Part {
        QPainterPath shape;
        ChartColor color;
        int textGroup = 0;
        int transparency = 0; // HPGL ST0 至 ST4。
        bool lightFlare = false; // Windows 离屏设备重放的灯芒本体。
        // 符号本体始终显示；名称和灯质按各自文字组筛选。
        bool visible(const std::set<int>* groups) const {
            return !textGroup || !groups || groups->count(-1) || groups->count(textGroup);
        }
    };
    std::vector<Part> parts;
    QRectF bounds;
    int priority = 0;
    QString label;
    QString lightSymbolCommand; // 由通用 SY 执行器选择实际发布的位图或矢量版本。
    double vectorLightRotation = 0; // 通用矢量（如 LIGHTS82）按 RenderSY 的物标角度旋转。
    QString flareName;
    double flareBearing = 0;
    QString lightDescriptionCommand; // 固定版 LIGHTS06 生成的第 23 组 TX 指令。
};

// 从航标属性选取简化图形，多盏同位灯按序号错开文字。
NavSymbol compileNavSymbol(const FeatureInfo& feature, int colocatedLightIndex = 0);
// 在屏幕逻辑坐标中保持图形的物理大小，继承调用者的裁剪和变换。
void drawNavSymbol(QPainter& painter, const NavSymbol& symbol, QPointF screenAnchor, double dpi,
                   ColorScheme scheme = ColorScheme::Day, const std::set<int>* groups = nullptr,
                   double physicalPixelsPerMm = 0, bool labelsOnly = false,double symbolScale=1);
// 按同一组矢量轮廓及标位命中，容差单位为当前逻辑像素。
bool hitNavSymbol(const NavSymbol& symbol, QPointF screenOffset, double dpi, double tolerancePx = 3.0,
                  const std::set<int>* groups = nullptr, double physicalPixelsPerMm = 0, double ratio = 1.,double symbolScale=1);
// 缓存预算同时计入矢量字形、符号、标注和容器分配。
std::size_t navSymbolBytes(const NavSymbol& symbol);
}
