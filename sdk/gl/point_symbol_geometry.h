// 将共用 HPGL 中间表示编译成可重复缩放、旋转与点选的点状三角形。
#pragma once
#include "area_graphics_data.h"
namespace enc::gl {
std::vector<Vertex> compilePointSymbol(const CPLXMLNode* symbol,const AreaGraphics& colors);
}
