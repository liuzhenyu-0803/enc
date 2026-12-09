# 五张显示表的原生执行覆盖

固定版本为 OpenCPN `Release_5.14.2`。海上 ENC 的地理和元对象中，五张显示表共有 1,764 条候选，涉及 171 个对象类。以固定版对象目录和属性组合为依据，1,760 条可形成符合对象字典并选中本行的测试输入。其中 1,712 条在原生后端产生图形或文字，48 条原表指令为空，在相同设置下没有产出。独立的整图像素对照另见[巴尔的摩港实图验收](opencpn-frame.md)和[三色实图验收](native-palettes.md)。

| 查找表 | 候选行 | 产生图形或文字 | 原表空行且无输出 | 未获有效 ENC 属性见证 |
| --- | ---: | ---: | ---: | ---: |
| Simplified 简化点 | 334 | 318 | 16 | 0 |
| Paper 纸图点 | 792 | 775 | 15 | 2 |
| Lines 线 | 158 | 158 | 0 | 0 |
| Plain 普通面界 | 240 | 231 | 8 | 1 |
| Symbolized 符号化面界 | 240 | 230 | 9 | 1 |
| 合计 | 1,764 | 1,712 | 48 | 4 |

普通面与符号化面各一行 DEPARE 同时写有 `DRVAL1?` 与 `DRVAL2?`。按固定版匹配语义，缺失这两个属性时会落到另一行。Paper 的两个 BCNSPP 候选分别使用本类字典未定义的 BOYSHP 或 CATLAM。四行均保留于可导出的清单，未计入有效输入。上述统计的范围、替换行、同谓词遮蔽和未收录的对象可按[原始显示表索引](lookup-engine.md)追溯。

## 从 S-57 解码到条件指令

读图时保留对象类、几何类型、属性、SENC 绘制次序与显示过程使用的空间关系。选择简化点、纸图点、线、普通面界或符号化面界后，普通规则交给相应图形或文字解释器。含 CS 的行先执行条件过程。下表列出五张表对基础海图实际引用的 14 个名称。[五表选行原版对照](lookup-audit.md)

| 源表条件名 | 生产规则和对照范围 |
| --- | --- |
| WRECKS02、OBSTRN04 | 直接运行原版沉船、碍航物和岩礁条件函数以及 UDWHAZ03、DEPVAL01、CSQUAPNT01。沉船等物标只使用在本单元三角网中选定的关联水域。具名 OBSTRN、UWTROC 的组 26 名称交给通用文字解释器。[危险物与三角网](associated-waters.md) |
| DEPARE01、DEPCNT02 | 直接运行原版填色和等深线条件过程，按当前显示配置比较上下限、线型和类别。原表把水深两限皆缺的面交给默认 DEPARE01。已编码的等深线与线状水深区参加显示。[97 组深度条件](../../tests/data/portrayal-reference/depth-conditions.tsv) |
| SOUNDG02 | 原版通过 MP 拆开多点阵列。SDK 在解码时完成同样的逐点展开，测深和危险物共用原版 SNDFRM02 生成数字、扫测与可靠度标志。[测深设计](../design/depth-portrayal.md) |
| LIGHTS05 | 原版 LIGHTS05 转入 LIGHTS06，按灯的实际属性产生 SY、CA 和 TX。独立 wx 运行的源输出含扇区、特殊符号、文本和状态序列。[376 组灯光指令](../../tests/data/portrayal-reference/lights05-cases.tsv) |
| QUAPOS01、SLCONS03、RESARE02、RESTRN01、RESARE01 | 四个注册的过程使用原版函数，另一个名称 RESARE01 在本版没有注册，保持空输出。936 组比对涵盖海岸、岸工、区域和限制。[独立输出](../../tests/data/portrayal-reference/area-conditions.tsv) |
| TOPMAR01、DATCVR01、SYMINS01 | 顶标使用同位浮动平台与源 TOPSHP，覆盖边界和新对象的显示指令由原过程输出。[顶标对照](../../tests/data/portrayal-reference/topmar01-symbols.csv) · [固定源码与适配说明](../../third_party/opencpn/portrayal/README.md) |

本机另以 3072 像素 / 312 毫米的 SENC 密度，从 34 幅本地图及其更新完整读取 60,215 个对象条目，其中有 669 个沉船部件和 5,810 个碍航物或岩礁部件。各幅均成功解码。这项检查覆盖读取和建网，显示效果另按原版指令及固定画面核验。

## 逐行执行

每次给一个源对象填入独立产生的属性，在相机中央放置点、线或面。范围内有图幅覆盖，固定为 96 DPI、日间、全部显示组，打开元对象与质量显示。探针以 `DayChart` 作为已解码输入，执行 `ChartBase`、`BaseStrokes`、`HazardEdges`、`GeometryMarks`、`HazardMarks`、`PointMarks` 和 `LightMarks`，只归集目标源记录的实际输出。灯光、水深、危险物和基础岸线分别走生产专用入口。普通点及绘在面或线中央的符号走同一原生点绘制逻辑。

