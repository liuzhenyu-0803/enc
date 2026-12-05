# 桌面查找表逐项核对

本清单定位到 OpenCPN 5.14.2 的原始查找表条目，用于找出 Qt Demo 缺失的输入、绘制分支和复验场景。项目的正式参照仍是 S-52 主文档 6.1(.1) 和 Annex A 4.0(.4)。同一条桌面 lookup 可以调用一个含多个分支的条件过程，也可能重复出现。下面的计数只描述已固定版本的 XML。

## 来源与范围

| 输入 | 固定版本和用法 |
| --- | --- |
| OpenCPN `chartsymbols.xml` | `Release_5.14.2`。本机发行包原始 SHA-256 为 `95b519c1b53e262f53a6d18ffe09aadbfd5d379e73854c98e251fb03141d046d`。脚本将 CRLF 还原为 LF 后校验 `98aa40f56ec87706aecf282730bfc90ff197f2117ea3a7f8d21e3ecdeaaa7f81`，可直接使用上游同版文件。[上游原文件](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) |
| GDAL 3.12.3 `s57objectclasses.csv` | LF SHA-256 为 `06acd7c27d8b9cc0e02db9136aff60c9c95cfad2f5c0cbbd9cdf8aa4d07d8716`。按区分大小写的类名、类型、编号和几何做双向检查。GDAL 同时收录内河扩展。字典内的所有组合仍需依据海上 ENC 产品规范和所选显示库确定适用性。[固定版对象字典](https://github.com/OSGeo/gdal/blob/v3.12.3/ogr/ogrsf_frmts/s57/data/s57objectclasses.csv) · [GDAL S-57 驱动](https://gdal.org/en/stable/drivers/vector/s57.html) |
| SDK 和断言 | 岸线、陆地面、水深面或线、等深线、测深和 14 类航标点已有绘制入口。08.1 和 08.2 加入了沉船、碍航物、水下岩礁及相交水域。覆盖摘要另外读取 `M_COVR`。[读取入口](../../sdk/src/day_chart.cpp) · [绘制入口](../../sdk/qt/day_portrayal.cpp) · [沉船复验](wrecks.md) · [碍航物与岩礁复验](obstructions.md) |

每个条目有独立的 `row`，即 `lookups/lookup` 的一基文件顺序。XML 中 `id`、`RCID` 均有重复。例如 `Plain/LNDARE` 的 `RCID=32120` 位于第 85 和 3047 行。这里的 RCID 指桌面查找表记录，和 NOAA 海图中的要素 RCID 属于不同数据源。[查找表索引](lookup-index.csv)

## 数量与分类

共 3,057 条。当前 PC 图示路径使用简化点 `Simplified`（756）、线 `Lines`（275）和普通边界 `Plain`（342），合计 1,373 条。在相同几何上使用另一图示方式的 `Paper`（1,335）和 `Symbolized`（349）统一标为 `alternate-mode`。这两种图示方式在正式范围评估中保留待定。

| 当前三表状态 | 行数 | 实际含义 |
| --- | ---: | --- |
| `sampled` | 20 | 含四个分散残骸直接查找条目，以及线状浮障和面状拦浮设施各一个条目。 |
| `partial` | 7 | 两个陆地面条目缺名称，一个覆盖条目待核对 DATCVR01。两个沉船和两个碍航物、岩礁条件入口已核对下述场景，完整过程仍待逐项复验。 |
| `unverified-branch` | 126 | 103 条航标、3 条岸线及 20 条碍航物分支已有相关类和几何的代码入口，仍待对照相应查找条件逐项核实。 |
| `unverified-empty` | 24 | 参考表给出空绘图指令。需验证筛选顺序和选中空指令后的实际画面；对象整类未读取不能证明这条分支正确。 |
| `gap` | 562 | 559 条基础地理或元对象的非空规则缺少绘制入口，另有 3 个未知对象的通配回退入口。 |
| `outside-input` | 355 | 304 条来自字典明示的 17xxx 内河扩展，51 条属于航海员叠加对象，如光标、自船和航线点。本阶段仅处理海上 ENC 输入。 |
| `review` | 279 | 165 条涉及 `$AREAS` 等制图辅助类，107 条未在固定版字典找到明确来源，另有 7 条对象几何需与产品规范核对。 |

三张表中有 743 条匹配 GDAL 编号小于 1000 的地理或元对象名称，共 170 类。其中 7 条的几何和 GDAL 列表不一致，涉及 `SLOGRD/Line`、`SLOTOP/Point`、`M_SREL/Line` 和 `M_NPUB/Point`。反向检查还找到 11 个字典组合在三张表中缺少同名直接条目，即 `CANBNK` 的面和线、`LAKSHR` 的面、`M_HDAT`、`M_PROD`、`M_UNIT` 各自的面、`RIVBNK` 的面和线，以及 `SQUARE` 的点、线、面。复审时须区分产品编码限制、无需墨迹、通用回退和确有缺项。

## 从记录定位预期与实现

默认命令校验两份源文件指纹，从头遍历记录，并将生成的分组、每组对象、数量和全部序号与仓库 CSV 比较。仅需 Python 标准库。变更审核结论后可用 `--update-index` 重建索引，应同时复查本页的计数、断言和场景。

```powershell
$symbols = 'D:\OpenCPN\s57data\chartsymbols.xml'
$classes = 'D:\OSGeo4W\apps\gdal\share\gdal\s57objectclasses.csv'
python tools/audit_lookups.py $symbols $classes
python tools/audit_lookups.py $symbols $classes --object WRECKS
python tools/audit_lookups.py $symbols $classes --row 1299
```

`--all` 展开全部记录，每条输出表、几何、区分大小写的对象、属性匹配条件、显示类别、优先级、绘制操作种类，以及关联的条件过程、审核范围、状态和场景。用该行的源文件顺序查看准确指令、符号名和颜色；调用 CS 时还要查看相应过程。仅仅加载对象或看到一种相似颜色不能覆盖这些操作。[OpenCPN 条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp)

固定合成视口和真实样本的复跑方式见[水陆要素](../design/day-portrayal.md)、[水深与测深](../design/depth-portrayal.md)、[航标与点选](../design/navigation-portrayal.md)及[三色对照](../design/chart-palettes.md)。例如 `day_chart` 的西海岸真实底图用例还需要对应指纹的 `US3WA03M.000`。

| 索引中的场景 | 源 lookup RCID | 预期和实际断言 |
| --- | --- | --- |
| `depth-unknown`、`depth-fill` | 32075、32076 | 深度上下界皆缺时画无数据底色、交错短横及边线；常规水域按阈值填色。`DepthPortrayalTest::colorsAtFixedViewport` 核对三张色表，`DayChartTest::realChartReferencePixels` 核对日间真实水域采样点。 |
| `coast-dashed`、`coast-quality` | 31791、31792 | `DayChartTest::coastlineStylesAndUnknownDepth` 核对 CATCOA=8 的虚线间隙，以及缺省分支中低定位质量和雷达显著岸线。另三个 CATCOA 分支使用同一代码，保留为未单独覆盖。 |
| `depth-line`、`contour` | 31804、31805 | `DepthPortrayalTest::encodedDepthAreaLine` 检查深度区间内的线状水深区；`selectPerCell`、`contourQualityAndScale` 检查按单元选深一档、虚线、普通线与安全线的 SCAMIN 行为。 |
| `sounding` | 31311 | `DepthPortrayalTest::digitsAndQuality` 和 `colorsAtFixedViewport` 覆盖米制码位、质量记号和安全水深两侧的色名。符号的物理尺寸仍待正式参考标定。 |
| `lateral-marks`、`lights` | 31094、31095、31183 | `NavSymbolsTest::lateralMarks` 分别核对绿罐和红锥；`NavUiTest::lightedBuoy` 在实际存储为 BOYSHP=4 的巴尔的摩红浮标处核对灯质和红色像素。灯弧和特定窄扇区另见 `lightSectorsAndTopmarks`。 |
| `daymark-priority`、`topmarks` | 31155、31539、31540、31314 | `NavPortrayalTest::safetyAndDaymarkPriority` 核对 TOPSHP=19 昼标与安全线、浮标的次序；`NavSymbolsTest::lightSectorsAndTopmarks` 核对两个扫帚顶标和 TOPSHP=3 的默认空图形。 |
| `land-name`、`coverage-boundary` | 32120、32136 | 陆地面保留内环且显示 LANDA，尚无该行所需的陆地名称。有效覆盖、孔洞和接边已通过 `CoverageTest::noDataAreas`、`ViewportUiTest::coastAndTwoHarbors`；显示覆盖界线的条件过程仍要单独复验。 |
| `wreck-remains`、`wreck-safety` | 31348–31350、32275–32277 | `wreck_portrayal` 核对点面分散残骸在有、无 VALSOU 时的选择。`wreck_reference` 核对港图和 IHO 三处沉船的笔迹、原始对象、设置变化和优先级。普通危险圈采用 IHO 可核实的 WRECKS05 分支，保留与桌面 WRECKS02 的差异。[四处沉船复验](wrecks.md) |
| `floating-obstructions`、`obstruction-safety` | 32157、31855、31251、31328 | `obstruction_reference` 使用五处真实记录核对浮动线面、两种出水点和 10 米水下岩礁，分别观察边界虚线、符号和深度设置的影响。默认点状条件入口保留为部分覆盖。[碍航物与岩礁](obstructions.md) |

## 缺项的复现场景

将筛出的每条记录按其 `table / object / geometry / predicates` 选取一个满足条件的对象；缺省记录须排除更具体的匹配。核对源查找表返回的指令、条件过程与图示优先级。固定输入版次/更新、视口、比例尺、深度设置和色表，在相邻位置留一个不命中该条件的对照。已运行的场景见上表；下表是后续独立复验的入口，需补原始样本、指令分支和实际结果。正式 IHO S-64 海图显示数据可补充场景，但其一次重放只覆盖该数据触发的分支。

| 索引中的场景 | 补测或修复时的对照 |
| --- | --- |
| `underwater` | 08.2 的五处真实对象覆盖四个入口。其余 20 个入口仍需按各自的几何与属性组合独立核对，包括障碍地、锚系设施及普通线面条件过程。[五处原始对象](obstructions.md) |
| `dredging` | 在疏浚、扫测、未测水域和普通水域接界处观察填色和图案。例如 `DRGARE` 32081 调用 DEPARE01。核对选中的对象类、深度区间和覆盖边缘。 |
| `restrictions`、`traffic` | 在限制区或锚地边界两侧分别核对禁限图示，在航道和分道区域核对箭头、边界线型和方向。例：`ACHARE` 32037、`FAIRWY` 32090。 |
| `structures`、`other-aids` | 在港池中查看岸工、桥梁或架空设施与岸线的重叠关系，另对照灯船、无线电航标和雾号的标记、文字及来源。例：`SLCONS` 32216、`LITVES` 31185。 |
| `land-geometries`、`land-name` | 选陆地面内带名称的记录及相邻点、线状陆地，分别核对地名、点符号和边线。区域填充的证据不覆盖另两种几何。 |
| `nav-variants`、`coast-dashed` | 为索引中每种未验证的属性组合重放，避开优先级更高的组合。分别检查符号笔画、颜色、名称锚点或岸线间隙，并确认缩放阈值两侧的状态。 |
| `meta-portrayal`、`coverage-boundary` | 选择相邻质量区或覆盖变化边界。例如 `M_QUAL` 32144，对照质量区图案和边线随设置显示的行为。 |
| `other-point`、`other-line`、`other-area` | 按行号将剩余点、线、面拆成具体对象场景。分别对照源行指定的点符号与名称、线型与标注、填充与边界。某些行还调用 CS，须核对其实际分支。 |
| `empty-rule`、`unknown-object` | 明确选中一条空分支，检查该对象无对应墨迹；另用查无具体记录的对象，分别对照三张表自己的通配回退。 |
| `display-mode`、`catalog-geometry`、`source-scope`、`other-input` | 保留模式、几何冲突、来源待查和其他输入的区分。用 ENC 使用对象目录、正式显示库和测试数据确定正确范围，特别注意 ECDIS Chart 1 的制图辅助记录。 |
