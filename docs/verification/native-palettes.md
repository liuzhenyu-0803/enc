# 巴尔的摩港昼、昏、夜配色对照

在 NOAA `US5BALBA` 第 6 版、更新 3 的同一相机下，原生 GL 与 Qt GL 分别复放昼、昏、夜三幅画面，六次整图比较均为 **0 / 2,552,766 像素差异**。参考来自 Windows 发布版 OpenCPN 5.14.2。原版由 DAY_BRIGHT 切换至 DUSK 有 1,768,942 个像素发生变化，由 DUSK 切换至 NIGHT 有 1,768,943 个像素发生变化。普通测深关闭，安全等深线和安全水深均为 10 米。

| 配色 | 独立参考 | 原版帧参数、RGB 与文件 SHA-256 |
| --- | --- | --- |
| DAY_BRIGHT | [白昼原图](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.png) | [白昼清单](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.json) |
| DUSK | [黄昏原图](../../tests/data/portrayal-reference/us5balba-352-dusk-opencpn-gl.png) | [黄昏清单](../../tests/data/portrayal-reference/us5balba-352-dusk-opencpn-gl.json) |
| NIGHT | [夜间原图](../../tests/data/portrayal-reference/us5balba-352-night-opencpn-gl.png) | [夜间清单](../../tests/data/portrayal-reference/us5balba-352-night-opencpn-gl.json) |

## 采集与复放

每种配色均在两份隔离的原版程序目录和配置中独立启动。采集插件等待 SENC 建立、画面稳定，在 `OVERLAY_CHARTS` 回调中读取原始 RGB。两次得到的相机参数和全部像素必须相同。新增黄昏和夜间清单还记录原版 `GetAppColorScheme()` 的返回值，分别为 2 和 3。清单保留原版可执行文件、符号图集和输入交换集的 SHA-256。[采集脚本](../../tools/capture_opencpn_reference.py) · [采集插件](../../tools/capture_opencpn_reference_pi.cpp)

固定环境为 Intel Arc，OpenGL `4.6.0 - Build 32.0.101.8132`，192 DPI，窗口颜色位数为 RGB10_A2，MSAA 关闭，字体为 Microsoft YaHei UI。相机中心在北纬 39.2159234°、西经 76.5779364°，图像为 2122 × 1203 像素。SDK 独立读取同一 S-57 单元和对应配色的图示资源。在已配置 `ENC_TEST_OPENCPN_PIXELS=ON` 的构建目录，可运行三幅原生 GL 整图的验收。[对照程序](../../tools/check_reference_frame.py)

```powershell
ctest --test-dir build/task15 -C Release -R '^opencpn_harbor(_dusk|_night)?_native$' --output-on-failure
```

## 覆盖区外的底图

修复前，复放宿主对海图覆盖区外的底图陆地也应用了昏、夜调暗系数，黄昏有 783,823 个像素不同，夜间有 784,165 个像素不同。原版桌面 GL 的 `RenderWorldChart` 先用 GSHHS 水色绘制水面，随后 `ShapeBaseChartSet` 以自身陆色绘制多边形。在这个固定配置中，裸露陆地三种配色的最终 RGB 都是 `(169, 174, 80)`。复放宿主按相同顺序和色源绘制，移动叠加层的底图仍由宿主提供。[原版 GL 底图流程](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/gl_chart_canvas.cpp#L3540-L3593) · [原版水色](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/gshhs.cpp#L114-L133) · [原版陆色](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/shapefile_basemap.cpp#L146-L152) · [SDK 复放宿主](../../tools/portrayal_basemap.cpp)

底图修复后，Qt GL 在夜间仍有 342 个跨海图边界的航标制度笔画像素相差 1 个色阶。原版 `RenderFromHPGL` 将笔的 alpha 除以 256，`ST0` 的覆盖率为 255/256。Qt GL 按此绘制后，跨界笔画与原生 GL 一同通过整图验收。[原版 HPGL 着色](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L11988-L11995) · [Qt 复合线绘制](../../sdk/qt/lookup_graphics.cpp)
