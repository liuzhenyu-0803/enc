# OpenCPN 5.14.2 条件过程

`conditionals.inc` 与 `lights.inc` 来自固定提交 `bd6986a0854d89c662a3d3cab011e629337fcb88` 的 [s52cnsy.cpp](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp)，保留原文件的版权和 GPL-2.0-or-later 授权。[许可证全文](../geoprim/COPYING.gplv2)

SDK 为原函数提供以米计的源水深、航海员选择的水色与标注单位、属性、关联水域和字符串操作。原先引用进程全局状态的危险物与深度函数以每次调用的实例参数运行。SYMINS 缓冲区为 79 字节输入、分隔符和终止符分配空间；缺失的水深上限采用确定值；障碍物线质量的数字转换失败时保留零。对照脚本会比对固定提交与生产副本的全部函数体。[条件源码复核](../../../tools/verify_opencpn_procedures.py) · [灯光原版采集](../../../tools/capture_opencpn_lights.py) · [岸工及区域限制过程](../s52/README.md)

`text_natsur.inc` 复用 [s52plib.cpp](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp) 的底质字典初始化函数。`text_numeric_attributes.inc` 对应同版 `data/s57data/s57attributes.csv` 的整数和实数字段。重采脚本校验这两个副本，再以 Windows 发行包的 wxWidgets 和上游 S57Obj、TX、TE 函数生成文字内容及布局证据。[文字原版采集](../../../tools/capture_opencpn_text.py)

`hazard_lookups.inc` 保留同一提交的五张显示表中 WRECKS、OBSTRN、UWTROC 的指令、显示类别、属性和顺序。生成及复核会拒绝未处理的属性或优先级。独立 SDK 客户端无需载入 wxWidgets 即可调用这些规则。[源表提取](../../../tools/hazard_lookup_source.py) · [逐行源码比较](../../../tools/verify_opencpn_rule_programs.py)

`visibility.inc` 来自同版的 `ObjectRenderCheckCat`。SDK 按对象提供图层、显示类别和比例尺参数。源码核对工具检查原函数体。
