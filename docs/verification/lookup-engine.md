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

源库包括 1,018 个不同的点符号名、57 种线型、30 个图案。矢量以 0.01 mm 为坐标单位，符号围绕自己的 pivot 放置；同名矢量优先于位图。仅有位图时使用本配色的图集和 alpha。普通塔 TOWERS01 可复现这一差异，原矢量 RN1621 的色名是 LANDF，与显著塔 TOWERS03 的 CHBLK 不同。图案保留面孔、间距和交错重复，LS / LC 共用可见边掩膜，面填充仍覆盖完整有效面域。[IHO 符号附册](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf) · [桌面查找表与笔迹](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml)

SY、AC、AP、LS、LC、TX 和 TE 都从选中的记录执行。文字支持分组、对齐、偏移、整词换行、数值精度和 NATSUR 缩写。OBJNAM 缺失时可读取宿主传入的名称及原始 NOBJNM。图形及文字共享绘制和点选入口；向视口外扩展的范围包含旋转后的墨迹及文字。顶标 TOPMAR01 按原始 TOPSHP 和同位浮动平台选择符号。NEWOBJ 的 SYMINS 仅允许有界的本地绘图指令和可识别资源；无法识别时按点、线或面使用 NEWOBJ01。[IHO 公开 Part I 草案第 9.1、10.3.3 节](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=56) · [桌面顶标条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp)

## 固定桌面库缺项与补绘

| 源引用 | 核验及绘制 |
| --- | --- |
| ESSARE01、PSSARE01 | 使用规定的居中线划字母、0.6 mm 笔宽、CHMGF。选要素时可命中字母笔迹。[ESSA 图示，第 128 页](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=128) · [PSSA 图示，第 202 页](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=202) |
| SY / LC(NEWOBJ01)，含多余空格的 NEWOBJ 01 | 点符号为 6 mm 紫红圆，感叹号留空；线符号按源图重复圆和短线。[点符号 RN585，第 184 页](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=184) · [线符号 RN588，第 515 页](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=515) |
| ARCSLN01、DGPS01DRFSTA01 | 群岛航道边界按 CHMGF 三角齿绘制。简化点表 RCID 31284 的对象为 CATROS=10 的差分基准站，对应原图 DRFSTA01 的 5.9 mm 圆与 DGPS 字样。[航道边界，第 486 页](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=486) · [基准站 RN587，第 118 页](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=118) |
| FLTHAZ02 | 直接复用 08.2 核验过的浮动危险物笔迹。[08.2 绘制依据](obstructions.md) |
| BOYSPH79、TOPSHP33 | RCID 93804 指定锥形浮标，水平红上绿下，图集 BOYCON79 的像素顺序相符。DAYMAR 的 RCID 30314 与 93809 同为方形、有边框图案，仅红绿顺序相反。对 TOPSHP29 的两种色名对调，保留标位、轮廓、黑线和透明间隙。[固定版本源数据与图集](https://github.com/OpenCPN/OpenCPN/tree/Release_5.14.2/data/s57data) |
| TOWERS74 后的竖线、rdocal02/03 的大小写 | 引用对应图集中已有的同名 TOWERS74 和 RDOCAL02/03。[固定版本源数据](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) |

原表引用的 25 个 AP 和 46 个 LC 名称均有资源。749 个不同的原始 SY 引用中，余下 11 个缺少原图。符合 S-57 海上 ENC 对象目录的输入不会命中 BCNSPP RCID 93806，因为这一桌面候选要求仅适用于浮标的 BOYSHP 字段。其余十个为内河和航海员对象引用的 BOYLAT52–56、BOYSPR02/03、VEHTRF01、boyspp50 和 DANGER53。遇到确有这些字段的扩展输入时显示问号，用户可按原要素查询属性。DATCVR01 由合成地图结合视口和其他单元决定有效覆盖、接缝与超比例；单个 M_COVR 或 M_CSCL 的环不会在查找表层重复画线。CLRLIN、LEGLIN、自船、他船、轨迹和量距线需要航海员或实时输入。[S-57 对象字典](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/s57objectclasses.csv) · [IHO 对未知对象的说明](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=75)

## 自动复验

独立读取 S-57 对象字典和 XML，筛出符合海上地理或元对象原始表行直接引用且有 HPGL 的 204 个不同点符号。全部在日、昏、夜实绘，共 612 幅；均有墨迹。每幅的像素包围框与独立解析的抬笔、落笔、圆心、半径和 pivot 包围框双向吻合，容差为 1 mm 加 2 个栅格像素。实体内部至少半数近不透明像素吻合符号声明的色名，逐通道容差为 3。DWRUTE51 的三幅全部为半透明笔迹，另验其可见像素的原色。另有 24 个名称的真实墨迹超出源 XML 宽高框 1 mm 以上，其中包括 FAIRWY51 和 TSSLPT51；视口索引采用实际墨迹。该批测检查位置、尺度范围和基本色，不逐笔证明形状、遮盖顺序、条件规则和正式版选符正确；条件输出、位图及按附册补出的符号分别验收。[独立批量验证](../../tests/lookup_engine_test.cpp)

BCNSTK82、BCNSTK83、TOPSHPD5 的原始日间裁剪均有墨迹，原始黄昏和夜间共六块裁剪全透明。按日间已辨识的黑、红、绿、白色块恢复目标色表，逐像素保留原 alpha，已有墨迹的裁剪优先使用本身。验收在图集原生像素密度比对六块裁剪的完整 alpha，并确认红色部分的目标 RGB。黄昏和夜间目标图像是按海图色名重建的结果。[三套源图集](https://github.com/OpenCPN/OpenCPN/tree/Release_5.14.2/data/s57data)

全部 30 个面图案（含直接表行引用的 25 个）均在三套色表的带孔区域实绘，共 90 幅。OVERSC01 原始 XML 把竖划宽写成 0，通用矢量图案按桌面算法将 pivot 纳入重复框；对此单一已核实的记录，按公开附册的 9 × 4 mm 外框、(8, 4) mm 标位和 0.3 mm CHGRD 竖划确定重复间距。测试在 254 DPI 独立量测三列相距 90 像素的竖划、孔内留白和局部裁剪。PRTSUR01 的笔迹高度同为 0，其偏移标位和非零间距使其重复框有效。另有 CROSSX01 和 CROSSX02 共四个昏、夜图案裁剪全透明，已以日间单一 CHBRN 的原始形状和 alpha 恢复；测试逐像素检查完整周期及目标颜色。[IHO OVERSC01 尺寸，第 556 页](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=556) · [OpenCPN 的图案重复框算法](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L10210)

在已配置的构建目录运行 `ctest -C Release -R "^lookup_engine$" --output-on-failure`。用例检查具体 RCID、列表顺序、后加条件、三套配色、面孔与边掩蔽、图案裁剪、点符号的缩放旋转、文字格式和组开关、33 种顶标的固定及浮动平台，以及 NEWOBJ 指令校验和上述补绘图形。测试以实际渲染像素及公开资料交叉检查；正式 4.0(.4) 版全部查找表与 Chart 1 的核对状态见项目证据清单。[测试代码](../../tests/lookup_engine_test.cpp) · [正式资料范围](s52-sources.md)
