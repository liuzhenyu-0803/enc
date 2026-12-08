# 桌面显示库逐行核查

固定 OpenCPN 5.14.2 的五张查找表共有 **3057 条源记录**。Qt 已接入五种模式。审核索引分别记录源行是否被替换、调用路径、指令与资源的静态检查、独立属性输入命中的行，以及有固定预期的图像抽样。[分组索引](lookup-index.csv) · [固定版显示库](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) · [IHO 参考资料和版本](s52-sources.md)

## 身份和选行

| 表 | 源记录 | 可参与匹配的候选 |
| --- | ---: | ---: |
| 简化点 Simplified | 756 | 753 |
| 纸图点 Paper | 1335 | 1329 |
| 线 Lines | 275 | 275 |
| 普通面界 Plain | 342 | 338 |
| 符号化面界 Symbolized | 349 | 345 |
| 合计 | 3057 | 3040 |

源序号从 1 开始。7 条记录被同表同 RCID 的末次定义替换，其中 4 条为同类 ACHARE、LNDARE，3 条为简化表中跨类替换的 notmrk（1488–1490 行），另有 10 条记录与先选的一行具有完全相同的属性条件。源行、替换关系和候选数均可重建。例子包括 Plain/ACHARE 第 3 行被第 3045 行替换，Plain/LNDARE 第 85 行被第 3047 行替换。显示库 RCID 与原海图中的要素 RCID 独立编号。

每条有效定义都有一组独立构造的输入，包含对象类、表、已知值、属性存在或缺失等条件。按谓词数降序、XML id 升序排序，两者并列时取后插入的行。3040 条候选中，3038 条在构造的属性下命中本行。另两条是包含 `DRVAL1?` 和 `DRVAL2?` 的 DEPARE，固定版程序对问号不加匹配分，所以第 40、380 行的见证分别选中缺省行 41、381。通用选行与专用水深着色路径的实图结果分别记录。精确的替换目标见 `selected_row`，本次输入实际可期望的行见 `witness_row`。同一条件行能否经别的合法真实编码选中，仍需结合 ENC 编码约束检查。[上游查找表排序](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L220) · [独立生成输入](../../tools/lookup_witnesses.py)

## 范围和调用路径

任务 15 将固定标签的 `FindBestLUP`、排序函数及 RCID 替换循环独立编译运行。测试外壳适配 wx 容器和属性表示，从同一份显示表构造上游和 SDK 的输入。3,050 组有效源定义、3,312 组列表增尾、倒序或缺字段变体和 15 个单独控制用例，共 6,377 次查询，选中的 RCID 逐次相同。五张表分别覆盖普通面 532、符号化面 547、线 313、简化点 1,428、纸图点 3,557 次。未知类别按关闭 SDK 扩展回退的入口比较。此处核对选行，条件指令及成像另按对象验证。[上游原函数](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L811) · [可重复执行的 SDK 批量校验](../../tools/audit_lookups.py)

