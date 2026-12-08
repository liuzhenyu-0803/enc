// 原始图案的 XML 几何以百分之一毫米保存，避免图案大小与取整顺序发生变化。
#pragma once
#include <enc/gl/area_graphics.h>
#include <cpl_minixml.h>

namespace enc::gl::hpgl {
struct Graphic {
    LineGraphic line;
    int left=0,top=0,right=0,bottom=0,spacing=0;
    int atlasX=0,atlasY=0,atlasW=0,atlasH=0;
};
// 共用 symbol、pattern、line-style 的实际 vector 定位点、color-ref 及 HPGL。
std::vector<HpglInk> compileHpgl(const CPLXMLNode* node);
// LC 缺项使用点 Rule 的 HPGL，以及 BuildSymbol 已选择的框与定位点。
LineGraphic pointAsLine(const CPLXMLNode* symbol);
// 根据原始 HPGL 构建共用笔迹，同时保留具名颜色、笔宽和边缘字样的归属中心。
Graphic read(const CPLXMLNode* node,bool isPattern);
// 按固定版的屏幕设备坐标、POT 行距及半周期错行重建平铺纹理。
std::shared_ptr<const SymbolAtlas> raster(const Graphic&,float density,const AreaGraphics&,const SymbolAtlas&);
}
