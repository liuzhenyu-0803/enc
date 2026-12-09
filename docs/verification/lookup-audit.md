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

固定版的完整 `FindBestLUP` 与 `CompareLUPObjects` 可从源码独立编译。读取同版 XML 与字段类型目录，向上游原函数和 SDK 分别发出 11,781 次查询，逐次比较选中的 RCID。覆盖多谓词、单值枚举的前导零、列表顺序及附加元素、缺字段、数值空哨兵和五表未知类。E、I 属性在 SENC 中以整数比较，L 型列表和自由文本均以完整字串比较，F 型将对象的 double 与显示表的 float 精确比较。无同名行时，SDK 默认和桌面一样返回空。调用方仍可在单独诊断时显式读取 ###### 图例。五个类名长达七字节的 _RDOCAL 扩展行不属于标准六字节物标名，未送入原函数这个定长字段。[上游原函数](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L811) · [可复跑的原函数对照](../../tools/verify_opencpn_lookups.py) · [SDK 批量审计](../../tools/audit_lookups.py)

可在 MSVC 开发者环境运行 `python -B tools/verify_opencpn_lookups.py --source E:/projects/opencpn --symbols D:/OpenCPN/s57data --probe build/task15/Release/lookup_probe.exe`。运行时还核对生产表中的枚举、实数类型名与固定字典完全一致。

3040 条候选中，1764 条的类、几何匹配 GDAL 编号小于 1000 的地理或元对象，10 条类名匹配而几何待确认，5 条为各表的 ###### 图例。另有内河 628 条、航海员叠加 90 条、制图辅助等字典类 283 条和无法从同版字典确定来源的 260 条。正式适用范围以海上 ENC 产品规范及目标显示库为准。[固定版 GDAL 字典](https://github.com/OSGeo/gdal/blob/v3.12.3/ogr/ogrsf_frmts/s57/data/s57objectclasses.csv)

索引的 `route` 区分通用要素、纸图航标、原生水深与岸线、危险物、原生航标、陆地底图与名称、未知对象回退和其他输入。它表示实际派发位置。每行的属性、类别、优先级、操作类型、CS 名称和源资源问题均可按行展开。[SDK 读取入口](../../sdk/src/day_chart.cpp) · [查找表编译](../../sdk/qt/chart_lookup_items.cpp) · [显示及点选次序](../../sdk/qt/feature_query.cpp)

## 指令、图形与条件过程

逐条检查 AC、AP、LS、LC、SY、TX、TE、CS 的参数个数和固定文字格式，以及三张色表中的色名。对图形另查 HPGL 操作与笔色、位图矩形是否落入三张原始 PNG 的范围。点符号按最后发布的定义及其 prefer-bitmap 字段选择实际绘制的资源。空指令仍是有效结果，50 条候选符合这一条件。9 条有闭括号缺失或多余，`syntax` 保留原始问题，解释器按单条指令解析。[资源检查](../../tools/lookup_resources.py) · [Qt 图形解释](../../sdk/qt/lookup_graphics.cpp) · [Qt 绘制操作](../../sdk/qt/lookup_paint.cpp)

92 条候选有原始名称缺项，均保存在 `source_issues`。其中 1 条带尾随竖线的 TOWERS74 通过上游八字节键命中原图。余下 88 条 SY 和 3 条 LC 在固定版统一回退至点表 QUESMRK1，因此运行时未解析资源数为 0。该计数描述指令派发，专门的像素证据按场景记录。[固定版派发代码](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L999) · [回退资源与尺寸](lookup-engine.md)

