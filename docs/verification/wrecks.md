# 08.1 沉船绘制复验

## 四处源记录

经纬度按经度、纬度排列，水深以米计。NOAA 采用 US5BALBA 第 6 版，顺序应用到更新 3。IHO 采用 AA5DBASE 第 1 版、更新 0。用 OGR 的几何相交运算逐一查询 DEPARE 和 DRGARE，四处分别只与表中一个水深面相交。

| 单元、RCID | 实际位置及属性 | 相交水深面 | 安全等深线、安全水深均为 10 米时的图示 |
| --- | --- | --- | --- |
| US5BALBA #352 | 点 (−76.5779364, 39.2159234)，`CATWRK=1`、`WATLEV=3`、`VALSOU=3.1`、`EXPSOU=1`、`QUASOU=6`、`SCAMIN=29999` | #373，1.8–3.6 | 普通点状沉船，3.1 米小于请求的安全等深线 10 米。绘制 DANGER51 半透明填充点圈和 3.1 米标深，文字组 21 开启时显示 Wk。关闭独立测深点后仍能看到、选中该沉船。 |
| AA5DBASE #112 | 点 (9.8542193, 10.0117818)，`CATWRK=2`、`WATLEV=2`，无 `VALSOU` | #111，10–30 | 上露船体 WRECKS01，灰色。原始记录中的水深保持缺失。 |
| AA5DBASE #113 | 点 (9.8469977, 10.0054839)，`WATLEV=3`、`VALSOU=10` | #111，10–30 | 沉船水深和水深面下限同时等于安全线，显示洋红色孤立危险标志 ISODGR51，优先级 8。 |
| AA5DBASE #77 | 面，内部探针 (9.866, 10.013)，`CATWRK=2`、`WATLEV=2`，无 `VALSOU`；外环引用空间边 #90，`MASK=2` | #111，10–30 | 出水部分以 CHBRN 棕色填充，实线边界用 CSTLN。面内可选 #77，南边外的水域不能选到该记录。 |

IHO S-64 第 73 页的基本显示图采用日间、1:60 000、两项水深均为 10 米和符号化边界。图中最南侧水带可以从西向东找到 #113 的洋红圈叉、其东北方 #112 的灰色上露船体、再向东的 #77 棕色面。这里复核沉船图形；整页显示类别和其他对象由后续任务复核。[IHO S-64 3.0(.3)，§3.1.1](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=73)

## 分开改变安全等深线和安全水深

| AA5DBASE #113 的请求安全等深线 | 安全水深 | 期望的实际画面 |
| --- | --- | --- |
| 10 | 10 | ISODGR51；在安全水域中，此沉船达到危险判定阈值。 |
| 5 | 10 | DANGER52，点圈内透出水域，保留 10 米标深。普通点圈按请求的 5 米选取。单元实际可选中的等深线仍是 10 米。 |
| 5 | 9 | 仍为 DANGER52，水域透过圈内可见。5.14.2 的 SNDFRM02 在选数字色前给正深度加 0.01 米，10 米标深在安全水深为 10 和 9 米时均选深水数字。 |
| 15 | 10 | DANGER51，圈内半透明，保留 10 米标深。周边水域下限 10 米已浅于请求值，进入普通沉船分支。 |

普通有标深点状沉船的实现基线为 OpenCPN 标签 `Release_5.14.2`（`bd6986a08`）。WRECKS02 在普通点分支以“最浅水深低于请求安全等深线”为 DANGER51 的条件，等于或大于时选 DANGER52。两者都生成 Wk（文字组 21）和独立于文字组的标深。#352 的图块取自同版配色图集。项目尚未取得目标版 IHO S-52 Annex A 4.0(.4) 完整显示库，该版对 #352 的正式预期待任务 08.7 对版。[OpenCPN 条件判断与文字指令](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp#L3395) · [同版符号资源](https://github.com/OpenCPN/OpenCPN/tree/Release_5.14.2/data/s57data) · [IHO 资料状态](s52-sources.md)

