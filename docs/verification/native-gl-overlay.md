# 原生 OpenGL 海图叠加复验

## 完整图层

在 Qt Demo 的参考场景选择“原生 OpenGL · 巴尔的摩港完整海图”，或在仓库根目录运行 `.\build\task15\Release\run-demo.cmd --scene native-gl-chart`。可在同一视口切换日间、黄昏、夜间色表及元对象和测深点，拖动、缩放或点选真实物标。S-64 独立安全设置场景用 `--scene native-gl-s64-hazards` 打开，可分别改变安全等深线和安全水深，点击沉船 #113 或岩礁 #114 查询原始记录。

| 原生路径的固定参考画面 | 实图验证 |
| --- | --- |
| 巴尔的摩港，测深关及开 | 两幅分别比对全部 2,552,766 个 RGB 像素。开关实测改变 22,150 个像素，位置、前后颜色均与原版相同。[测深证据](native-soundings.md) |
| AA5DBASE 水下危险物 | 五组安全值各比较 2122 × 1203 全幅，固定版来源和两个独立参数的控制实验已登记。[安全设置原图](aa5dbase-reference.md) |
| AA5STNDR 灯光 | 比对扇区、灯芒、灯质、重叠笔迹和航渡线所在的完整视口。[原图与复跑](native-lights.md) |
| 巴尔的摩港昼、昏、夜 | 固定相机，三种配色均与独立启动的原版逐像素核对。新增两幅暗色原图。[配色核对](native-palettes.md) |
| AA5OTHER 陆标 | 15 种点状陆标和一个部分可见的面；保留原版完整海图比较，另用去除陆标的画面对照。[陆标核对](native-landmarks.md) |
| AA5OTHER 相邻的两处沉船 | 核对缺少水深、类别和水面状态时的普通点状沉船与同一画面中有明确类别的残骸。[原版画面及设置](../../tests/data/portrayal-reference/aa5other-wrecks-opencpn-gl.json) |
| AA5OTHER 水下障碍区 | 两条路径重放同一相机，验证障碍面、边界符号和一条缓斜的陆水边界。原生层在有效覆盖内保留邻近顶点，由 GPU 裁剪三角形，CPU 几何查询仍返回视口内的网格。[障碍物实图](obstructions.md) |
| 局部编图比例区与过比例 | 同一空间边被航道共用或单独属于比例区，分别打开与关闭元要素，阈值两侧另对照原版宿主提示。[尺度原图](opencpn-scale-reference.md) |
| AA5STNDR 顶标 #196 | 同一相机切换简化点与纸图点，整图中只改变目标顶标 158 个像素。两种模式分别用 Qt 和原生 GL 重放。[原版两张表的实图](native-rule-coverage.md) |
| 三幅 NOAA 图的接边 | 核对单元归属、半像素接缝、完整跨界笔迹、覆盖孔洞、远图驻留和缓存复用。[路线与机器](native-route-performance.md) |

桌面整图的验收条件是同一图幅、相机、字体、显示参数和图形环境下 RGB 差异为零。其它设备分别核验实际投影、字形、覆盖、点选和耗时。[Android Mapbox 接入说明](../design/mapbox-android-layer.md)

本轮原生桌面基准共有 15 个固定画面，另有共边或独立边与元要素开关组成的 4 个场景。固定图幅、相机与显示设置后，各幅图都按全部 RGB 像素比较。Windows x64 Release 最终 75 个 CTest 套件全部通过，QtTest 记录为 0 跳过。同机另指定 ANGLE / D3D11，原生实窗和三幅拼图两个套件共 17 个用例通过。独立 EGL 消费程序从头关闭 PC 构建，链接并运行后，重建上下文前后的 393,216 个 RGBA 像素完全相同。[EGL 构建与复跑](../design/mapbox-android-layer.md)

## 多幅接缝上的符号和文字

