# 原生 OpenGL 水深区与沉船复验

在 Qt Demo 的“参考场景”选择“原生 OpenGL · 水深区与沉船”。也可从仓库根目录运行以下命令。

```powershell
.\build\task14\Release\run-demo.cmd --scene native-gl-wreck352
```

初始比例尺为 1:12 000，使用 NOAA 港图 US5BALBA 第 6 版、更新 3。画布中央是西经 76.5779364°、北纬 39.2159234° 的 3.1 米沉船 WRECKS #352。水深区 DEPARE #373 的深度范围为 1.8–3.6 米。[源记录与控制点](wreck-overlay.md)

## 在窗口中验收

1. 在“原生 OpenGL”和“QPainter 对照”之间切换，观察同一相机下的水色、沉船点圈及自带的 3.1 米标深。状态行显示当前后端和原生设备。
2. 点击沉船应同时命中 WRECKS #352 和 DEPARE #373。把沉船拖向一侧，围绕它放大一档，再切换后端。水域随地图放大，沉船符号保留屏幕尺寸。
3. 取消“显示海图层”可看到宿主底色和红色控制点。恢复图层并点击“定位沉船”，再缩小到超过源记录的 1:29 999 显示限制，水域继续显示，普通沉船符号隐藏。

## 本地 OpenCPN 的参考范围

参考仓库版本为 `c9b29948cdc2e2ef4e9abd7fdd5b5424c57beb9c`。OpenCPN 在海图 GL 入口先绘制面，再处理其他对象；面网格采用三角形和显卡缓冲。本项目直接使用该版本随附的 libtess2 C 核心处理凹多边形、孔洞和符号填充轮廓。Qt 适配器从现有海图图示取得颜色、矢量轮廓和标深。在当前上下文初始化和上传后，独立的 C++ 绘制模块逐帧使用宿主相机合成图层。[OpenCPN 绘制入口](https://github.com/OpenCPN/OpenCPN/blob/c9b29948cdc2e2ef4e9abd7fdd5b5424c57beb9c/gui/src/s57chart.cpp#L1692) · [libtess2 来源和许可](../../third_party/libtess2/README.md) · [原生接口](../../sdk/include/enc/gl/overlay_renderer.h)

本场景的规则对照对象是项目原有的 QPainter 路径。当前 SDK 对该普通浅水沉船选择 DANGER01 和标深。参考 OpenCPN 的 WRECKS02 普通点沉船分支按安全等深线选 DANGER51/52，并生成 Wk 文字指令。两者的规则差异单独记录；OpenCPN 的完整 s52plib 没有链接到此次绘制模块。[既有规则选择依据](wrecks.md) · [OpenCPN 条件过程](https://github.com/OpenCPN/OpenCPN/blob/c9b29948cdc2e2ef4e9abd7fdd5b5424c57beb9c/libs/s52plib/src/s52cnsy.cpp#L3395)

## 实窗和帧缓冲实测

Windows x64 Release、Intel Arc Graphics、Qt 5.15.2、908 × 490 逻辑像素、192 DPI、设备像素比 1。分别强制桌面 OpenGL 和经 ANGLE / Direct3D 11 提供的 OpenGL ES，在同一相机下采集原生帧缓冲与 Qt 栅格画面。水色使用日间 DEPVS（RGB 115、182、239）；对沉船范围单独按深色笔迹作双向一像素邻域检查，允许采样和抗锯齿的边缘差异。

| 图形接口 | 初始沉船深色像素 | 深色笔迹包围框 | 初始、拖动、缩放时找不到对应笔迹的像素 |
| --- | ---: | --- | --- |
| Qt 栅格基线 | 199 | 按相同地理锚点取样 | 与两种原生后端分别双向核对 |
| 桌面 OpenGL 3.3，Intel 驱动 | 178 | 62 × 50 | 三次均为 0（双向） |
| OpenGL ES 3.0，ANGLE / Intel D3D11 | 218 | 63 × 50 | 三次均为 0（双向） |

沉船随手势向右移动 96、向上移动 36 个逻辑像素。以它为锚放大一档后，各原生后端的沉船笔迹包围框尺寸保持一致，Qt 基线的水色像素从 8,876 增至 13,163。三个视口的水色双向检查及底图留白检查均通过。另用凹面、中空水域和单元排除区检查网格。宿主帧缓冲用半透明红色叠加不透明蓝底，逐像素核对裁剪交集、透明混合、绘制状态恢复及上下文重建。[实窗与源要素用例](../../tests/native_scene_test.cpp) · [绘制接口用例](../../tests/native_overlay_test.cpp)

另在设备像素比 1.5 的 Windows 实窗复测 ANGLE ES，初始、拖动和缩放后的水色、标位及点选均通过。Windows x64 Release 共 38 个回归套件全部通过，零跳过。

以上结果覆盖这两条记录和 PC 上的两种图形接口。完整多图幅原生绘制、贴近单元边缘的符号裁剪、Android 真机 Mapbox 回调及真机性能仍需各自验证。

### 重放两种图形接口

按[运行环境](wreck-gpu.md#复验)设置 Qt、GDAL、PROJ。以下在 Windows PowerShell 的仓库根目录运行，命令同时验证实际获得的上下文类型。

```powershell
$env:QT_QPA_PLATFORM = 'windows'
$env:QT_OPENGL = 'desktop'
$env:ENC_EXPECT_GL_API = 'desktop'
.\build\task14\Release\native_scene_test.exe -o -,txt
.\build\task14\Release\native_overlay_test.exe -o -,txt
$env:QT_OPENGL = 'angle'
$env:QT_ANGLE_PLATFORM = 'd3d11'
$env:ENC_EXPECT_GL_API = 'es'
.\build\task14\Release\native_scene_test.exe -o -,txt
.\build\task14\Release\native_overlay_test.exe -o -,txt
```