## OpenCPN 条件过程及整图对照

### 点状与面状条件分支

对 `Release_5.14.2` 的 `WRECKS02`、`_DEPVAL01`、`_UDWHAZ03`、`CSQUAPNT01` 和 `SNDFRM02` 原函数进行了两次独立编译和运行。每次输入 87 组点属性及相同的 87 组面属性，记录完整绘制指令和原函数实际写回的 `DISPLAYBASE` 标志。两次 174 行 TSV 的 SHA-256 均为 `1f582ea42a3f595739e442f246f1c9c8c61f1401fcc3435809755544b2b8fde0`。这些是受控属性组合。真实图幅的坐标、空间关联和像素另见上表及独立整图。[原始指令与输入](../../tests/data/portrayal-reference/wrecks02-cases.tsv) · [源码采集器](../../tools/capture_opencpn_hazard_rules.py) · [SDK 逐行比较](../../tests/wreck_portrayal_test.cpp)

| 输入 | 原版输出中可观察的行为 |
| --- | --- |
| 无 `VALSOU`，`CATWRK=1` | 推定 20 米，仅供孤立危险判断。安全等深线和关联水域浅限都为 20 米时可升级，水域浅限降为 19.99 米时不升级。 |
| 无 `VALSOU`，缺 `CATWRK` | `WATLEV=3` 推定 0.01 米，`WATLEV=5` 推定 0 米。非孤立普通点缺 `CATWRK` 或 `WATLEV` 时不产生普通沉船主符号。 |
| `QUASOU` 列表含 7 | 点与面均跳过孤立危险判断。有测深的点还在 `Wk` 后、标深前输出净空图示 `WRECKS07`。 |
| 面的已知 `VALSOU` 在 20 米两侧 | 普通面在 20 米用黑色点线并标深，20.01 米用黑色虚线，省略数字。该边线阈值固定，数字深浅色由安全水深控制。 |
| `QUAPOS` 为 2 至 9 | 4、5、7/8 分别给出 `QUAPOS01`、`QUAPOS02`、`QUAPOS03`，其余给出 `LOWACC03`。固定版图集缺 `LOWACC03`，沿用上游缺图回退 `QUESMRK1`。面还给出 `LC(LOWACC41)`，中心质量标记排在测深前。 |