原生拼图先按原始经纬度确定点图示的来源。线面注记取整条几何的标注中心，SOUNDG 逐测点取标位，灯光同位扇区共用灯位。共边由选图顺序靠前的单元接收。点图示和文字按照整幅拼图的有效覆盖裁剪，岸线、水域填充和等深线仍按各自单元裁剪。点选沿实际绘制的笔迹逆序回查，可以同时取得邻图伸入的符号与落点所在的水域。

开启文字避让时，先处理优先单元，单元内部保持原有注记顺序。各单元共用屏幕避让表，用字体实测框检查重叠。关闭避让只取消字框碰撞检查。普通测深数字和点符号仍按原图示绘制，不会为让出文字空间而消失。图幅顺序或组合改变后，整帧重新排字。

2026-12-14，Windows Release 的 [native_quilt](../../tests/native_quilt_test.cpp) 用两港真实接缝核对东图 US5BALBB 的浮标名 #34、陆地名 #1033 与浮标 #49。固定字形覆盖透明间隙、跨图避让开关与缓存复绘。浮标核对边界两侧的红色笔画和点击来源，排除标位后两边均无残留。另把同一份海图的覆盖拆成左右两部分，验证沉船 #352 及 Wk 注记、同一 SOUNDG #2361 的 4.8 米和 3 米测点。后一个测点恰落共边，绘制和拾取都只有一个来源。

## 双对象历史用例

在 Qt Demo 的“参考场景”选择“原生 OpenGL · 水深区与沉船”。也可从仓库根目录运行以下命令。

```powershell
.\build\task15\Release\run-demo.cmd --scene native-gl-wreck352
```

初始比例尺为 1:12 000，使用 NOAA 港图 US5BALBA 第 6 版、更新 3。画布中央是西经 76.5779364°、北纬 39.2159234° 的 3.1 米沉船 WRECKS #352。水深区 DEPARE #373 的深度范围为 1.8–3.6 米。[源记录与控制点](wreck-overlay.md)

任务 16 增加了同一港口的原生基础图层。在同一目录运行 `run-demo.cmd --scene native-gl-harbor` 可平移、缩放和点选水深区、陆地、岸线及等深线。完整港图另有固定相机的像素对照。[港图入口与整图验收](opencpn-frame.md)

## 在窗口中验收

1. 在初始位置观察水色、DANGER51 的半透明填充和 3.1 米标深。叠加窗口预设关闭文字组 21，因此隐藏 Wk。状态行显示原生图形设备。
2. 点击沉船可看到 WRECKS #352 和 DEPARE #373。把沉船拖向一侧，围绕它放大一档。水域随地图放大，沉船符号保留屏幕尺寸。
3. 取消“显示海图层”可看到宿主底色和红色控制点。恢复图层并点击“定位沉船”，再缩小到超过源记录的 1:29 999 显示限制，水域继续显示，普通沉船符号隐藏。

## 本地 OpenCPN 的参考范围

