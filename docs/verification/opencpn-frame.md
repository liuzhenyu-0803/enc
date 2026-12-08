# 巴尔的摩港完整视口对照

## 输入与相机

NOAA US5BALBA 第 6 版，顺序应用 .001 至 .003。固定版 OpenCPN 5.14.2 在 Windows 的两个独立进程中重绘同一视口，在海图与注记画完后的 `OVERLAY_CHARTS` 回调读取帧缓冲。两次原始 RGB 的 SHA-256 都是 `c34b385ef190fc3e7c4ef56978e088182810a5d8fbbd86a810738f873dae52ad`。[原版整图](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.png) · [采集参数和原图指纹](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.json) · [采集程序](../../tools/capture_opencpn_reference.py)

Windows 安装包的版本串为 `5.14.2-0+37fcbab`。已对比该提交与源码标签 `Release_5.14.2`（`bd6986a08`），差异仅在顶层 CMake 的安装器路径，图示源码与图集相同。另两次独立启动同时记录了 Windows 字体平滑设置，两次均重现同一 PNG 及 RGB 指纹。[安装器修复记录](https://github.com/OpenCPN/OpenCPN/commit/37fcbabdd29c7a3a5543d8679772ab6216c16447)

| 条件 | 固定值 |
| --- | --- |
| 视口 | 2122 × 1203 物理像素，北向上，墨卡托，中心 39.2159234°N、76.5779364°W |
| 比例尺 | 1∶6093.03，视图每投影米 1.250250063 个像素 |
| 设备 | Intel Arc，桌面 GL 4.6，驱动 32.0.101.8132，MSAA 0，192 DPI，DPR 1 |
| 显示 | 日间、简化点、普通面界、全部显示类别、安全水深与安全等深线均为 10 m |
| 注记 | 启用海图文字与避让，打开灯质，关闭航标名称、独立测深、数据质量和锚地信息 |

SDK 从相同交换集重新读取几何和属性。宿主用同版 `basemap_low.shp` 的真实地理几何绘制海图以外的底图，再用 SDK 绘制 ENC。仪表盘、菜单和鼠标光标均在采集回调之后绘制。四角的经纬度控制点复投影到原像素的误差均小于 0.001 像素。[独立渲染入口](../../tools/render_chart_frame.cpp) · [底图几何](../../tools/portrayal_basemap.cpp)

## 验收

对两张不透明的 RGB 帧逐像素比较三个通道。差异图中白色表示至少一个通道不相等，黑色表示三个通道完全相同。合格条件为整幅图差异数等于零。[SDK 整图](images/us5balba-352-sdk-gl.png) · [原尺寸差异图](images/us5balba-352-difference.png) · [比较程序](../../tools/compare_chart_frames.py)

**2026-12-08 严格整图验收通过。** 固定相机重绘出的 2,552,766 个像素与 OpenCPN 5.14.2 逐个相同。三个通道的最大差值为 0，整图差异数为 0。SDK 和原版解码后的 RGB SHA-256 均为 `c34b385ef190fc3e7c4ef56978e088182810a5d8fbbd86a810738f873dae52ad`。同一 Release 构建在两个独立进程中复放，均得到该指纹。比较程序按原尺寸读取两份输出，逐通道直接判等。

| 帧内复核区域 | 范围与结果 |
| --- | --- |
| 沉船 #352 | 含 3.1 米标深的 64 × 64 窗口，4,096 个像素全等。Wk 的字形、位置与底色也在整帧比较中通过。 |
| 文字 | 对比原版开关文字的画面，文字实际改变 8,932 个像素。SDK 在这些位置全等，包括两处 Maryland、Ferry Point、Wk 和两处灯质。 |
| 图幅东侧 | x=1470 接缝列的 1,203 个像素和外侧 783,153 个像素全等，包含 FAIRWY 虚线、M_NSYS 的 A/B 标记及笔迹之间的宿主底图。 |
| Ferry Point | OBSTRN #328 的边线及岸线重合部分全等，FOULAR01 内部的 1,020 个填充像素也全等。 |

原版图形诊断在同一海图和相机下单独关闭文字或指定图元。原版 RGBA8 图面缓存与独立采集的无字原图全等；文字在 RGB10_A2 窗口上合成。SDK 因此分别处理图面和文字，保留同版符号图集的邻接纹素、矢量灯芒完整纹理的环绕采样，以及点要素按 SENC 顺序的叠放。[文字与图集](opencpn-texture.md) · [灯光与系泊设施](lights.md)

实线由 GPU 按原版矩阵顺序变换 SENC 单精度局部米坐标。内部空间边与两端连接段独立判优；反向引用同一内部边时，保留仍应可见的连接段。沿边排列的 HPGL 笔画以原生 GL 线段绘制，图幅边界外仍保留宿主底图。源边简化、纹理取样和绘制优先级均来自输入海图、相机与图示规则。[空间边与选点](senc-edges.md) · [碍航物点线](hazard-dashes.md) · [面图案](area-patterns.md) · [图幅外笔迹与点选](../../tests/chart_overlay_test.cpp)

Windows x64 Release 的 40 个 CTest 套件全部通过，QtTest 无跳过。真实 GPU 窗口另通过视口边缘、平移接边和点选 14 个用例；ANGLE / Direct3D 11 的 OpenGL ES 通过原生图层和场景 10 个用例。

## 复跑

使用配有参考图所列字体、GPU 和驱动的 Windows PC。在原有 PC 构建目录启用 `ENC_TEST_OPENCPN_PIXELS`，再构建并运行对照。CTest 会校验交换集、原图、四份图示资源和宿主底图的指纹。需要保存新画面时，可用独立入口指定一个新输出目录。返回码 0 表示全等，1 表示存在像素差异，2 表示输入或环境无法比较。

```powershell
cmake -S . -B build/task15 -DENC_TEST_OPENCPN_PIXELS=ON
cmake --build build/task15 --config Release
ctest --test-dir build/task15 -C Release -R '^opencpn_frame$' --output-on-failure
ctest --test-dir build/task15 -C Release -R '^opencpn_east_seam$' --output-on-failure
python -B tools/check_reference_frame.py build/task15/Release/render_chart_frame.exe tests/data/portrayal-reference/us5balba-352-opencpn-gl.json tests/data/updates/US5BALBA.zip build/task15/fixtures/ENC_ROOT/US5BALBA D:/OpenCPN/basemap_shp/basemap_low.shp --output build/frame-replay
python -B tools/compare_chart_frames.py tests/data/portrayal-reference/us5balba-352-opencpn-gl.png build/frame-replay/sdk.png --probe 1471 0 2122 1203
```

## 原生图层与移动端

在 Demo 的“参考场景”中选“原生 OpenGL · 巴尔的摩港完整海图”，可用宿主相机缩放、平移、开关普通测深并点选。绘制和拾取由 C++ 原生图层完成，Windows 宿主提供字形、底图和当前 GPU 目标。与本页相同的港图相机已分别在开启、关闭普通测深时通过原生整幅 RGB 零差异对照。三幅图的接边和耗时有独立记录。首个移动宿主按 Android Mapbox OpenGL ES 方案接入，正式库复核维持暂停。[原生整图和实窗](native-gl-overlay.md) · [多幅路线](native-route-performance.md) · [移动端接入](../design/mapbox-android-layer.md)

Windows 可单独构建 SDK 与原生绘图库，宿主提供 OpenGL 函数解析器和已绑定的帧缓冲。此配置已经在禁用 Qt5 和 wxWidgets 包查找时构建通过。

```powershell
cmake -S . -B build/task16-core -DENC_BUILD_PC=OFF -DGDAL_DIR=D:/OSGeo4W/lib/cmake/gdal -DCMAKE_DISABLE_FIND_PACKAGE_Qt5=TRUE -DCMAKE_DISABLE_FIND_PACKAGE_wxWidgets=TRUE
cmake --build build/task16-core --config Release --target enc_gl
```
