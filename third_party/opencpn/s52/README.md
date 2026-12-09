# OpenCPN 区域条件过程

[原始文件 s52cnsy.cpp](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp) 来自 Release_5.14.2。area_conditions.inc 保留原文件版权声明，并逐字取用以下函数的定义。许可证为 [GPL-2.0-or-later](../geoprim/COPYING.gplv2)。

- _parseList 将 S-57 枚举列表转换为单字节代码。
- CSQUALIN01、CSQUAPNT01、QUAPOS01、SLCONS03 选择位置质量和岸工的点符号、复合线或普通线。
- RESARE02、_RESCSP01、RESTRN01 选择限制区边界及中心符号。

[SDK 适配](../../../sdk/src/area_procedure.cpp) 提供原函数实际使用的字符串、对象属性、每次调用的边界设置，消费函数返回的 ASCII 指令。上游 o_senc.cpp 只为单点追加空间记录质量；普通线与面没有这个附加属性。上游 s52plib.cpp 的 StringToRules 不识别 OP，condTable 也没有 RESARE01。适配与这两个实际执行结果保持一致。
