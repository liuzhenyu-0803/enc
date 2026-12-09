# 在同一视口复验 S-52 图示

用 `--scene` 启动 Qt Demo 的固定场景，恢复样本、相机、安全等深线、安全水深和图示设置。「显示设置」允许在当前视口切换基本、标准、其他显示，选择简化点或传统点、普通边界或符号化边界，并按组开关文字。点选使用当前设置和单元有效覆盖。显示模式切换复用同一单元的解码结果。

| 场景 | 设置与操作 | 可复核的结果 |
| --- | --- | --- |
| AA5DBASE 基本显示测试页 | 1:60 000，安全等深线和安全水深均为 10 米，符号化边界。用 `--scene dredged57` 放大疏浚区 | 疏浚面填色和点纹、毗邻水深面的安全边界可区分。相邻未测区可点选到 UNSARE。 |
| AA5STNDR 标准显示测试页 | 1:70 000，先关闭文字，再开启全部文字，用 `--scene landmark2` 定位地标 #2，再切回基本显示 | 地标出现在陆地之上，可点选源记录。切回基本显示后，原位置仍可点选陆地；恢复标准显示时地标回到原位。 |
| AA5OTHER 其他显示测试页 | 1:60 000，开启测深，用 `--scene kelp64` 或 `--scene kelp70` 查看海藻点或海藻面。分别切换基本、其他显示 | 点符号、面边界和附近的海床性质可区分。海藻在基本显示下隐藏，在其他显示下恢复。 |
| US5BALBA 的 12 号灯浮标 | 第 6 版、更新 3，1:12 000，关闭文字，切换简化和传统点符号 | 浮标图形改变。灯 #23 和浮标 #14 保留各自的源记录，可在同一标位点选。 |

参考手册在第 73–79 页给出整页构图、显示比例尺和操作顺序。出版图的颜色与本机图集分别取值，精确 RGB 对照使用项目固定的三套色表。局部断言和全表静态检查分别说明可验证的结论。[IHO S-64 §3.1](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=73) · [海床与安全边界](seabed.md) · [地标及通航区域](traffic-land.md) · [查找表审计](lookup-audit.md)

## 边界与无数据区

面状分散残骸（WRECKS 的 CATWRK=3）和障碍地（OBSTRN 的 CATOBS=7）在普通模式使用虚线，在符号化模式使用 NAVARE51。固定版 SENC 按 FSPT 空间边和方向记录几何，两种模式均保留 MASK=1 的引用。详图覆盖之外以及覆盖孔内显示 NODTA 底色与 NODATA03 纹理，点选使用与绘制相同的覆盖区。[模式回归](../../tests/display_reference_test.cpp) · [底色和孔洞回归](../../tests/day_chart_test.cpp)

相邻单元的用途、编图比例尺和 M_CSCL 局部尺度共同决定接边和超比例提示。普通边、视口裁切边、比例尺相同的拼接以及单幅放大分别有正反例。[接边及超比例复验](coverage-scales.md)

## 本机复验结果

Windows x64 Release 的 29 个套件全部通过，零跳过。34 个本地单元逐个完成解码和绘制索引编译。独立输入核对了 3,053 次 SDK 选行。当时的资源选择策略覆盖 450 种位图的三色、两个方向共 2,700 帧，以及 204 种海上直接引用矢量点符号的三色实绘；30 种面图案在三套色表中均有墨迹。任务 16 已按固定版的资源选择规则重跑，最新范围见下方符号和图集记录。目标版本完整图例、条件过程和正式查找表的对版状态见[任务现场](../tasks/progress.md)。[符号和图案证据](lookup-engine.md) · [查找表输入和位图对照](lookup-audit.md)

## 构建和重放

当前 Windows 开发机已备 Qt 5.15.2、GDAL 3.12.3 和 OpenCPN 5.14.2 图示数据。首次配置可用下列命令指定数据目录。运行时可以设置环境变量 `ENC_S52_DATA_DIR` 选择同一版本的数据，或把自己的完整 `s57data` 放在可执行文件旁。目录应包含 `chartsymbols.xml` 和该 XML 指定的日间、黄昏、夜间 PNG 图集。资源缺失时目录概览仍可使用，详图加载状态会指出缺失原因。

```powershell
cmake -S . -B build/task08final -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=D:/Qt/5.15.2/msvc2019_64 -DGDAL_DIR=D:/OSGeo4W/lib/cmake/gdal -DENC_S52_DATA_DIR=D:/OpenCPN/s57data
cmake --build build/task08final --config Release --parallel 6
$env:ENC_S64_DISPLAY_DIR = "$PWD/build/task08final/iho-s64"
$env:ENC_TEST_CELL_DIRECTORY = 'C:/ProgramData/opencpn/SENC'
$env:ENC_REQUIRE_REFERENCE_PORTRAYAL = '1'
ctest --test-dir build/task08final -C Release --output-on-failure
& ./build/task08final/Release/run-demo.cmd --scene s64-standard "$env:ENC_S64_DISPLAY_DIR/Standard/ENC_ROOT"
```
