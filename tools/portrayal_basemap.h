// 实图复放时，宿主用独立的世界底图几何填充 ENC 覆盖以外的区域。
#pragma once
#include <enc/qt/chart_overlay.h>
class QPainter;
class QString;

// 使用 OpenCPN 同版目录中的 WGS84 陆地面；该数据独立于待比较的海图和截图。
void paintReferenceBasemap(QPainter& painter, const enc::qt::OverlayFrame& frame, const QString& path,
                           enc::ColorScheme scheme);