| 海上对象原始缺项 | 候选行 | 实际绘制与验证 |
| --- | ---: | --- |
| SY(FLTHAZ02) | 16 | Qt 和原生图层均取 QUESMRK1。浮障点线面各自保留独立行证据。[障碍物控制点](obstructions.md) |
| SY/LC(NEWOBJ01) 及带空格的点名 | 5 | 点取问号原图，线取同一点 Rule 的 HPGL。 |
| SY(ESSARE01)、SY(PSSARE01) | 4 | 中心均显示原版问号，边界取原 XML 的 LC(ESSARE01)。[实图用例](traffic-land.md) |
| LC(ARCSLN01) | 2 | 普通与符号化边界均使用点表问号的 HPGL 及布局。 |
| SY(DGPS01DRFSTA01)、SY(BOYSPH79)、SY(TOPSHP33) | 3 | 三者均取原版问号。[Qt 图形断言](../../tests/lookup_engine_test.cpp) · [原生图块及线型断言](../../tests/native_marks_test.cpp) |
| SY(BCNCON81) | 1 | 源行 1782 同时要求 BCNSPP 和 BOYSHP=1。字典给该立标登记 BCNSHP，无法按本版字典编码此组合。人工提供时取 QUESMRK1。 |

1,764 条基础地理或元对象候选引用 14 个条件过程名称，固定版注册了其中 13 个。符号化锚地 RCID 32377 的 RESARE01 在原版和 SDK 中均无附加图元，该行的直接符号和边界仍执行。开发回归分别检查限制区和附加限制、定位质量、岸工、深度、测深、灯光、顶标、水下危险、覆盖界线及新对象的编码指令。不同条件分支及正式库差异需对照相应场景。还有 16 条来自其他输入或来源未明的候选，在映射的派发路径内缺少对应 CS，包括内河及小写对象的 DEPARE02、OBSTRN04、TOPMARI1 和自船等航海员对象。使用 `unhandled_cs` 查看具体行。[新对象和覆盖过程](../../sdk/qt/lookup_conditions.cpp) · [条件限制](../../sdk/qt/traffic_rules.cpp)

## 有独立预期的抽样

| 已登记的入口 | 可复验的内容 |
| --- | --- |
| 水深、岸线、测深 | 三色、浅深分界、未知水深、普通和低质量岸线、按单元选线及测深位数。[水深规则](../design/depth-portrayal.md) |
| 航标、沉船及障碍物 | 已知形色、灯弧、同位优先级和具体安全条件分支。[航标](../design/navigation-portrayal.md) · [沉船](wrecks.md) · [障碍物](obstructions.md) |
| 疏浚区、未测水域、海藻和海床 | AA5DBASE、AA5OTHER 及港图更新链的水深、边界、安全线、海藻点和面。[海床控制点](seabed.md) |
| 地标、陆地点线、桥梁、航行区域 | 原图名称、显著性、方向、填充、边界、敏感区标记、叠画和实际命中。文字组 29 的保护区正例使用构造属性。[两组重放](traffic-land.md) |

索引中 `sampled` 的 32 条有独立场景预期，`partial` 的 14 条已有部分绘制或条件断言。2994 条尚未登记独立场景预期。另有 819 条候选得到下面的位图级证据。该项只验证直接 SY 的符号墨迹、配色、尺寸和定位。目标版本 IHO Annex A 4.0(.4) 完整资料、配套 Chart 1 和对应的逐分支对照仍是正式覆盖结论的依据。[版本和获取条件](s52-sources.md)

### 位图与定位的独立像素核查

固定 XML 直接引用且按 OpenCPN 选为位图的符号有 698 个。三张 PNG 独立校验 SHA-256。在 96 DPI、设备像素比 1 下，每个纹素对应一个画面像素。分别以原向和 `ORIENT=90` 执行 SY，固定版的位图保持朝向，两种输入都与按原始 pivot 放置的 PNG 比较。共核查 4,188 帧，含边外透明区和原图透明的黄昏及夜间切片。[测试和图集指纹](../../tests/lookup_atlas_test.cpp) · [上游 RenderRasterSymbol](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L3159)

819 条可编码的海上对象候选实际命中并派发至通用绘图，直接使用 401 个不同位图。该项证据覆盖符号、尺寸、配色和定位，整行的条件过程、文字及叠画另验。`--all` 输出每条记录的 `atlas_symbols`。三种昏、夜空切片在 `atlas_evidence` 标为 `three-png-transparent-dusk-night`。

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