- 逐行校验选中的 RCID。AC 和 AP 分别检查归属目标对象的填充和图案顶点，LS 和 LC 检查实际边线几何。线段宽度、节距、图案像素相位需借助相应场景的画面进一步比对。
- 有效输入包含 1,298 次显式 SY。区域条件过程另有 3 次源函数生成的 SY。按指令顺序匹配相对位置、纹理坐标、颜色和透明度。期望图形从指令命名的原始资源经 SDK 单独构造，可查出错误派发或漏画，资源解释器自身的像素偏差仍需用 OpenCPN 画面检查。
- 808 行产生文字请求。对可填充的 TX、TE 属性逐字比较原文、前缀、精度、宽度和前导零。字体栅格化、字距、碰撞及最终排序由宿主参与，属于实图验收。
- 原表引用 14 个 CS 名称。13 个在固定版跳转表注册，分别为 DATCVR01、DEPARE01、DEPCNT02、LIGHTS05、OBSTRN04、QUAPOS01、RESARE02、RESTRN01、SLCONS03、SOUNDG02、SYMINS01、TOPMAR01、WRECKS02。另一项 RESARE01 没有入口，桌面版跳过该指令。每行的一组见证只覆盖对应的输入分支。[逐行探针](../../tools/audit_native_rules.cpp) · [属性生成与断言](../../tools/audit_native_rules.py)

### 岸线、岸工与航行限制

生产 SDK 直接调用固定源码的区域和质量过程。用 x86 MSVC、官方桌面包的 wxbase 与同版源函数单独生成 936 组结果，再与 SDK 的输出逐字比较。样例覆盖普通和符号化边界、全部 27 个单值限制、28 个单值区域类别、混合限制、空间精度以及岸工类别、状态、水面关系。原版 SENC 只给点要素追加空间质量，线面上的各条空间边不会改变该要素的条件过程。原版的 RESARE02 会生成 OP(6---)，其指令解释器不执行 OP，所以显示优先级沿用原表。[源函数](../../third_party/opencpn/s52/area_conditions.inc) · [生成程序](../../tools/capture_opencpn_area_conditions.py) · [独立指令表](../../tests/data/portrayal-reference/area-conditions.tsv)

76 个五表输入同时核对这组过程的源指令和实际图元。8 个 CS 产生图元，68 个 CS 没有附加绘制。后者仍有同一行的直接指令，例如符号化锚地 RCID 32377 的锚与边界由 SY(ACHARE51)、LC(ACHARE51) 绘出，未注册的 RESARE01 不追加限制符号。上表另计的 48 行是源指令整行为空。[注册表与解释器](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp) · [SDK 指令对照测试](../../tests/area_condition_reference_test.cpp)

点状沉船和面状障碍还各做两张表的成对检查，共 8 组。相同 WRECKS02 行在缺少类别、水面状态和标深时留空，给出 CATWRK=1、WATLEV=3 后出现 WRECKS04。面状 CATOBS=6 的 OBSTRN04 在浅限 5 米的水域里，WATLEV 缺失时只有面色与虚点线，WATLEV=3 时多出 FOULAR01 底纹。每组都按独立编译的原版过程返回值检查应有和应无的图形，两个点表另核对符号顶点。[沉船指令样本](../../tests/data/portrayal-reference/wrecks02-cases.tsv) · [障碍物指令样本](../../tests/data/portrayal-reference/obstrn04-cases.tsv)

## 顶标的独立原版对照

从固定 Git 标签提取并编译 `TOPMAR01`、`_atPtPos`、`GetChartFloatingATONArray` 以及 `s57chart` 把浮动平台加入索引的原始语句。小型宿主只提供字符串、数组、坐标和属性读取接口，直接运行原版函数并记录符号名。36 种 TOPSHP 输入包含缺失、0、1 至 33、表外 99。八种平台场景覆盖无平台、立标、浮标、浮灯 LITFLT、灯船 LITVES、相距 0.00001° 的浮标、普通灯、同位立标与浮标，合计 288 个上游结果。[原版条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp) · [平台索引](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp) · [原函数返回表](../../tests/data/portrayal-reference/topmar01-symbols.csv)

对 TOPMAR 和 DAYMAR 使用 Simplified、Paper 两表执行全部 1,152 组。逐组验证独立预期 RCID、是否进入条件过程、过程返回值及原生输出顶点。192 组按原版查找行进入 TOPMAR01，其余 960 组按原表直接绘制或留空。例如 TOPSHP=1 在独立原函数中无平台返回 TOPMAR22，同位浮标返回 TOPMAR02，旁边有浮标仍返回 TOPMAR22。[对照程序](../../tools/audit_native_topmarks.py)

