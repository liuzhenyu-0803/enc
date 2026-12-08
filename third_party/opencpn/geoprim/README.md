# OpenCPN 几何简化

SDK 的复杂边线沿用 OpenCPN 5.14.2 的 `s52plib::reduceLOD` 调用的双精度 `DouglasPeucker`。固定提交为 `bd6986a0854d89c662a3d3cab011e629337fcb88`，原作者版权与 GPL-2.0-or-later 声明保留，许可证随本目录提供。

- `LOD_reduce.cpp`、`LOD_reduce.h` 和 `vector2D.h` 原样取自 [libs/geoprim/src](https://github.com/OpenCPN/OpenCPN/tree/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/geoprim/src)。
- `vector_ops.cpp` 摘录了 [model/src/navutil_base.cpp](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/model/src/navutil_base.cpp#L531-L602) 中的六个向量运算函数，以标准库头文件编译，供同一简化模块使用。
