# OpenCPN 5.14.2 条件过程

`conditionals.inc` 与 `lights.inc` 来自固定提交 `bd6986a0854d89c662a3d3cab011e629337fcb88` 的 [s52cnsy.cpp](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp)，保留原文件的版权和 GPL-2.0-or-later 授权。[许可证全文](../geoprim/COPYING.gplv2)

SDK 为原函数提供米制参数、属性读取、关联水域和字符串操作。原先引用进程全局状态的危险物与深度函数以每次调用的实例参数运行。SYMINS 缓冲区为 79 字节输入、分隔符和终止符分配空间；缺失的水深上限采用确定值；障碍物线质量的数字转换失败时保留零。对照脚本会比对固定提交与生产副本的全部函数体。[条件源码复核](../../../tools/verify_opencpn_procedures.py) · [灯光原版采集](../../../tools/capture_opencpn_lights.py) · [岸工及区域限制过程](../s52/README.md)
