# AA5DBASE 沉船与水下岩礁对照

取 IHO S-64 3.0(.3) 的 `Base/ENC_ROOT/AA5DBASE.000`，第 1 版、第 0 次更新。视口中心为 9.84318°E、10.00525°N，投影像素密度实测为 1.31295183583498 px/m，画布为 2122 × 1203。#113 沉船位于 9.8469977°E、10.0054839°N，#114 水下岩礁位于 9.8393611°E、10.0050249°N。两者的 VALSOU 均为 10 m，关联的 DEPARE #111 为 10–30 m。视口还覆盖 OBSTRN #75。各帧使用相同相机、日间色表、米制、简化点、符号化面界、全显示类别和海图文字。独立测深点显示关闭，危险物条件符号仍可生成标深。

## 发行版实图

Windows 发行程序 `5.14.2-0+37fcbab` 在 `OVERLAY_CHARTS` 插件回调中读取原始 RGB。每组均启动两个新进程，各自从同一原始单元建立 SENC。两个进程的解码 RGB、相机、GPU 参数和有效航海员设置完全一致后才写出 PNG。采集插件分别从 `PI_GetPLIBMarinerSafetyContour` 和 `OpenCPN Config` 的 `OpenCPN S52PLIB Safety Depth` 读回实际生效值。[采集器](../../tools/capture_opencpn_reference.py) · [插件](../../tools/capture_opencpn_reference_pi.cpp) · [上游广播代码](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/pluginmanager.cpp#L1814-L1815)

| 实测安全等深线 / 安全水深 | 原始 RGB SHA-256 | 画面与参数 |
| --- | --- | --- |
| 10 / 10 m | `eda27903485b075474af59f23dc2290bc42147987feafffb6bf2b30392b57e85` | [PNG](../../tests/data/portrayal-reference/aa5dbase-safety-10-opencpn-gl.png) · [清单](../../tests/data/portrayal-reference/aa5dbase-safety-10-opencpn-gl.json) |
| 5 / 5 m | `efd8cac342c4793d1a25a52224ddc952d436d4cef51d7b19a66d8992503693be` | [PNG](../../tests/data/portrayal-reference/aa5dbase-safety-5-opencpn-gl.png) · [清单](../../tests/data/portrayal-reference/aa5dbase-safety-5-opencpn-gl.json) |
| 11 / 11 m | `40ba0bbf1292cacba920fd68b259bdc51c72f8c2ccfd323eea75c749c2990c88` | [PNG](../../tests/data/portrayal-reference/aa5dbase-safety-11-opencpn-gl.png) · [清单](../../tests/data/portrayal-reference/aa5dbase-safety-11-opencpn-gl.json) |

发行版的配置载入和“海图”选项页都把同一个输入写入两个参数，公开插件接口只提供安全等深线的读取函数。由 5/5 改至 11/11 时，原图中有 2,552,279 个像素变化。像素 (50, 50) 的水域底色从 RGB (185, 212, 224) 改为 (151, 196, 241)。[配置载入](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/navutil.cpp#L1275-L1278) · [选项页](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/options.cpp#L7680-L7685) · [公开接口](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/include/ocpn_plugin.h#L4272)

## 独立源码构建的双阈值整图

从固定提交导出 OpenCPN 5.14.2。在 `gui/src/navutil.cpp` 的一处配置读取、`libs/s52plib/src/s52plib.cpp` 的两处配置读取，各增加一行，令安全水深可以单独从 `ENC_REFERENCE_SAFETY_DEPTH` 取值。这三行从修改后文件移除，即可字节还原两个上游文件。构建只生成主程序，跳过插件打包和翻译再生成。采集时沿用发行包的 DLL、日间图集、底图及字体，并由同一机器的 OpenGL 绘制完整单元。各清单中的 `sourceBuild` 记录源码提交、三个输入位置和可执行文件指纹。[独立构建脚本](../../tools/capture_opencpn_reference_build.py)

用 5/5 和 10/10 校准，源码构建与发行程序每组各启动两个进程。两组的相机、实际参数及 2,552,766 个像素均逐项相同。[交叉校准记录](../../tests/data/portrayal-reference/aa5dbase-source-calibration.json)

| 实测安全等深线 / 安全水深 | 两次独立启动的原始 RGB SHA-256 | 画面与参数 |
| --- | --- | --- |
| 5 / 10 m | `efd8cac342c4793d1a25a52224ddc952d436d4cef51d7b19a66d8992503693be` | [PNG](../../tests/data/portrayal-reference/aa5dbase-contour-5-depth-10-opencpn-source-gl.png) · [清单](../../tests/data/portrayal-reference/aa5dbase-contour-5-depth-10-opencpn-source-gl.json) |
| 5 / 11 m | `d6324714d7e67c8a0579cd1cd870609dfbcbbf8856458d51b295ed106c702c58` | [PNG](../../tests/data/portrayal-reference/aa5dbase-contour-5-depth-11-opencpn-source-gl.png) · [清单](../../tests/data/portrayal-reference/aa5dbase-contour-5-depth-11-opencpn-source-gl.json) |

5/10 与发行版 5/5 的 2,552,766 个像素完全相同。在米制条件下，SNDFRM02 比较阈值前给正的源水深加 0.01，10 m 按 10.01 与安全水深比较；两种设置在这里都生成 SOUNDG 数字。[上游标深比较](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp#L2708-L2715)

5/11 与发行版 5/5 相比，有 639 个像素改变。320 个在岩礁的标深窗口 (481, 626) 至 (505, 646)，另 319 个在沉船的标深窗口 (1597, 558) 至 (1621, 578)，两个窗口均不含右端、下端。其余 2,552,127 个像素相同。

## 独立条件过程

驱动从固定标签提交 `bd6986a0854d89c662a3d3cab011e629337fcb88` 取出 WRECKS02、OBSTRN04 及其调用的五个辅助过程，使用发行版 wxWidgets 的 wxString。GDAL 提供源点属性及与其相交的水域。驱动设置两个航海员参数、调用上游函数并记录原始指令序列。10/10 时两个点均为 ISODGR51。5/10 时，#113 为 DANGER52 加 Wk，#114 为 DANGER51，二者均附 SOUNDG21 和 SOUNDG10。5/11 时两个点的标深均改为 SOUNDS21 和 SOUNDS10。11/11 时 #113 的主符号会变为 DANGER51。[上游规则](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp) · [采集脚本](../../tools/capture_opencpn_hazard_rules.py) · [输入适配与调用](../../tools/capture_opencpn_hazard_rules.cpp) · [逐对象逐设置原始指令](../../tests/data/portrayal-reference/aa5dbase-hazard-rules.json)

## 复跑上游采集

在 Windows x86 MSVC 开发者 PowerShell 中，从本仓库根目录运行。下列环境变量指向已有资源，分别为原始 AA5DBASE.000、OpenCPN 源码仓库、5.14.2 发行包目录、wxWidgets 3.2.9 开发目录、解压的 Windows 构建支持目录，以及上游指定的 shapelib 1.6.1 和 rapidjson 1.1.0 源包。脚本校验单元的 SHA-256 和两个源包的上游校验值。把 GDAL 的 `ogrinfo` 和对应数据目录配置好即可重新提取条件指令。

```powershell
$capture = @('--source', $env:OPENCPN_SOURCE, '--install', $env:OPENCPN_INSTALL, '--wx-include', (Join-Path $env:WX_ROOT 'include'))
$cell = $env:AA5DBASE_CELL
$referenceBuild = 'build/opencpn-source-reference'
$output = 'build/aa5dbase-reference'
python -B tools/capture_opencpn_reference.py @capture --s64-base $cell --safety 5 --output $output
python -B tools/capture_opencpn_reference_build.py --source $env:OPENCPN_SOURCE --work $referenceBuild --buildwin $env:OPENCPN_BUILDWIN --wx $env:WX_ROOT --shapelib $env:SHAPELIB_ARCHIVE --rapidjson $env:RAPIDJSON_ARCHIVE
foreach ($depth in 5, 10, 11) {
    python -B tools/capture_opencpn_reference.py @capture --s64-base $cell --source-build $referenceBuild --safety 5 --safety-depth $depth --output $output
}
python -B tools/capture_opencpn_reference.py @capture --s64-base $cell --source-build $referenceBuild --safety 10 --safety-depth 10 --output $output
python -B tools/capture_opencpn_hazard_rules.py @capture --cell $cell --ogr (Get-Command ogrinfo).Source --output (Join-Path $output 'rules.json')
```
