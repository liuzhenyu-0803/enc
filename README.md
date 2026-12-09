# 海图 SDK 与 Qt Demo

SDK 提供 S-57 读取库 `enc_sdk`、可单独构建的原生 OpenGL 图层 `enc_gl` 和 Qt 宿主库 `enc_qt`。PC Demo 的普通窗口和参考场景都通过 `enc_gl` 提交海图。Qt 负责窗口、界面与交互，并为 OpenGL 提供图中文字的字形。打开海图目录后，Demo 按视口和比例尺拼接水陆要素、航标、灯光与标注。工具栏的“配色”可切换日间、黄昏和夜间。拖动地图平移，滚轮围绕鼠标缩放。点击海图上的点、线或面，在“要素属性”中查看类别、名称、来源单元和原始属性。同一位置有多个对象时，通过下拉框逐个查看。“海图单元”页保留选中单元的编图比例尺、版次和更新号。

PC Demo 启动时默认使用标准显示，并开启“避让重叠文字”。工具栏的“图示设置”可切换基本、标准和其他显示，并调整点符号、面边界和文字组。“参考场景”可直接重放疏浚区、显著地标、航道、限制区和海藻。[任务 08 复验方法](docs/verification/display-modes.md)

在“参考场景”中选择“3.1 米沉船”，可在普通窗口定位并点选原始沉船记录。[PC 原生 OpenGL 验收](docs/verification/pc-native-demo.md)

运行以下命令可打开巴尔的摩港沉船的**海图叠加场景**。测试底图和海图共用一个相机。点击沉船，关闭海图层查看该位置的底图标记，再开启海图层核对位置。示例命令使用启用测试的构建目录。[操作与控制点](docs/verification/wreck-overlay.md)

```powershell
.\build\Release\run-demo.cmd --scene overlay-wreck352
```

在“参考场景”中选择“Web Mercator · 港图三点对照”，可核对沉船、灯浮标和安全等深线在墨卡托底图上的位置。也可用同一启动器传入 `--scene mercator-wreck352`。[控制点、操作与帧耗时](docs/verification/mercator-overlay.md)

用 `--scene mercator-quilt` 打开多图幅叠加场景。在“沿岸总览”和“港图接缝”间切换，点击接缝两侧可查看各自的来源单元，状态栏可核对往返前后的解码次数。[多图幅操作与实测](docs/verification/mercator-quilt.md)

用 `--scene native-gl-chart` 打开原生 OpenGL 完整港图，平移缩放、点选真实海图要素，并切换昼昏夜色表、测深点与元对象。用 `--scene native-gl-s64-hazards` 在 S-64 图上独立切换安全等深线和安全水深。[原生整图对照](docs/verification/native-gl-overlay.md) · [Android Mapbox 接入](docs/design/mapbox-android-layer.md)

用 `--scene native-gl-wreck352` 打开“原生 OpenGL · 水深区与沉船”。可点选巴尔的摩港的水深区和 3.1 米沉船。窗口显示实际使用的图形设备。[操作与图形接口核验](docs/verification/native-gl-overlay.md)

用 `--scene native-gl-harbor` 打开“原生 OpenGL · 港图水深、陆地与岸线”，可在同一图幅缩放、平移和点选水深区、陆地、岸线及等深线。完整港图另有固定相机的 OpenCPN 5.14.2 对照，包含图幅外的底图和伸出边界的航标制度字样。[整图与差异图](docs/verification/opencpn-frame.md)

点击左侧单元可定位图幅。侧栏显示本帧使用的海图和缓存统计。取消勾选“显示海图”可在同一视口查看覆盖边界，“显示全部”返回全览。

## 在本机编译并运行