复现时，在 x86 MSVC 开发者命令行运行原有采集器，并追加 `--wreck-matrix` 指定 TSV 输出。SDK 的 `wreck_portrayal` 测试逐项对照每行指令和显示类别。`CATWRK=3` 的分散残骸由查找表中的直接指令先行处理，另由该测试的 `distributedRemains` 用例覆盖。[上游 WRECKS02](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp#L3239-L3533) · [上游危险判断](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp#L482-L620) · [上游质量符号](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp#L2177-L2215)

### AA5OTHER 中缺少属性的沉船

`AA5OTHER.000` 第 1 版、更新 0 中的点状沉船 #63 缺少 `VALSOU`、`CATWRK` 和 `WATLEV`，邻近的 #62 编码为 `CATWRK=3`。固定相机为北纬 10.01313°、东经 10.2831°，实测比例尺约 1:7745。发布版 OpenCPN 在两次隔离启动中生成相同的 2122 × 1203 RGB 帧。以锚点为中心检查 91 × 91 像素窗口，#63 周围是均匀水色，#62 的分散残骸图示有 379 个像素与水色不同。修复前 SDK 在 #63 处多画 877 个像素。[原版完整画面](../../tests/data/portrayal-reference/aa5other-wrecks-opencpn-gl.png) · [原版相机、程序、输入与指纹](../../tests/data/portrayal-reference/aa5other-wrecks-opencpn-gl.json)

修复后的 Qt GL 和原生 GL 分别重绘完整视口，两次均为 **0 / 2,552,766 像素差异**，RGB SHA-256 为 `ae90b06f27812eee47cf5bbb2f158e0487a9a4b5698cac0879055392c83d0cd7`。在启用 `ENC_TEST_OPENCPN_PIXELS` 的固定环境构建中，运行 `ctest --test-dir build/task15 -C Release -R '^opencpn_s64_wrecks_native$' --output-on-failure` 可复放原生整图。

### 巴尔的摩港实图

用固定标签的原始 WRECKS02 及其调用的深度、质量和孤立危险函数独立重放 #352。输入为表中的 S-57 属性、水深面 #373 和 10 米安全设置，米制。上游依次输出 `SY(DANGER51)`、`TX('Wk',3,1,2,'15110',2,0,CHBLK,21)`、`SY(SOUNDS13)` 和 `SY(SOUNDS51)`。仅把安全等深线改为 3.1 米，首指令变为 `SY(DANGER52)`。以 QUASOU=7 构造安全净空用例时，上游在文字之后、数字之前插入 `SY(WRECKS07)`。[条件函数源代码](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp#L3239) · [SDK 规则与原始图块回归](../../tests/wreck_portrayal_test.cpp)

| OpenCPN 软件绘制 | OpenCPN 桌面 OpenGL | SDK 的 Qt MapView |
| --- | --- | --- |
| ![软件绘制的 DANGER51、3.1 米标深和右侧 Wk](images/opencpn-wreck352.png) | ![同相机下 OpenGL 绘制的点圈、标深和 Wk](images/opencpn-wreck352-gl.png) | ![SDK 正常海图视口中的沉船点圈、标深和 Wk](images/sdk-wreck352.png) |

在本机以独立配置运行 OpenCPN，启动日志标识为 `5.14.2-0+37fcbab`。该构建对应提交与上述源码标签之间，海图绘制代码和符号资源相同。仅加载本文的 NOAA 单元，按 #352 的坐标居中，北向上。1:12 000 时附近的 Ferry Point 地名与标深相邻，围绕中心放大一档后按界面实际显示的 1:5 900 截图。对象查询在此处返回 WRECKS，坐标为 39°12.9554′N、076°34.6762′W，VALSOU 为 3.1 米、QUASOU 为 6、SCAMIN 为 29999，下方 DEPARE 为 1.8–3.6 米。

两种后端均使用日间普通配色、简化点、米制，安全等深线和安全水深均为 10 米。打开 ENC 文字，显示包括 Wk 在内的可选文字，关闭独立测深。配置中 ChartTexts 字体为 Microsoft YaHei UI，海图符号和文字缩放偏移均为 0。GL 日志报告 Intel Arc Graphics、桌面 OpenGL 4.6.0、驱动 32.0.101.8132。两图均从 1064 × 633 的窗口抓图自 (490,261) 原尺寸裁剪。点圈内可见 3 和下移的 1，右方为 Wk。截图有压缩，精确颜色和透明度另取原始显示图集核对。

分别在相同相机下关闭 ENC 文字，Wk 消失，3.1 米标深保留。在标注区比较开关前后，取开启时 RGB 各通道均低于 100、关闭后各通道增亮超过 35 的像素。软件绘制的 Wk 深色笔迹宽 21、高 11 像素，左上角位于裁剪图 (49,49)。GL 的笔迹宽 22、高 12 像素，左上角位于 (56,46)。依据原图块的锚点和关闭文字后点圈轮廓，估计软件绘制和 GL 的标位分别位于裁剪图 (41,57) 和 (42,58)，误差约一个截图像素。

SDK 对照图由 Windows 上普通 Qt MapView 的 QPainter 绘制。在同一港图第 6 版更新 3 上，以 #352 为中心，设为北向上、1:5 900、日间、简化点、米制，两项安全设置均为 10 米，关闭独立测深，开启文字。视口为 640 × 480 逻辑像素，逻辑 DPI 为 96，设备像素比为 2。原尺寸裁取 159 × 106 逻辑像素，地理锚点在裁图 (41,57)。Windows 系统消息字体为 Microsoft YaHei UI 9 pt，SDK 依固定版本的规格用 10 pt 字体的 X 宽确定偏移，以 11 pt 绘制 Wk。[上游字体选择](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L2472) · [SDK 文字轮廓](../../sdk/qt/hazard_symbols.cpp)

仅关闭 SDK 文字组 21，按上述相同的 RGB 阈值测得 Wk 笔迹左上角相对锚点为 (+15,−12)，宽高 22 × 12。上游 GL 为 (+14,−12)、22 × 12，横向位置相差约 1 像素。上游软件绘制为 (+8,−8)、21 × 11，它在横向偏移中另乘 Windows DIP 因子，纵向也采用不同的基线换算。SDK 的 Qt 和原生后端共用按上游 GL 分支计算的轮廓。[上游 GL 文字定位](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L1947) · [上游软件文字定位](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L2259)

图中仍可见其他要素的差异。SDK 等经纬投影视口在沉船附近显示 `Curtis Bay` 和 `M`，上游裁图显示 `mud`。本次核对的对象是 #352 的点圈、标深和文字，外围要素选择、名称和位置仍需分别对照。

## 任务 08.1 的历史实窗记录

2026-12-05 的 Windows Qt 实窗曾按公开 IHO 历史流程复验。该实现对 #352 选 DANGER01。#113 在上表四组设置下依次显示 ISODGR01、DANGER01、DANGER02、DANGER01。关闭普通测深后 #352 仍显示 3.1 米。#112 点选为上露沉船且无 VALSOU。#77 面内首先命中沉船，南侧边界外只命中 #111。上表列出任务 15 采用的 OpenCPN 预期。[历史 WRECKS05 点状分支](https://docs.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Redline.pdf#page=234)

## 重跑

从仓库根目录运行，`ENC_S64_DISPLAY_DIR` 指向解压后含 `Base/ENC_ROOT/AA5DBASE.000` 的目录。测试页的 SHA-256 为 `012d08bfc42a3c7e7a2e2032020365bb76eca00501efb9ae2c42975c4c77c743`；仓库自带的 NOAA 交换集位于 `tests/data/updates/US5BALBA.zip`。[参考数据与获取说明](s52-sources.md)

```powershell
$env:ENC_REQUIRE_REFERENCE_PORTRAYAL = '1'
$env:ENC_S64_DISPLAY_DIR = (Resolve-Path 'build/task081/iho-s64').Path
cmake --build build/task14 --config Release --target wreck_reader_test wreck_portrayal_test wreck_reference_test reference_scene_test
ctest --test-dir build/task14 -C Release -R '^(wreck_reader|wreck_portrayal|wreck_reference|reference_scene)$' --output-on-failure
```

`wreck_reference` 读取真实单元，采集正常 MapView 的画面和点击清单。#352 与仅移除沉船图层的同一画面对照，排除附近测深和等深线的干扰。#77 检查内部、同一条边上三个位置及外侧水域。#113 在同一份已加载单元上改变设置，再恢复原始画面。为单独检验优先级，测试最后在 #113 的位置额外叠加一条优先级 7 的合成岸线，核对升至 8 的危险物在其上方、普通优先级 4 的沉船在其下方。真实交换集保持原样。

原严格检查的 1440 × 1440 视口中，#352 中心命中 `DEPCNT #577、WRECKS #352、SOUNDG #1868、DEPARE #373`；#112 命中 `WRECKS #112、DEPARE #111`。在固定投影下把显示比例尺分母从 200000 改为 200001，#113 的普通符号消失，安全等深线为 10 米时仍能看到并选中孤立危险符号。可选的“在浅水区另显示孤立危险”模式和正式显示库全量验收留待后续核对。
