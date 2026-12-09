# Android Mapbox 自定义海图层

第一轮接入针对 Android、OpenGL ES 3 和正北向上、无倾斜的平面 Mercator 地图。PC 端已有海图整幅对照、覆盖裁剪、图形与文字分阶段绘制及宿主状态恢复。Android 交叉链接、字体适配、Mapbox 回调和真机帧耗时仍需在同一应用验证。[项目验收范围](../tasks/tasks.md) · [Windows 原生复验](../verification/native-gl-overlay.md) · [独立灯光整帧](../verification/native-lights.md)

## 构建及运行数据

创建 `ChartQuiltLayer` 或直接调用 `readDayChart` 时，可用 `SencBuildSettings` 传入设备每毫米的物理像素数。要复现固定版建库行为，使用原版同一显示密度和默认的 2 像素简化档。本组 PC 原图为 3072 px / 312 mm。该参数决定危险物位于浅深水域交界时使用哪条水域记录。建库后更换显示器或简化档时，以新设置重建图层及解码缓存。[实图边界对照](../verification/associated-waters.md)

移动宿主的文字服务按文本、颜色、字体参数、布局和物理 DPI 复用同一字形对象。以纹理字节数设置 LRU 上限，超限时依最久未访问的顺序逐项释放，以便密集港口内平移时保留仍在使用的字形。

| 项目 | 在 Android 宿主中的交付方式 |
|---|---|
| 核心 | 根 CMake 传 `ENC_BUILD_PC=OFF`，链接 `enc_gl`、其依赖 `enc_sdk` 和 `enc_tess2`。应用自己的 JNI 共享库提供入口，宿主拥有 EGL 上下文与帧缓冲。 |
| GDAL | 使用 Android arm64 的 GDAL ≥ 3.10 CMake 配置，启用 GEOS 几何运算（覆盖差集、孔洞裁剪和相交检查），编入 S57 矢量、PNG 栅格驱动；随包交付匹配的 GDAL 运行文件及该构建引用的依赖。APK 中的所有本地库使用兼容的 ABI、API 级别和 libc++。 |
| 要素字典 | 配置路径后再首次打开单元，确保 `s57objectclasses.csv`、`s57attributes.csv` 可读；GDAL 的 `S57_CSV` 可指定目录。 |
| 海图及缓存 | SDK 对文件系统目录枚举、取指纹及校验更新。把基础 `.000` 与相同单元的连续更新一并放入应用可读的目录。通过 Android 文件选择器取得的文档 URI，先导入这一目录。调用 `readIndexedCatalog` 时指定独立的可写缓存目录。 |
| 显示资源 | 复用固定版 OpenCPN 的 `chartsymbols.xml`、`rastersymbols-day.png`、`rastersymbols-dusk.png`、`rastersymbols-dark.png`。按昼、昏、夜调用 `HazardSymbols::load` 并共享不可变图集。资源下发可按 PC 清单的 SHA-256 检查。 |
| 字体 | 宿主提供普通注记的 `ChartTextRasterizer` 和普通测深数字的 `SoundingFontProvider`。注记服务返回定位偏移、避让宽高及直通 RGBA8 字形，可按需生成纹理。沉船 Wk 可沿用同一服务，也可直接传入专用字形。测深服务提供数字 0–9 的源矩形、图集和 DIP 系数。启用的功能缺少所需字体服务时，绘制接口会报告错误。 |