3040 条候选中，1764 条的类、几何匹配 GDAL 编号小于 1000 的地理或元对象，10 条类名匹配而几何待确认，5 条为各表的未知对象回退。另有内河 628 条、航海员叠加 90 条、制图辅助等字典类 283 条和无法从同版字典确定来源的 260 条。正式适用范围以海上 ENC 产品规范及目标显示库为准。[固定版 GDAL 字典](https://github.com/OSGeo/gdal/blob/v3.12.3/ogr/ogrsf_frmts/s57/data/s57objectclasses.csv)

索引的 `route` 区分通用要素、纸图航标、原生水深与岸线、危险物、原生航标、陆地底图与名称、未知对象回退和其他输入。它表示实际派发位置。每行的属性、类别、优先级、操作类型、CS 名称和源资源问题均可按行展开。[SDK 读取入口](../../sdk/src/day_chart.cpp) · [查找表编译](../../sdk/qt/chart_lookup_items.cpp) · [显示及点选次序](../../sdk/qt/feature_query.cpp)

## 指令、图形与条件过程

逐条检查 AC、AP、LS、LC、SY、TX、TE、CS 的参数个数和固定文字格式，以及三张色表中的色名。对图形另查 HPGL 操作与笔色、位图矩形是否落入三张原始 PNG 的范围。同名矢量与位图共存时，核对采用的矢量定义。空指令仍是有效结果，50 条候选符合这一条件。9 条有闭括号缺失或多余，`syntax` 保留原始问题，解释器按单条指令解析。[资源检查](../../tools/lookup_resources.py) · [Qt 图形解释](../../sdk/qt/lookup_graphics.cpp) · [Qt 绘制操作](../../sdk/qt/lookup_paint.cpp)

92 条候选引用的名称在固定 XML 的对应原始资源库找不到。SDK 的补充图形、名称归一和专用危险物路径处理其中 35 条。余下 57 条的原名见 `unresolved_resources`，包括内河 46 条、来源未明 8 条、制图辅助 2 条，以及 1 条含有超出对象字典属性的海上对象记录。按海上对象查找，原库缺项分布如下。

| 原始缺项 | 候选行 | 运行时和验证范围 |
| --- | ---: | --- |
| SY(FLTHAZ02) | 16 | OBSTRN/UWTROC 专用过程有独立图元，存有浮障点线面的实图控制点。各查找行仍分别保留证据等级。[障碍物控制点](obstructions.md) |
| SY/LC(NEWOBJ01) 及带空格的同名记录 | 5 | 采用公开符号定义，查找引擎专项检查新对象和编码指令。 |
| SY(ESSARE01)、SY(PSSARE01) | 4 | 从公开符号附册补中心标志，边界使用源 XML 的 LC(ESSARE01)。AA5STNDR #85 与 #86 分别核对。[实图用例](traffic-land.md) |
| LC(ARCSLN01) | 2 | 普通与符号化面界均使用补入的群岛海道线型。专项核对图案重复和三角形墨迹。[群岛海道符号图示](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=486) |
| SY(DGPS01DRFSTA01)、SY(BOYSPH79)、SY(TOPSHP33) | 3 | 差分站使用 DRFSTA01。BOYLAT 的图形按锥形和上下两色选 BOYCON79，纸图昼标沿用 TOPSHP29 形状并按输入交换红绿。独立图形测试核对了这三处。[图形断言](../../tests/lookup_engine_test.cpp) |
| SY(BCNCON81) | 1 | 源行 1782 要求 BCNSPP 含 BOYSHP=1。字典给该立标登记的是 BCNSHP，未登记 BOYSHP。人工构造这些属性可以选中该行，符合本版对象字典的海上 ENC 无法编码此组合。保留源库缺名和字典差异，见 `dictionary_absent`。 |

所有 1764 条基础地理或元对象候选所引用的条件过程均有对应代码入口。开发回归分别检查限制区和附加限制、定位质量、岸工、深度、测深、灯光、顶标、水下危险、覆盖界线及新对象的编码指令。不同条件分支及正式库差异需对照相应场景。还有 16 条来自其他输入或来源未明的候选，在映射的派发路径内缺少对应 CS，包括内河及小写对象的 DEPARE02、OBSTRN04、TOPMARI1 和自船等航海员对象。使用 `unhandled_cs` 查看具体行。[新对象和覆盖过程](../../sdk/qt/lookup_conditions.cpp) · [条件限制](../../sdk/qt/traffic_rules.cpp)

## 有独立预期的抽样

| 已登记的入口 | 可复验的内容 |
| --- | --- |
| 水深、岸线、测深 | 三色、浅深分界、未知水深、普通和低质量岸线、按单元选线及测深位数。[水深规则](../design/depth-portrayal.md) |
| 航标、沉船及障碍物 | 已知形色、灯弧、同位优先级和具体安全条件分支。[航标](../design/navigation-portrayal.md) · [沉船](wrecks.md) · [障碍物](obstructions.md) |
| 疏浚区、未测水域、海藻和海床 | AA5DBASE、AA5OTHER 及港图更新链的水深、边界、安全线、海藻点和面。[海床控制点](seabed.md) |
| 地标、陆地点线、桥梁、航行区域 | 原图名称、显著性、方向、填充、边界、敏感区标记、叠画和实际命中。文字组 29 的保护区正例使用构造属性。[两组重放](traffic-land.md) |

索引中 `sampled` 的 32 条有独立场景预期，`partial` 的 14 条已有部分绘制或条件断言。2994 条尚未登记独立场景预期。另有 366 条候选得到下面的位图级证据。该项只验证直接 SY 的符号墨迹、配色、尺寸和定位。目标版本 IHO Annex A 4.0(.4) 完整资料、配套 Chart 1 和对应的逐分支对照仍是正式覆盖结论的依据。[版本和获取条件](s52-sources.md)

### 位图与定位的独立像素核查

从固定 XML 独立筛出所有直接引用并使用原位图的 450 个符号。输入文件按 SHA-256 锁定。对三个配色同时画原向和顺时针 90°，共 2700 帧。固定为 79.375 DPI，此时图集一格 0.32 毫米，刚好投影为一个像素。期望画布直接复制对应 PNG 的原像素，用整数坐标从定位点推算旋转，包含符号外的透明区。SDK 的 SY 调用使用同一标位，然后逐个比较画布所有预乘 RGBA 通道。[像素用例与三张图集指纹](../../tests/lookup_atlas_test.cpp)

在 Qt 5.15.2 下，把同一组裁下的图块直接交给 QPainter 时，关闭平滑采样的 2700 帧均与整数参考完全相同。开启平滑采样后，原向的独立裁块仍完全相同，旋转产生最大 2 个色阶的通道差异。SDK 使用完整 PNG 的子矩形，原向实测最大 1 个色阶，旋转实测最大 2 个色阶。验收允许这两档舍入差异，坐标逐像素对齐。

2688 帧直接对照原 PNG。另外 12 帧来自三种符号的黄昏、夜间空切片。BCNSTK82、BCNSTK83 和 TOPSHPD5 的日间切片提供完整逐像素 alpha，色块通过两套色表中的 CHBLK、CHRED、CHGRN、CHWHT 原色值独立复原，核对各配色在两种方向上都有预期墨迹。

给海上对象关联证据时，要求几何与对象字典相符、谓词可编码、见证实际命中本行、派发至通用绘图并直接引用该符号。结果为 **366 条纸图点规则，283 个不同位图**，其中 362 条标记为 `three-png`，各 2 条 BCNLAT、BOYLAT 标记为 `day-png-restored-dusk-night`。简化点在此筛选范围内使用矢量或专用路径。被替换的行、别名、借用的图形和构造新图形的实现均单列。本次不以单个 SY 的比较扩大文字、条件、图层顺序及整行的证据。用 `--all` 查看每条记录对应的 `atlas_symbols`。

## 复跑

脚本只需 Python 标准库。输入 XML 和 GDAL 对象字典各自按 LF 换行校验 SHA-256，分别为 `98aa40f56ec87706aecf282730bfc90ff197f2117ea3a7f8d21e3ecdeaaa7f81` 与 `06acd7c27d8b9cc0e02db9136aff60c9c95cfad2f5c0cbbd9cdf8aa4d07d8716`。PNG 放在 XML 同目录。默认命令重新核对仓库中的分组索引。

```powershell
$symbols = 'D:\OpenCPN\s57data\chartsymbols.xml'
$classes = 'D:\OSGeo4W\apps\gdal\share\gdal\s57objectclasses.csv'
python tools/audit_lookups.py $symbols $classes
python tools/audit_lookups.py $symbols $classes --object FAIRWY
python tools/audit_lookups.py $symbols $classes --row 3045
```

Release 版 `lookup_probe` 为 3050 条有效定义逐一比较 SDK 与独立预期的 RCID，包含 10 条谓词重复的记录。7 条已替换记录保留来源和替换目标。探针需要 Qt 与 GDAL 的运行时目录在 PATH 中。加 `--all` 展开全部原始行，加 `--update-index` 重建仓库索引。

```powershell
$env:PATH = 'D:\Qt\5.15.2\msvc2019_64\bin;D:\OSGeo4W\bin;' + $env:PATH
python tools/audit_lookups.py $symbols $classes --check-runtime .\build\task14\Release\lookup_probe.exe
```
