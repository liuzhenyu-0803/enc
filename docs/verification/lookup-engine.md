# 桌面查找表及原始笔迹核验

## 资源版本

Qt 适配层从指定目录读取 `chartsymbols.xml` 和其中引用的三张 PNG。环境变量 `ENC_S52_DATA_DIR` 可以覆盖构建时的默认目录。加载失败时 `LookupEngine::error()` 提供具体原因。以下指纹对应本次验收的 OpenCPN 5.14.2 数据。仓库不分发上述四个文件。[固定版本数据](https://github.com/OpenCPN/OpenCPN/tree/Release_5.14.2/data/s57data)

| 文件 | SHA-256 |
| --- | --- |
| chartsymbols.xml | `95b519c1b53e262f53a6d18ffe09aadbfd5d379e73854c98e251fb03141d046d` |
| rastersymbols-day.png | `ee1020a8b94b312faba8c146974e49147d280e5ef3cc13f3cd688bbfd54dde0c` |
| rastersymbols-dusk.png | `56d6191b954978d0a85484b490228aab467610bfbf646c814af003428a766c2d` |
| rastersymbols-dark.png | `179cb516fd1a7795e8ab9ecbb8d4d5d88bf15cf42e5528c2f4e3ea2340320c33` |

该 XML 的 3,057 条原始行分属简化点 756、传统点 1,335、线 275、普通面边界 342、符号化面边界 349，包含海上 ENC、内河及航海员叠加等不同用途。每张表按 RCID 取最后发布的定义。选行时先按要素类查找，再按谓词数降序、XML `id` 升序匹配；两者并列时后插入的记录在先。例如 Paper/LIGHTS 的首选行是 RCID 30378，Paper/BOYSPP 在 `BOYSHP=2`、`COLOUR=6`、`INFORM=white/orange` 下命中 RCID 3024200。[OpenCPN 查找表加载](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/chartsymbols.cpp) · [比较与匹配](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L811) · [wxWidgets 排序插入](https://github.com/wxWidgets/wxWidgets/blob/v3.2.9/include/wx/dynarray.h#L155)

OpenCPN 的 S-57 读取器将列表属性编为字符串，SENC 保留该类型，`FindBestLUP` 对列表和文本逐字比较。简化侧面标 `BCNLAT` 只有 `COLOUR=3` 时命中 31052，`3,4,3` 命中 31049，`3,1,7` 使用缺省行 31054。只有六字符属性名或后接空格的谓词要求字段存在。固定版对 `?` 的实现不增加匹配数，因此缺失 DRVAL1 和 DRVAL2 时普通面表返回 32076。某类没有完整匹配时先查无谓词行，当其所有记录都有谓词时取排序第一行。SDK 在调用者允许时保留未知类的问号回退。原始 S-52 正式版仍单独核对。[上游属性建型](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s57-charts/src/s57featuredefns.cpp) · [SENC 读写](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/o_senc.cpp) · [固定版运行语义](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L811)

## 绘制规则

同名点符号取 XML 中最后一条定义。一条记录同时包含位图和矢量时，固定版默认选位图，只有显式的 `prefer-bitmap=no/false` 才选择矢量。TOWERS01 最终使用 14 × 26 的位图，PILPNT02 使用图集中的桩柱，FAIRWY51 使用可旋转的 HPGL。位图直接保留本配色的纹素和 alpha。矢量坐标单位为 0.01 mm。线型和面图案各自按上游对应的加载函数处理。[上游 BuildSymbol](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/chartsymbols.cpp#L635) · [固定版符号表](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml)

SY、AC、AP、LS、LC、TX 和 TE 都从选中的记录执行。文字按桌面 OpenGL 的 ChartTexts 字体规格对齐和偏移，保留文字组、数值精度和各底质值的排列顺序。NATSUR 使用与上游相同的底质名称，如 mud。按桌面默认语言设置，TX/TE 请求 OBJNAM 时读取原字段；只有 NOBJNM 的对象仍可在要素详情查看本地名称。TE 读取到上游空值 2147483641 时跳过本条文字。图形及文字共享绘制和点选入口；向视口外扩展的范围包含旋转后的墨迹及文字。顶标 TOPMAR01 按原始 TOPSHP 和同位浮动平台选择符号。[IHO 公开 Part I 草案第 9.1、10.3.3 节](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=56) · [桌面顶标条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp)

TSEZNE 的普通面行 32232 和符号化面行 32573 都给出 `AC(TRFCF,3)`。OpenCPN 用前五个字节查色，GL 以 alpha 1 填充面。验收分别检查三个配色的 RGB、孔洞和覆盖区外的透明度。对于矢量 SY，即使表中省略角度，物标 ORIENT 仍优先于指令中的角度。RDOCAL 的纸图默认行 30506 以 RCLDEF01 验证该行为。[原版取色](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/chartsymbols.cpp#L815) · [面填充](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L9380) · [符号方向](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L3583) · [上游文字解析](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L1639)

S-64 其他显示页 AA5OTHER 的 TS_FEB 点 #27 和面 #79 都编码 CAT_TS=3、ORIENT=90。两种点表分别选行 31318、30570，两种面表分别选行 32240、32581，都以 90° 绘制 CURENT01。两个源记录均缺少 CURVEL，因此没有流速文字。验收从 .000 文件解码，以实际顶点检查流向。[固定版潮流分类字典](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/data/s57data/s57attributes.csv#L189) · [普通面指令](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/data/s57data/chartsymbols.xml#L2483)

## 固定桌面库的缺名处理

5.14.2 的 `StringToRules` 把左括号后的前八个字节作为键，区分大小写。3057 条源行引用 749 种 SY 名称。按原版八字节键可取到 728 种，另外 21 种使用点符号表中的 QUESMRK1。46 种 LC 中有 44 种在线型表中存在，25 种 AP 均有原始图案。Qt 与可移植渲染器按同一派发规则绘制。[上游 StringToRules](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L999) · [固定版本的显示资源](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml)

| 源指令 | 实际绘制 |
| --- | --- |
| SY(ESSARE01)、SY(PSSARE01)、SY(NEWOBJ01)、SY(FLTHAZ02)、SY(BOYSPH79)、SY(TOPSHP33) | 各名称均缺少定义，中心图示使用 QUESMRK1 的真实 8 × 14 图块，定位点 (3, 7)。敏感海域边界使用线表中存在的 LC(ESSARE01)。 |
| SY(DGPS01DRFSTA01)、SY(NEWOBJ 01)、SY(TOWERS74\|) | 按顺序取键 DGPS01DR、NEWOBJ 0、TOWERS74。前两项使用问号，第三项使用 TOWERS74 原图。 |
| SY(rdocal02)、SY(rdocal03)、SY(boyspp50) 及其他缺名点符号 | 均使用原版问号。编码器传进的小写保留原样。 |
| LC(ARCSLN01)、LC(NEWOBJ01) | 上游缺名时给 RenderLC 传入点表 QUESMRK1 的 Rule。绘制其原始 HPGL，以选中的位图尺寸与定位计算 0.05 mm 周期。显式 LC(QUESMRK1) 使用线表中带短划的独立定义，周期为 16.56 mm。 |
| CS(SYMINS01) | 执行 SYMINS 属性前 79 字节中的显示指令。缺属性时没有附加绘制。[上游条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp) |

符合 S-57 海上 ENC 对象目录的输入不会命中 BCNSPP RCID 93806，该桌面候选要求仅适用于浮标的 BOYSHP 字段。DATCVR01 由合成地图结合视口和其他单元决定有效覆盖、接缝与超比例；单个 M_COVR 或 M_CSCL 的环不会在查找表层重复画线。CLRLIN、LEGLIN、自船、他船、轨迹和量距线需要航海员或实时输入。[S-57 对象字典](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/s57objectclasses.csv) · [IHO 对未知对象的说明](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=75)

## 自动复验

海上地理和元对象的直接 SY 经过资源选择后，27 个使用矢量。测试在日、昏、夜三种配色核查实际墨迹与独立 HPGL 坐标范围。另有 698 个被原始查找表直接引用的位图按三套原图逐像素核对，其中 BCNSTK82、BCNSTK83、TOPSHPD5 的黄昏和夜间切片全透明。[矢量用例](../../tests/lookup_engine_test.cpp) · [图集用例](../../tests/lookup_atlas_test.cpp)

全部 30 个面图案（含直接表行引用的 25 个）均在三套色表的带孔区域实绘，共 90 幅。OVERSC01 的原始矢量框宽为 0、高为 400，原点为 (3443, 827)，定位点为 (4243, 1227)。固定版将定位点并入框后，物理尺寸为 8 × 4 mm。Qt 软件画布在 254 DPI 下逐列量测 80 像素的重复间距，同时核对面孔和局部裁剪。软件抗锯齿按 QPainter 的路径覆盖计算。桌面与原生 GL 使用同一原始框，另按上游规则取整分配并平铺二次幂纹理。PRTSUR01 的笔迹高度同为 0，其偏移标位和非零间距使其重复框有效。CROSSX01 和 CROSSX02 在黄昏、夜间的四块原始切片均全透明。[OpenCPN 的图案重复框算法](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L10210)

在已配置的构建目录运行 `ctest -C Release -R "^lookup_engine$" --output-on-failure`。用例检查具体 RCID、列表顺序、后加条件、三套配色、面孔与边掩蔽、图案裁剪、点符号的缩放旋转、文字格式和组开关、33 种顶标的固定及浮动平台，以及 NEWOBJ 的编码指令和点线缺名回退。测试以实际渲染像素及公开资料交叉检查；正式 4.0(.4) 版全部查找表与 Chart 1 的核对状态见项目证据清单。[测试代码](../../tests/lookup_engine_test.cpp) · [正式资料范围](s52-sources.md)