Windows 复验由 Qt/GDI 度量和栅格化文字。Android 适配层需要选定可用字体，并确定字形、度量和透明通道。对同一固定字体和同一密度保存可复验的移动端参照；若目标为逐像素复现 Windows 文字，则还需要匹配字体文件、光栅化配置和分辨率。相机或颜色变动时复用同一字体资源，字体或密度变动时更新缓存。[SDK 接口](../../sdk/include/enc/gl/chart_layer.h) · [测深字形接口](../../sdk/include/enc/gl/sounding_font.h) · [S-57 运行字典](https://gdal.org/en/stable/drivers/vector/s57.html)

2026-12-08 检查本机现有工具链。`D:/Android/SDK` 有 Android 36、Build Tools 36.0.0、平台工具及 Android 36 x86_64 模拟器镜像。已检查 Android SDK、开发工具、项目目录和用户常用安装位置，未找到 Android NDK 工具链、Android arm64 的 GDAL 或本地缓存的 Mapbox Android AAR。已安装的 OSGeo4W 库面向 Windows x64。以下命令供配齐目标库时构建；本次仅在 PC 完成 SDK 构建和绘制，尚无 arm64 链接产物或 APK 真机运行结果。[CMake 入口](../../CMakeLists.txt) · [Android NDK 工具链参数](https://developer.android.com/ndk/guides/cmake)

```powershell
cmake -S . -B build/android-arm64 -G Ninja `
  "-DCMAKE_TOOLCHAIN_FILE=$env:ANDROID_NDK/build/cmake/android.toolchain.cmake" `
  "-DANDROID_ABI=arm64-v8a" "-DANDROID_PLATFORM=android-$env:ANDROID_MIN_SDK" `
  "-DGDAL_DIR=$env:ANDROID_GDAL_CONFIG" "-DENC_BUILD_PC=OFF" "-DCMAKE_BUILD_TYPE=Release"
cmake --build build/android-arm64 --target enc_gl
```

编出静态库后，将它链接进 JNI 共享库，核实共享库及其动态依赖都是 AArch64，在目标设备实际加载。此步骤能发现静态归档阶段尚未解析的 GDAL/PNG 或其他传递依赖。再用 US5BALBA 原始基础及更新，核对读出版次 6、更新 3。

### 参考图幅与放大提示

单幅叠加可用 `isChartOverzoom(cell.scale, view.scaleDenominator)`；多幅叠加从当前 `ChartQuiltFrame` 读取 `referenceScale()` 和 `overzoom()`。项目的拼图优先使用成功绘制且覆盖视口中心的单元；中心落在空白处时采用当前可见单元中的最高优先级。宿主如另有参考图幅选择策略，可把其分母直接传给同一判定函数。超过 3.9 倍时，PC 画布在海图上方显示 OverZoom。Mapbox 可在自己的界面显示同一状态，透明海图层继续按原版执行 M_COVR、M_CSCL 的图示规则。[固定版实测](../verification/opencpn-scale-reference.md)

## 独立 EGL 宿主实测

Windows x64 上单独建立 CMake 消费项目，以 `add_subdirectory` 引入 SDK、关闭 `ENC_BUILD_PC`。ANGLE 实际创建 OpenGL ES 3.0 pbuffer（Intel Arc / D3D11），直接从更新后 NOAA US5BALBA 读出第 6 版、更新 3。在相同的透明与不透明宿主底色上绘制，768 × 512 图面中，213,511 个像素为全不透明海图，138 个与底色混合，179,567 个完整保留底色。由地理坐标投影到屏上的沉船 #352 可拾取到 VALSOU=3.1、WATLEV=3。销毁 EGLContext 后清除旧拾取，再建上下文重画，393,216 个 RGBA 像素全部相同。消费端关闭普通水深和文字，检验几何、覆盖、点选与上下文。运行文件的直接非系统依赖为 `libEGL.dll`、`libGLESv2.dll` 与 `gdal312.dll`。[消费端工程](../../tests/egl_consumer/CMakeLists.txt) · [完整用例](../../tests/egl_consumer/main.cpp)

在 x64 MSVC 开发者 PowerShell 中运行。示例使用本机已有的 ANGLE 与 OSGeo4W。

```powershell
$eglBuild = 'build/egl-consumer'
$angle = 'D:/Qt/5.15.2/msvc2019_64'
$osgeo = 'D:/OSGeo4W'
cmake -S tests/egl_consumer -B $eglBuild -G 'Visual Studio 17 2022' -A x64 "-DANGLE_ROOT=$angle" "-DGDAL_DIR=$osgeo/lib/cmake/gdal"
cmake --build $eglBuild --config Release --target enc_egl_consumer
Expand-Archive tests/data/updates/US5BALBA.zip "$eglBuild/noaa" -Force
$env:PATH = "$angle/bin;$osgeo/bin;$env:PATH"
$env:GDAL_DATA = "$osgeo/apps/gdal/share/gdal"
$env:S57_CSV = $env:GDAL_DATA
$env:PROJ_DATA = "$osgeo/share/proj"
& "$eglBuild/Release/enc_egl_consumer.exe" "$eglBuild/noaa/ENC_ROOT/US5BALBA" D:/OpenCPN/s57data
dumpbin /dependents "$eglBuild/Release/enc_egl_consumer.exe"
```

## 自定义图层回调

Mapbox 提供 Android C++ 自定义层示例。Kotlin 可在样式加载后注册 `CustomLayerHost`，通过 JNI 调用海图 SDK。选用 OpenGL ES 后端；Mapbox 的 Vulkan 预览当前列出自定义图层为未支持。基础图层与海图在样式中的顺序决定道路、地名和底图标注谁覆盖谁，首轮固定样式和层位进行复验。[Android 原生图层示例](https://docs.mapbox.com/android/maps/examples/native-custom-layer/) · [渲染后端说明](https://docs.mapbox.com/android/maps/guides/)

| 宿主时机 | SDK 调用和所有权 |
|---|---|
| 初读和相机变化 | 在一个串行后台队列扫描目录、调用 `ChartQuiltLayer::prepare`。新相机取消过期准备；把最新的只读帧交还渲染线程，通知地图重绘。视口稳定后才按预算预读。 |
| `initialize` | 在当前 EGL 上下文注入可解析所需 GLES 3 入口的 `ResolveProc`，调用 `initialize(resolve, true)`。设置普通文字和测深字形提供者。 |
| `render` | 取当前物理视口、裁剪与相机，只提交与本帧相机一致的海图帧。等待新帧时可传空帧，保留底图并撤下旧的拾取。先调用 `drawGraphics`，成功后调用 `drawText`。绘入 Mapbox 已绑定的目标，保留底图颜色和已有剪裁；图层完成后 Mapbox 继续绘制后续层。 |
| 点选 | 将触摸位置换成相对当前 GL 视口左上角的物理像素。在渲染线程查询最后实际绘制帧的 `featuresAt`，把单元标识与 S-57 记录返回 UI。 |
| `deinitialize` | 图层关联上下文仍有效时调用 `release`。 |
| `contextLost` | 原上下文已失效，调用 `contextLost` 撤销旧句柄。下一次 `initialize` 在新上下文生成资源；已解码海图可保留。样式重载时按地图生命周期重新挂载图层。 |

回调语义和拼图接口分别见 [Mapbox CustomLayerHost](https://docs.mapbox.com/android/maps/api/11.21.2/mapbox-maps-android/com.mapbox.maps/-custom-layer-host/) · [SDK 拼图与线程约定](../../sdk/include/enc/gl/chart_quilt_layer.h)

## 相机和真机验收

首个宿主将投影设置为平面 Mercator，锁定 bearing、pitch 为零，关闭地形。调用 `northUpMercatorView`，传入同帧已知经纬度及其物理像素标位、GL 视口尺寸、Mapbox zoom、每地图逻辑像素对应的物理像素数与设备物理 DPI。带 padding 的相机可传实际偏移的锚点。函数给出物理像素表示的世界宽、归一化视口中心和供 SCAMIN、拼图使用的比例尺分母。通过 `matchesView` 核验后台准备的帧仍对应当前相机。用至少三个不共线的控制点复核宿主投影，包括移过日期线的副本；触摸坐标需使用同一个物理像素换算。另传 `displayPixelsPerMm` 与整屏 `displayWidthMm`，用于符号、字体和灯弧的物理标定。[Mapbox 相机换算](../../sdk/include/enc/gl/map_camera.h) · [当前相机](../../sdk/include/enc/gl/chart_base.h) · [Mapbox 回调参数](https://docs.mapbox.com/android/maps/api/11.21.2/mapbox-maps-android/com.mapbox.maps/-custom-layer-render-parameters/index.html)

SDK 当前的要素筛选、SENC 线段、灯弧、注记避让、覆盖掩膜与点选都建立在正北向上、二维视口上。将来若支持旋转、透视、地形或 globe，这些阶段需使用相同宿主投影和可见范围；固定像素符号和面填充还需分别检验地表锚定、屏幕朝向以及跨界留白。

在 Android 真机上依次核对 US5BALBA 锚点、S-64 灯标及水深阈值、拼图接缝两侧的拾取、覆盖孔洞底图，以及允许伸出覆盖区的完整符号。切换昼昏夜与显示水深，平移缩放后复核投影和标签位置；经历后台前台、样式重载、上下文丢失及重建。记录型号、GPU、当前 EGL 后端、物理尺寸、冷起首图时间、同一航线的帧时间分布与峰值内存。对尚未取得的正式显示库继续按项目已有独立任务核对。

iOS 版 Mapbox 的自定义图层示例提供 Metal 设备、渲染通道和命令编码器。可共享 S-57 数据、可见单元选择和图示规则；当前 GLES 提交器的着色器、纹理和状态管理需要对应的 Metal 实现。[iOS 官方自定义图层示例](https://docs.mapbox.com/ios/maps/examples/custom-layer/)
