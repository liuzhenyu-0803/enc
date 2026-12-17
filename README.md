# 海图 SDK 与 Qt Demo

SDK 提供 S-57 读取库 `enc_sdk`、原生 OpenGL 图层 `enc_gl` 和 Qt 宿主库 `enc_qt`。PC 窗口按视口和比例尺拼接水陆要素、航标、灯光与标注。

在「图幅目录」打开 S-57 文件夹，点按图幅查看版次、更新号与编图比例尺。点「定位到图幅」才居中和缩放。单指拖动平移，双指开合围绕手势中心缩放。右侧的加减按钮和「全览」也可直接操作。鼠标支持拖动和滚轮。点按或长按海图打开「图上要素」，查看该处坐标、相关要素和来源。多个要素可通过选择框切换，源记录在「查看原始属性」中展开。

「显示设置」包含配色、图示类别、文字避让、水深和测深设置。启动时使用标准显示和文字避让。关闭显示海图可查看目录覆盖边界。[平板交互验收](docs/verification/pc-native-demo.md#平板界面)

固定参考场景通过命令行 `--scene <id>` 运行，`--help` 可查看标识。[图示复验方法](docs/verification/display-modes.md)

运行以下命令可打开巴尔的摩港沉船的**海图叠加场景**。测试底图和海图共用一个相机。点击沉船，关闭海图层查看该位置的底图标记，再开启海图层核对位置。示例命令使用启用测试的构建目录。[操作与控制点](docs/verification/wreck-overlay.md)

```powershell
.\build\Release\run-demo.cmd --scene overlay-wreck352
```

用 `--scene mercator-wreck352` 核对沉船、灯浮标和安全等深线在墨卡托底图上的位置。[控制点、操作与帧耗时](docs/verification/mercator-overlay.md)

用 `--scene mercator-quilt` 打开多图幅叠加场景。在“沿岸总览”和“港图接缝”间切换，点击接缝两侧可查看各自的来源单元，状态栏可核对往返前后的解码次数。[多图幅操作与实测](docs/verification/mercator-quilt.md)

用 `--scene native-gl-chart` 打开原生 OpenGL 完整港图，平移缩放、点选真实海图要素，并切换昼昏夜色表、测深点与元对象。用 `--scene native-gl-s64-hazards` 在 S-64 图上独立切换安全等深线和安全水深。[原生整图对照](docs/verification/native-gl-overlay.md) · [Android Mapbox 接入](docs/design/mapbox-android-layer.md)

用 `--scene native-gl-wreck352` 打开“原生 OpenGL · 水深区与沉船”。可点选巴尔的摩港的水深区和 3.1 米沉船。窗口显示实际使用的图形设备。[操作与图形接口核验](docs/verification/native-gl-overlay.md)

用 `--scene native-gl-harbor` 打开“原生 OpenGL · 港图水深、陆地与岸线”，可在同一图幅缩放、平移和点选水深区、陆地、岸线及等深线。完整港图另有固定相机的 OpenCPN 5.14.2 对照，包含图幅外的底图和伸出边界的航标制度字样。[整图与差异图](docs/verification/opencpn-frame.md)

## 在 PC 上规划、保存和模拟航线

启用测试构建后，可从仓库根目录直接进入巴尔的摩港模拟场景。以下以本机的 `build/task15` 为例，其他构建目录按实际路径替换。

```powershell
.\build\task15\Release\run-demo.cmd --scene simulation
```

也可以打开自己的 S-57 目录，开启海图，点顶栏最右侧的「航线规划」。两种入口都使用主窗口的地图。样本是固定版本的测试资料。**仅供模拟，不能用于实航。规划和检查只比对当前目录中的海图记录，不连接 GPS，未计潮汐、动态吃水、实时交通或完整通航规则。**

1. 打开「我的航线」，点「新建航线」或打开已保存的航线。可按名称搜索、重命名、复制和删除。
2. 编辑时依次点选起点和终点。点击小圆点、引线或标签可查看坐标、重选位置或删除航点，只有起点时也可删除。按住航点拖动可调整位置，拖动航段可插入途经点。拖动时预览里程和预计用时，松手确认，按 Esc 取消。「撤销」能恢复上一步操作，包括删除、拖动、清空和采用候选。
3. 设定计划航速，按需自动规划或检查。点「完成规划」核对总航程、预计用时、首段方位与检查状态。可以返回编辑、保存或开始模拟。完成规划不会自动保存或认定可航。
4. 「保存航线」写入本机。修改已保存航线后可「保存修改」或「另存为」。返回「我的航线」会保留当前窗口的草稿。切换航线、切换目录或关闭程序前会提示处理未保存内容。
5. 「开始模拟」后才显示回放倍速、暂停与结束。蓝色虚线表示剩余计划，绿色实线表示航迹。「结束模拟」回到完成页。退出规划会暂停播放，同一窗口和目录内可继续。

保存位置和操作见[航线库验收](docs/verification/route-library.md)，回放计算见[PC 模拟航行](docs/verification/simulation.md)。

## 自动规划候选航线

选好起终点后点「自动规划」。手工添加的途经点也会按顺序保留。填写吃水、预留和单侧距离（米），点「生成候选航线」。自动规划要求单侧距离大于 0。下列命令可直接打开一组历史港图样例，起终点与参数已填，候选仍由本地海图实时计算。

```powershell
.\build\task15\Release\run-demo.cmd --scene auto-route
```

生成后点「查看全程」，按住「按住看原航线」对比。放弃或收起回到原稿。点「采用航线」更新草稿，然后「完成规划」即可保存或模拟。编辑时点一次「撤销」恢复整条原稿。再次规划时只锁定手工指定点。若没有候选，先查看失败航段及原因，也可对原稿执行「检查航线」定位。

详见[规划设计与限制](docs/design/auto-route.md)和[自动规划验收](docs/verification/auto-route.md)。

## 检查手绘航线

选好起点、终点后，点「检查航线」。输入本次模拟的吃水、预留和单侧检查距离，单位均为米，然后点「开始检查」。吃水加预留是静态水深比对阈值，和显示设置里的水深分色独立。单侧距离填 0 只检查中心线，正值检查航线两侧及转角附近。参数没有预设船况。

红色实线标出危险，橙色虚线提示需要复核的记录，灰色点线表示资料不足。蓝色计划线和没有匹配项都不能证明可通航。通过列表筛选和点选地图查看来源、里程和标深。点「地图定位」移动到选中位置，点「在本段加点」后在图面插入途经点。修改参数、航线或目录数据后须重新检查。

检查范围、判定规则与真实港图区间见[航线检查验收](docs/verification/route-check.md)。

## 在本机编译并运行

使用 x64 MSVC、CMake 3.22 或更高版本、Qt 5.15 和 GDAL 3.10 或更高版本开发包。GDAL 需要 S-57 驱动和 GEOS 支持，以便判断沉船、碍航物和岩礁与周围水域的交集。在仓库根目录通过 PowerShell 执行以下命令。海图图示使用 OpenCPN 5.14.2 的五张显示表和配套三色图集。将以下路径替换为本机已准备的数据目录和开发包位置。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=D:/Qt/5.15.2/msvc2019_64 -DGDAL_DIR=D:/OSGeo4W/lib/cmake/gdal -DENC_S52_DATA_DIR=D:/OpenCPN/s57data
cmake --build build --config Release --parallel
.\build\Release\run-demo.cmd "C:\ProgramData\opencpn\SENC"
```

双击 `build\Release\run-demo.cmd` 也可启动，再用「选择目录」打开样本。启动器给本次运行配置 Qt、GDAL 和坐标参考数据路径。

## 在 Demo 中复验自动选图

启用测试构建后，打开构建目录下的 `fixtures` 文件夹。里面有一张切萨皮克湾沿岸图和两张相邻的巴尔的摩港图。[样本与接边位置](tests/data/quilt/README.md)

| 操作 | 预期结果 |
| --- | --- |
| 打开目录，保持全览 | 「图幅目录」有三个单元。日间图先显示沿岸图 `US3MD1AA`。 |
| 选中 `US5BALBA`，点「定位到图幅」，再用手势或滚轮放大至约 1:24000 或更大 | 港图接管已覆盖区域。进入仅有沿岸资料的区域，沿岸图继续绘制。 |
| 查看西经 76.575°、北纬 39.224° 附近，分别点击接缝西侧、东侧和北纬 39.225° 以北 | 西侧命中 `US5BALBA`，东侧命中 `US5BALBB`，北侧命中 `US3MD1AA`。 |
| 等画面稳定，拖到相邻港区再拖回 | 返回后画面恢复到相同覆盖。缓存及索引计数可通过下方探针复验。 |

跨两张港图和沿岸图的固定路线可在真实窗口中自动重放。结果分别记录地图响应、完整详图到达时间、内存及缓存命中。[PC 原生 OpenGL 实测与复验](docs/verification/pc-native-demo.md)

从仓库根目录运行 `python -B tools/measure_viewport_route.py build --rounds 1 --profile`，可查看后台准备、原生图层各阶段的绘制时间及 GPU 同步等待。

## 在 Demo 中复验连续更新

仓库附有巴尔的摩港单元 `US5BALBA` 第 6 版的 NOAA 原始交换集。启用测试时，CMake 将其解到构建目录的 `fixtures/ENC_ROOT/US5BALBA`。也可以手动解压 `tests/data/updates/US5BALBA.zip`。以下操作使用单独的空文件夹作工作副本，将“安全等深线”设为 10 米以复现水色对照。[样本来源和要素对照](tests/data/updates/README.md)

| 操作 | 预期结果 |
| --- | --- |
| 只复制 `US5BALBA.000` 到工作副本，用 Demo 打开该文件夹 | 自动显示一个单元，版次为 6，已应用更新号为 0。 |
| 将 `.001` 复制到同一文件夹 | Demo 自动应用更新号 1。本期更新涉及疏浚区等要素，当前日间图的岸线、陆地和水深区与基础图一致。 |
| 放大图幅右上方，加入 `.002` | 仍选中同一单元，保留手动缩放的位置，自动应用更新号 2。西经 76.575348°、北纬 39.223290° 处从 9.1–15.2 米的蓝色水深区变为 15.2–18.2 米的浅蓝灰色水深区。 |
| 暂时移走工作副本中的 `.001`，保留 `.000` 和 `.002` | 该单元退出显示，“读取问题”指出缺失的更新号。把 `.001` 放回后自动恢复更新号 2 和对应画面。 |

Demo 在后台检查当前目录及其子目录。文件复制完成后通常在几秒内更新图幅列表，解码较大的海图可能需要额外时间。

## 在 Demo 中复验等深线和测深值

打开构建目录中的 `fixtures/ENC_ROOT/US5BALBA`。「显示设置」的“安全等深线”决定突出哪条线，“安全水深”决定哪些测深数字加深，两项以米为单位，分别设置。输入数值后按回车。

| 操作 | 预期结果 |
| --- | --- |
| 保持初始安全等深线 30 米，再输入 10 米 | 港图先提示“无足够深的线”。改为 10 米后，设置面板列出实际采用的 15.2 米，图上对应线条加粗。 |
| 将安全等深线改为 9.1 米 | 港图恰有 9.1 米线，突出显示转到这条线。 |
| 打开上一级样本汇总目录 `fixtures`，把安全等深线设为 10 米，按上面的接边步骤查看西经 76.575°、北纬 39.224° 附近 | 港图 `US5BALBA`、`US5BALBB` 均采用 15.2 米，沿岸图 `US3MD1AA` 采用 10.9 米。 |
| 在 `US5BALBA` 东北角放大到 1:17000 或更大比例尺，在西经 76.5756212°、北纬 39.2238216° 附近，将安全水深从 10.0 米改为 10.1 米 | 原始测深为 10.0 米的数字由灰变深。取消“显示测深值”，数字消失，等深线保持原样。 |

真实样本的等深线档位、测深控制点、条件符号和验证范围见[水深绘制对照](docs/design/depth-portrayal.md)。

## 在 Demo 中复验航标、灯光与要素点选

1. 打开构建目录中的 `fixtures/ENC_ROOT/US5BALBA`。在图幅东北部（西经 76.5773056°、北纬 39.2145106°）放大到约 1:12000，找到 **Curtis Bay Lighted Buoy 12**。浮标与灯光的最小显示比例尺均为 1:29999。
2. 单击浮标标位，在「图上要素」的下拉框切换两条记录，展开「查看原始属性」核对源字段。`BOYLAT #14` 显示浮标名称和 `CATLAM=2`，`LIGHTS #23` 显示 **Fl R 4s**（红闪光，周期 4 秒）和原始字段 `LITCHR=2`、`COLOUR=3`、`SIGPER=4`。两条记录的来源单元均为 `US5BALBA`。
3. 点击一条可见的等深线或一块水深面，分别查看 `DEPCNT` 的 `VALDCO` 和 `DEPARE` 的 `DRVAL1/DRVAL2`。按连续更新复验步骤加载更新，在同一处重新点击，可核对记录号与深度区间的变化。

参考数据、可重复的检查和本阶段规则范围见[航标与要素查询对照](docs/design/navigation-portrayal.md)。

## 在 Demo 中复验三种配色

1. 打开构建目录中的 `fixtures/ENC_ROOT/US5BALBA`，将“安全等深线”和“安全水深”都设为 10 米。记下当前比例尺和显示设置中实际采用的等深线（15.2 米）。
2. 保持视口不动，在「显示设置」的「配色」中依次选择“黄昏”“夜间”“日间”。检查水域、陆地、岸线和测深数字是否同步变色。切回日间后画面应恢复，刚才记录的两项数值应保持一致。
3. 在上节的 12 号灯浮标处放大，点选 `LIGHTS #23` 后再切换配色。浮标与灯芒保持红色系，亮度随色表变化；属性页仍显示同一盏灯的 **Fl R 4s**。三张表的预期像素与固定控制点见[配色对照](docs/design/chart-palettes.md)。

## 重放 S-52 参考场景

用 `--scene wreck352` 打开 3.1 米沉船参考场景。地图定位到巴尔的摩港的沉船，安全等深线和安全水深都恢复为 10 米。OpenCPN 5.14.2 对此处选用 DANGER51 半透明点圈。在文字设置中切换“21 名称”可显示或隐藏 Wk，3.1 米标深随沉船保留。点击符号，从命中要素中选择 `WRECKS #352`，属性表应显示 `VALSOU=3.1`。同一位置还可查到等深线、测深和水深区。[规则预期及实图检查](docs/verification/wrecks.md)

将 S-64 的 Base、Standard、Other 三个交换集置于构建目录的 `iho-s64` 下，分别用 `--scene s64-base`、`--scene s64-standard`、`--scene s64-other` 打开三个测试页，或用 `wreck112`、`wreck113`、`wreck77` 定位对应的沉船。在 #113 处将安全等深线从 10 米改为 5 米，应看见孤立危险符号切换为带水深的符号。也可从仓库根目录直接启动。

```powershell
.\build\task081\Release\run-demo.cmd --scene wreck352 ".\build\task081\fixtures\ENC_ROOT\US5BALBA"
.\build\task081\Release\run-demo.cmd --scene wreck113 ".\build\task081\iho-s64\Base\ENC_ROOT"
```

四条沉船的来源、符号和复验条件见[沉船验收](docs/verification/wrecks.md)。其他要素的当前结果及首轮差异见[任务 08 绘制核查](docs/verification/s52-review.md)。

用 `--scene` 加 `obstruction89`、`obstruction96`、`obstruction74`、`rock88` 或 `rock114` 定位对应的碍航物和岩礁。选择 #114 后把安全等深线从 10 米改为 5 米，洋红色孤立危险标志应变成浅水色点圈和 10 米数字。保持安全等深线为 5 米，将安全水深从 9 米调到 11 米可核对标深数字变色，DANGER51 点圈沿用同一图块。[碍航物和岩礁的预期画面](docs/verification/obstructions.md)

```powershell
.\build\task082\Release\run-demo.cmd --scene rock114 ".\build\task082\iho-s64\Base\ENC_ROOT"
```

## 验收

```powershell
$env:ENC_TEST_CELL_DIRECTORY = 'C:\ProgramData\opencpn\SENC'
ctest --test-dir build -C Release --output-on-failure
```

内存样例覆盖几何边界和点选。设置上述目录后，测试也会读取真实单元。阶段范围与后续的 S-52 绘制计划见[任务清单](docs/tasks/tasks.md)。