使用 x64 MSVC、CMake 3.22 或更高版本、Qt 5.15 和 GDAL 3.10 或更高版本开发包。GDAL 需要 S-57 驱动和 GEOS 支持，以便判断沉船、碍航物和岩礁与周围水域的交集。在仓库根目录通过 PowerShell 执行以下命令。海图图示使用 OpenCPN 5.14.2 的五张显示表和配套三色图集。将以下路径替换为本机已准备的数据目录和开发包位置。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=D:/Qt/5.15.2/msvc2019_64 -DGDAL_DIR=D:/OSGeo4W/lib/cmake/gdal -DENC_S52_DATA_DIR=D:/OpenCPN/s57data
cmake --build build --config Release --parallel
.\build\Release\run-demo.cmd "C:\ProgramData\opencpn\SENC"
```

双击 `build\Release\run-demo.cmd` 也可启动，再用“打开海图目录”选择样本。启动器给本次运行配置 Qt、GDAL 和坐标参考数据路径。

## 在 Demo 中复验自动选图

启用测试构建后，打开构建目录下的 `fixtures` 文件夹。里面有一张切萨皮克湾沿岸图和两张相邻的巴尔的摩港图。[样本与接边位置](tests/data/quilt/README.md)

| 操作 | 预期结果 |
| --- | --- |
| 打开目录，保持全览 | 左侧有三个单元。日间图先显示沿岸图 `US3MD1AA`。 |
| 点击 `US5BALBA` 定位，将鼠标放在该港图范围内向上滚动，直至侧栏显示约 1:24000 或更大比例尺 | 港图接管已覆盖区域。进入仅有沿岸资料的区域，沿岸图继续绘制。 |
| 查看西经 76.575°、北纬 39.224° 附近，分别点击接缝西侧、东侧和北纬 39.225° 以北 | 西侧命中 `US5BALBA`，东侧命中 `US5BALBB`，北侧命中 `US3MD1AA`。 |
| 等画面稳定，拖到相邻港区再拖回，随后按 F5 | 返回已缓存区域时命中数上升，解码次数保持原值。源文件未变时，底栏显示索引复用 3、重建 0。 |

跨两张港图和沿岸图的固定路线可在真实窗口中自动重放。结果分别记录地图响应、完整详图到达时间、内存及缓存命中。[PC 原生 OpenGL 实测与复验](docs/verification/pc-native-demo.md)

从仓库根目录运行 `python -B tools/measure_viewport_route.py build --rounds 1 --profile`，可查看后台准备、原生图层各阶段的绘制时间及 GPU 同步等待。

## 在 Demo 中复验连续更新

仓库附有巴尔的摩港单元 `US5BALBA` 第 6 版的 NOAA 原始交换集。启用测试时，CMake 将其解到构建目录的 `fixtures/ENC_ROOT/US5BALBA`。也可以手动解压 `tests/data/updates/US5BALBA.zip`。以下操作使用单独的空文件夹作工作副本，将“安全等深线”设为 10 米以复现水色对照。[样本来源和要素对照](tests/data/updates/README.md)

| 操作 | 预期结果 |
| --- | --- |
| 只复制 `US5BALBA.000` 到工作副本，用 Demo 打开该文件夹 | 自动显示一个单元，版次为 6，已应用更新号为 0。 |
| 将 `.001` 复制到同一文件夹，按 F5 | 更新号变为 1。本期更新涉及疏浚区等要素，当前日间图的岸线、陆地和水深区与基础图一致。 |
| 放大图幅右上方，加入 `.002` 后按 F5 | 仍选中同一单元，保留手动缩放的位置，更新号变为 2。西经 76.575348°、北纬 39.223290° 处从 9.1–15.2 米的蓝色水深区变为 15.2–18.2 米的浅蓝灰色水深区。 |
| 暂时移走工作副本中的 `.001`，保留 `.000` 和 `.002`，按 F5 | 该单元退出显示，“读取问题”指出缺失的更新号。把 `.001` 放回并再次按 F5，恢复更新号 2 和对应画面。 |

## 在 Demo 中复验等深线和测深值

打开构建目录中的 `fixtures/ENC_ROOT/US5BALBA`。侧栏的“安全等深线”决定突出哪条线，“安全水深”决定哪些测深数字加深，两项以米为单位，分别设置。输入数值后按回车。

| 操作 | 预期结果 |
| --- | --- |
| 保持初始安全等深线 30 米，再输入 10 米 | 港图先提示“无足够深的线”。改为 10 米后，侧栏列出实际采用的 15.2 米，图上对应线条加粗。 |
| 将安全等深线改为 9.1 米 | 港图恰有 9.1 米线，突出显示转到这条线。图幅解码次数保持不变。 |
| 打开上一级样本汇总目录 `fixtures`，把安全等深线设为 10 米，按上面的接边步骤查看西经 76.575°、北纬 39.224° 附近 | 港图 `US5BALBA`、`US5BALBB` 均采用 15.2 米，沿岸图 `US3MD1AA` 采用 10.9 米。 |
| 在 `US5BALBA` 东北角放大到 1:17000 或更大比例尺，在西经 76.5756212°、北纬 39.2238216° 附近，将安全水深从 10.0 米改为 10.1 米 | 原始测深为 10.0 米的数字由灰变深。取消“显示测深值”，数字消失，等深线保持原样。 |

真实样本的等深线档位、测深控制点、条件符号和验证范围见[水深绘制对照](docs/design/depth-portrayal.md)。

## 在 Demo 中复验航标、灯光与要素点选

1. 打开构建目录中的 `fixtures/ENC_ROOT/US5BALBA`。在图幅东北部（西经 76.5773056°、北纬 39.2145106°）放大到约 1:12000，找到 **Curtis Bay Lighted Buoy 12**。浮标与灯光的最小显示比例尺均为 1:29999。
2. 单击浮标标位，在“要素属性”的下拉框切换两条记录。`BOYLAT #14` 显示浮标名称和 `CATLAM=2`，`LIGHTS #23` 显示 **Fl R 4s**（红闪光，周期 4 秒）和原始字段 `LITCHR=2`、`COLOUR=3`、`SIGPER=4`。两条记录的来源单元均为 `US5BALBA`。
3. 点击一条可见的等深线或一块水深面，分别查看 `DEPCNT` 的 `VALDCO` 和 `DEPARE` 的 `DRVAL1/DRVAL2`。按连续更新复验步骤加载更新，在同一处重新点击，可核对记录号与深度区间的变化。

