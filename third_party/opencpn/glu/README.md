# OpenCPN 的 SENC 水域三角网

固定版本为 OpenCPN 5.14.2，提交 `bd6986a0854d89c662a3d3cab011e629337fcb88`。S-57 水域建库从原始空间边开始，经水平剖分得到三角图元。SDK 直接编译以下源文件中的算法。

- `libtess/` 和 `include/gluos.h` 来自该版内置 SGI GLU。源文件保留 SGI Free Software License B 2.0 的完整声明。`priorityq.c` 将快速排序的随机种子明确为 32 位，以保持参考 Windows 平台的溢出结果。`include/GL/glu.h` 为项目私有的 CPU 细分接口，仅声明所用类型、常量和改名后的入口，无需图形上下文。[上游 SGI 细分器](https://github.com/OpenCPN/OpenCPN/tree/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/glu/libtess)
- `../gdal/ograssemblepolygon.cpp` 取自同版 GDAL 分支，保留 Frank Warmerdam 的许可声明。仅更名入口以与宿主 GDAL 的同名函数区分。它以 FSPT 顺序中第一条未消费边起环，后续同端点的边按原版搜索顺序接入。[上游面组装](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/gdal/src/ograssemblepolygon.cpp)
- `../geoprim/poly_math.cpp` 和 `poly_math.h` 直接取自同版几何库。SDK 调用 `G_PtInPolygon` 及其严格方向比较，保留原作者 GPL-2.0-or-later 声明。[上游射线规则](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/geoprim/src/poly_math.cpp) · [许可证](../geoprim/COPYING.gplv2)

`sdk/src/senc_area_mesh.cpp` 将 S-57 的 FSPT 方向、外环简化、GLU 回调、图元范围和三种图元的查询适配到 SDK 的 GDAL 数据和 C++ 容器。其上游分支和运算次序取自 [S57Reader::AssembleAreaGeometry](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s57-charts/src/s57reader.cpp#L1558)、[PolyTessGeo::BuildTessGLU](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/mygeom.cpp#L384) 和 [s57chart::IsPointInObjArea](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/s57chart.cpp#L5084)。