真实文件另用 NOAA US5BALBA 的四个 DAYMAR 和 S-64 AA5STNDR 的六个 DAYMAR、一个 TOPMAR，核对两张点表的同一源记录和图形。这 11 个物标从 GDAL 解码至原生布局均已比较符号顶点。以下顶标有独立整图对照，其余十个昼标仍以图形顶点为证据。[真实数据回归](../../tests/native_marks_test.cpp)

### S-64 顶标的两种点表

AA5STNDR 第 1 版、更新 0 的 TOPMAR #196 位于东经 10.00572°、北纬 10.11207°，TOPSHP=2。原版窗口同一视口只有这一个点物标，背景还含陆面、水深区、岸线和覆盖边界。简化点表命中 RCID 31314，源指令为空。纸图点表命中 RCID 93826，执行 `CS(TOPMAR01)`，在这个没有同位浮动平台的位置返回 `SY(TOPMAR24)`。[简化点原版整图](../../tests/data/portrayal-reference/aa5stndr-topmark-simple-opencpn-gl.png) · [纸图点原版整图](../../tests/data/portrayal-reference/aa5stndr-topmark-paper-opencpn-gl.png)

每种设置都独立启动发布版两次，从 OVERLAY_CHARTS 读回 RGB。请求比例为 2.0 px/m，运行时回读两组相机相同，均为 1.12538730489 px/m、比例尺约 1:8,601；运行时 SymbolStyle 分别为 76（L）和 82（R）。切换点表只改变顶标的 158 个像素，范围为 `x=[1055,1071), y=[551,563)`。在此设备上 Qt GL、原生 GL 分别重绘两张 2122×1203 整图，四次比较均为零 RGB 差异。[简化点清单](../../tests/data/portrayal-reference/aa5stndr-topmark-simple-opencpn-gl.json) · [纸图点清单](../../tests/data/portrayal-reference/aa5stndr-topmark-paper-opencpn-gl.json)

原版采集入口为 `capture_opencpn_reference.py --s64-standard <AA5STNDR.000> --standard-scene topmark`，纸图点增加 `--paper-points`。在启用原图比对的构建目录复跑四项验收。

```powershell
ctest --test-dir build/task15 -C Release --output-on-failure -R '^opencpn_s64_topmark_(simple|paper)_(qt|native)$'
```

## 独立源码验收

固定版源代码的查表、指令解析和三个绘制循环使用相同输入与 SDK 比较。条件返回的完整指令、文字、可见性和空间边优先级由无图回归覆盖。[逐类与逐行结果](rule-source-audit.md)

## 方位与空数值

OpenCPN 的 RenderSY 会让源对象的 ORIENT 优先于 SY 的可选角度参数。原生后端已补上省略参数的矢量符号方位和显式角度的覆盖顺序。以 RDOCAL 默认矢量 RCLDEF01 检查旋转 90° 后的每个顶点，再用 NEWOBJ 的属性编码指令验证 ORIENT 覆盖字面角。TE 也按固定版跳过 GDAL 空数值标记 2147483641，避免在数字注记中显示这个值。[RenderSY 与 S52_PL_parseTE](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp) · [原生回归](../../tests/native_marks_test.cpp)

## 复跑

在已配置 Qt、GDAL 与固定版显示资源的 PC 构建目录运行。第二条命令采用 CTest 已配置的 DLL 和数据路径。

```powershell
cmake --build build/task15 --config Release --target native_rule_probe native_marks_test
ctest --test-dir build/task15 -C Release --output-on-failure -R '^(native_rule_execution|native_marks)$'
```

需要导出全部 1,764 行或重新编译并核对上游预期表时，使用本机已有安装路径。CSV 含表名、RCID、对象、几何、真实使用的属性、源指令、各类顶点数和实际文字。

```powershell
$env:PATH="D:\Qt\5.15.2\msvc2019_64\bin;D:\OSGeo4W\bin;$env:PATH"
python -B tools/audit_native_rules.py --symbols D:/OpenCPN/s57data --dictionary D:/OSGeo4W/apps/gdal/share/gdal/s57objectclasses.csv --probe build/task15/Release/native_rule_probe.exe --csv build/task15/native-rules.csv --verify-topmarks-from E:/projects/opencpn
```

剩余实图工作包括在不同岸线与浅水邻接、空间边的质量、同位符号、文字密集区及跨图幅位置，对其他条件过程的属性组合逐窗比对。PC 上的原生顶点和已验收的桌面帧不能替代移动设备的着色器、字形服务、纹理采样及 Mapbox 宿主的实机结果。