参考数据、可重复的检查和本阶段规则范围见[航标与要素查询对照](docs/design/navigation-portrayal.md)。

## 在 Demo 中复验三种配色

1. 打开构建目录中的 `fixtures/ENC_ROOT/US5BALBA`，将“安全等深线”和“安全水深”都设为 10 米。在“海图单元”页记下比例尺、实际采用的等深线（15.2 米）和解码次数。
2. 保持视口不动，在工具栏“配色”中依次选择“黄昏”“夜间”“日间”。检查水域、陆地、岸线和测深数字是否同步变色。切回日间后画面应恢复，刚才记录的三项数值应保持一致。
3. 在上节的 12 号灯浮标处放大，点选 `LIGHTS #23` 后再切换配色。浮标与灯芒保持红色系，亮度随色表变化；属性页仍显示同一盏灯的 **Fl R 4s**。三张表的预期像素与固定控制点见[配色对照](docs/design/chart-palettes.md)。

## 重放 S-52 参考场景

打开工具栏“参考场景”，选择“3.1 米沉船”。地图定位到巴尔的摩港的沉船，安全等深线和安全水深都恢复为 10 米。OpenCPN 5.14.2 对此处选用 DANGER51 半透明点圈。在文字设置中切换“21 名称”可显示或隐藏 Wk，3.1 米标深随沉船保留。点击符号，从命中要素中选择 `WRECKS #352`，属性表应显示 `VALSOU=3.1`。同一位置还可查到等深线、测深和水深区。[规则预期及实图检查](docs/verification/wrecks.md)

将 S-64 的 Base、Standard、Other 三个交换集置于构建目录的 `iho-s64` 下，同一菜单可打开三个测试页或单独定位上露沉船 #112、水下沉船 #113、面状沉船 #77。在 #113 处将安全等深线从 10 米改为 5 米，应看见孤立危险符号切换为带水深的符号。也可从仓库根目录直接启动。

```powershell
.\build\task081\Release\run-demo.cmd --scene wreck352 ".\build\task081\fixtures\ENC_ROOT\US5BALBA"
.\build\task081\Release\run-demo.cmd --scene wreck113 ".\build\task081\iho-s64\Base\ENC_ROOT"
```

四条沉船的来源、符号和复验条件见[沉船验收](docs/verification/wrecks.md)。其他要素的当前结果及首轮差异见[任务 08 绘制核查](docs/verification/s52-review.md)。

同一菜单也可定位点状碍航物 #89、浮动碍航物线 #96、面状碍航物 #74、出水岩礁 #88 和 10 米水下岩礁 #114。选择 #114 后把安全等深线从 10 米改为 5 米，洋红色孤立危险标志应变成浅水色点圈和 10 米数字。保持安全等深线为 5 米，将安全水深从 9 米调到 11 米可核对标深数字变色，DANGER51 点圈沿用同一图块。[碍航物和岩礁的预期画面](docs/verification/obstructions.md)

```powershell
.\build\task082\Release\run-demo.cmd --scene rock114 ".\build\task082\iho-s64\Base\ENC_ROOT"
```

## 验收

```powershell
$env:ENC_TEST_CELL_DIRECTORY = 'C:\ProgramData\opencpn\SENC'
ctest --test-dir build -C Release --output-on-failure
```

内存样例覆盖几何边界和点选。设置上述目录后，测试也会读取真实单元。阶段范围与后续的 S-52 绘制计划见[任务清单](docs/tasks/tasks.md)。