参考仓库版本为 `c9b29948cdc2e2ef4e9abd7fdd5b5424c57beb9c`。OpenCPN 在海图 GL 入口先绘制面，再处理其他对象；面网格采用三角形和显卡缓冲。本项目直接使用该版本随附的 libtess2 C 核心处理凹多边形、孔洞和符号填充轮廓。Qt 适配器从现有海图图示取得颜色、矢量轮廓和标深。在当前上下文初始化和上传后，独立的 C++ 绘制模块逐帧使用宿主相机合成图层。[OpenCPN 绘制入口](https://github.com/OpenCPN/OpenCPN/blob/c9b29948cdc2e2ef4e9abd7fdd5b5424c57beb9c/gui/src/s57chart.cpp#L1692) · [libtess2 来源和许可](../../third_party/libtess2/README.md) · [原生接口](../../sdk/include/enc/gl/overlay_renderer.h)

普通有标深点状沉船的选符号逻辑对照标签 `Release_5.14.2`（`bd6986a08`）。#352 处于浅水域，3.1 米小于请求安全等深线 10 米，WRECKS02 选 DANGER51。同版日间图集的符号大小为 29 × 21 像素，锚点为 (16,10)，内部填色 RGBA 为 (230,236,245,128)。Qt 与原生 GL 按同一地理锚点合成该图示。两种后端的帧缓冲对照、上游规则与图集的核对各有独立断言。[点状沉船的预期](wrecks.md) · [OpenCPN 条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp#L3395)

## 任务 15 的原生图集复验

#352 的点圈和两个数字均取自同版原始图集，以各自定位点制成纹理四边形，与水域和文字按同一海图顺序合成。桌面 OpenGL 3.3 和 ANGLE OpenGL ES 3.0 均已通过实际窗口的初始、拖动及缩放检查。独立帧缓冲另检验半透明混合、纹理过滤、宿主纹理与采样器绑定、像素解包状态和上下文重建。Qt 和 OpenGL 的颜色边缘比较允许插值取整的两个色阶偏差。上游软件和 OpenGL 对 Wk 的排版实测见[同一相机的参考截图](wrecks.md)。

## 任务 14 的历史实窗和帧缓冲实测

下列像素计数及包围框来自提交 `6819581` 的 DANGER01 场景。任务 15 的 DANGER51 使用同版 OpenCPN 图集，当前回归同时核对点圈透明度与背景水色的合成。[当前实窗回归](../../tests/native_scene_test.cpp)

Windows x64 Release、Intel Arc Graphics、Qt 5.15.2、908 × 490 逻辑像素、192 DPI、设备像素比 1。分别强制桌面 OpenGL 和经 ANGLE / Direct3D 11 提供的 OpenGL ES，在同一相机下采集原生帧缓冲与 Qt 栅格画面。水色使用日间 DEPVS（RGB 115、182、239）；对沉船范围单独按深色笔迹作双向一像素邻域检查，允许采样和抗锯齿的边缘差异。

| 图形接口 | 初始沉船深色像素 | 深色笔迹包围框 | 初始、拖动、缩放时找不到对应笔迹的像素 |
| --- | ---: | --- | --- |
| Qt 栅格基线 | 199 | 按相同地理锚点取样 | 与两种原生后端分别双向核对 |
| 桌面 OpenGL 3.3，Intel 驱动 | 178 | 62 × 50 | 三次均为 0（双向） |
| OpenGL ES 3.0，ANGLE / Intel D3D11 | 218 | 63 × 50 | 三次均为 0（双向） |

沉船随手势向右移动 96、向上移动 36 个逻辑像素。以它为锚放大一档后，各原生后端的沉船笔迹包围框尺寸保持一致，Qt 基线的水色像素从 8,876 增至 13,163。三个视口的水色双向检查及底图留白检查均通过。另用凹面、中空水域和单元排除区检查网格。宿主帧缓冲用半透明红色叠加不透明蓝底，逐像素核对裁剪交集、透明混合、绘制状态恢复及上下文重建。[实窗与源要素用例](../../tests/native_scene_test.cpp) · [绘制接口用例](../../tests/native_overlay_test.cpp)

另在设备像素比 1.5 的 Windows 实窗复测 ANGLE ES，初始、拖动和缩放后的水色、标位及点选均通过。Windows x64 Release 共 38 个回归套件全部通过，零跳过。

上述历史实测覆盖两条记录和 PC 的两种图形接口。完整港图和多图幅的复验见本页开头。Android 真机 Mapbox 回调及真机性能在移动端分别测量。

### 重放两种图形接口

按[运行环境](wreck-gpu.md#复验)设置 Qt、GDAL、PROJ。以下在 Windows PowerShell 的仓库根目录运行，命令同时验证实际获得的上下文类型。

```powershell
$env:QT_QPA_PLATFORM = 'windows'
$env:QT_OPENGL = 'desktop'
$env:ENC_EXPECT_GL_API = 'desktop'
.\build\task15\Release\native_scene_test.exe -o -,txt
.\build\task15\Release\native_overlay_test.exe -o -,txt
$env:QT_OPENGL = 'angle'
$env:QT_ANGLE_PLATFORM = 'd3d11'
$env:ENC_EXPECT_GL_API = 'es'
.\build\task15\Release\native_scene_test.exe -o -,txt
.\build\task15\Release\native_overlay_test.exe -o -,txt
```
