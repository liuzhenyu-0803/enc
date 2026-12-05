# 海图 SDK 与 Qt Demo

SDK 提供 S-57 读取库 `enc_sdk` 和 Qt 绘图控件库 `enc_qt`。打开海图目录后，Demo 默认按地图视口和比例尺选图，拼接各单元的日间岸线、陆地和水深区。拖动地图平移，滚轮围绕鼠标缩放；点击地图可查看该处实际绘图单元的航海用途、编图比例尺、版次和更新号。

点击左侧单元可定位图幅。侧栏显示本帧使用的海图和缓存统计。取消勾选“日间海图”可在同一视口查看覆盖边界，“显示全部”返回全览。[日间绘制参考](docs/design/day-portrayal.md)

## 在本机编译并运行

使用 x64 MSVC、CMake 3.22 或更高版本、Qt 5.15 和含 S-57 驱动的 GDAL 3.10 或更高版本开发包。在仓库根目录通过 PowerShell 执行以下命令。两条依赖路径可替换为实际安装位置。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=D:/Qt/5.15.2/msvc2019_64 -DGDAL_DIR=D:/OSGeo4W/lib/cmake/gdal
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

## 在 Demo 中复验连续更新

仓库附有巴尔的摩港单元 `US5BALBA` 第 6 版的 NOAA 原始交换集。启用测试时，CMake 将其解到构建目录的 `fixtures/ENC_ROOT/US5BALBA`。也可以手动解压 `tests/data/updates/US5BALBA.zip`。以下操作使用单独的空文件夹作工作副本。[样本来源和要素对照](tests/data/updates/README.md)

| 操作 | 预期结果 |
| --- | --- |
| 只复制 `US5BALBA.000` 到工作副本，用 Demo 打开该文件夹 | 自动显示一个单元，版次为 6，已应用更新号为 0。 |
| 将 `.001` 复制到同一文件夹，按 F5 | 更新号变为 1。本期更新涉及疏浚区等要素，当前日间图的岸线、陆地和水深区与基础图一致。 |
| 放大图幅右上方，加入 `.002` 后按 F5 | 仍选中同一单元，保留手动缩放的位置，更新号变为 2。西经 76.575348°、北纬 39.223290° 处从 9.1–15.2 米的蓝色水深区变为 15.2–18.2 米的浅蓝灰色水深区。 |
| 暂时移走工作副本中的 `.001`，保留 `.000` 和 `.002`，按 F5 | 该单元退出显示，“读取问题”指出缺失的更新号。把 `.001` 放回并再次按 F5，恢复更新号 2 和对应画面。 |

## 验收

```powershell
$env:ENC_TEST_CELL_DIRECTORY = 'C:\ProgramData\opencpn\SENC'
ctest --test-dir build -C Release --output-on-failure
```

内存样例覆盖几何边界和点选。设置上述目录后，测试也会读取真实单元。阶段范围与后续的 S-52 绘制计划见[任务清单](docs/tasks/tasks.md)。
