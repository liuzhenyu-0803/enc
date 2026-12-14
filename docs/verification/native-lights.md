# 原生灯光和航渡线整幅对照

## 窄扇区和跨图幅点选

US5BALBA 第 6 版更新 3 的 Curtis Bay Channel Directional Sector Light 位于 39.2211747°N、76.5763294°W。五条相邻的 LIGHTS 记录从 266.8° 延续到 270.2°。原始方位从海上望向灯位，图上从灯位向外绘制时反转 180°，五段合起来占 86.8° 至 90.2°。同位的 #25 为独立灯芒。

| LIGHTS 记录 | 海图扇界 | 图面色带 |
|---|---|---|
| #28、#33 | 266.8° 至 267.6°、267.6° 至 268.3° | 红 |
| #34 | 268.3° 至 268.7° | 黄，代表白光 |
| #22、#27 | 268.7° 至 269.4°、269.4° 至 270.2° | 绿 |

固定版 OpenCPN 的旧程序把小于 1° 的扇区并入整圈分支。SDK 保留独立的原版指令对照，实际绘图取原始扇界。相邻扇区在同一半径上拼接。同位方位重叠时先画宽扇区，窄扇区向外排，每层间隔 5 mm，整组再用浮点比例适配物理屏宽。5 mm 是本项目的布局选择。扇界虚线在窄色带处断开，避免盖住颜色。[IHO 对旧扇区规则的更正](https://docs.iho.int/mtg_docs/com_wg/DIPWG/DIPWG_Misc/S-52_Maintenance_Documents/MD05_Jan2008.pdf#page=47) · [上游程序](../../third_party/opencpn/portrayal/lights.inc)

原生拼图按灯位分配归属。各幅先提交填充、边界与线，再依显示优先级提交点符号，最后提交文字。灯光与灯质注记使用拼图有效覆盖并集，拾取按相反顺序查同一帧的笔迹。在 360 DPI、屏宽 113 mm、1∶20 000 的接缝测试中，灯弧进入 US5BALBB 后优先命中西幅的灯光，仍能查到东幅底层要素。排除灯位或在弧线下方挖出覆盖孔洞时，相应笔迹与命中一起消失。[接缝测试](../../tests/native_quilt_test.cpp) · [扇界和同位灯测试](../../tests/native_lights_test.cpp)

## 固定海图

S-64 的 AA5STNDR，版次 1、更新 0，固定相机为 10.1535°E、10.1486°N，实测 0.7201440382242202 px/m。参考图由两个独立启动的 OpenCPN 5.14.2 发行版进程在 OVERLAY_CHARTS 阶段读取相同的 OpenGL 目标，各自建立 SENC。SDK 原生图层另行解析原始单元、绘制海图，只有字体由 Windows 宿主提供。固定 Intel Arc、192 DPI、3072 px / 312 mm、MSAA 0，2122 × 1203 的 2,552,766 个 RGB 像素全部相同，最大通道差 0。RGB 的 SHA-256 为 `38764a0bbae89d8bcb48962196a57beefd749909f66f9decc3cf40fd64df3f25`。[发行版原图](../../tests/data/portrayal-reference/aa5stndr-lights-opencpn-gl.png) · [帧清单与输入摘要](../../tests/data/portrayal-reference/aa5stndr-lights-opencpn-gl.json)

| 记录 | 原版在这张图上的可见内容 |
|---|---|
| LIGHTS #1 | 白灯的黄色灯芒及灯质 |
| LIGHTS #118 | 灯色缺失，使用 LITDEF11 的洋红灯芒 |
| LIGHTS #27 | 扇区弧、黑色轮廓、两条虚线边以及灯质 `Fl2 5s`（记录中的 `SIGGRP` 是字符 `2`）。两侧原始角度 270° 和 0° |
| FERYRT #28、#29、#135 | 两条黑色航渡线及一条洋红航渡线；每条线包含交替的矢量笔迹和末端实线 |

发行版读取 `[Settings/ObjectFilter]` 的用户分类开关后，可在同一视口单独隐藏 FERYRT。MARINERS_STANDARD 的全部类开启时，整图与 OTHER 原参照的 RGB 及 PNG 摘要都相同。只关 FERYRT 后有 1,199 个像素变化，边界框为 x ∈ [0,414)、y ∈ [58,619)。单类关闭帧的 RGB SHA-256 为 `4387fc49ea3463d20582b8fe8bf2b47ff52649531b7f90b937e107f9a7ab8151`。原先的 899 个 SDK 差异中，779 处属于原航渡线笔身，120 处是 SDK 多画的线尾像素。上游 HPGL 笔身透明度为 255/256。最后一组 HPGL 已设置的笔宽继续用于不足一周期的尾段。SDK 统一按此规则提交复合线。[复合线绘制](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L6540-L6836) · [HPGL 笔迹](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L11925-L12019)

## 图形与文字

SDK 移植固定标签的 LIGHTS06、LITDSN01、灯弧片元和矢量灯芒逻辑。该标签同位灯改转 45° 的代码被注释；运行分支保持 135°。同位同灯质消重，不同灯质使用第二行。扇区灯质不追加灯色。原版的设备毫米影响扇区半径、线宽和虚线长度。独立小屏测试用 73 mm 宽和 312 mm 宽、同一像素密度，验证灯弧取显示器宽度；桌面缩窄窗口不改变该物理宽度。[条件与灯质](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp) · [移植入口](../../sdk/gl/light_marks.cpp) · [灯弧](../../sdk/gl/light_arcs.cpp)

原生图层和 Qt 从同一个 `LIGHTS05` 获取 SY、CA 和 TX，生产使用的函数体由固定提交抽出。以独立 x86 wxWidgets 运行上游原函数获得 376 组输出，覆盖全部 29 种灯质、各灯色、射程、遮蔽、扇区端点、源次序及图面文字。8.5 米在固定版本的灯质中显示为 9m，邻近非中点分别舍入。单元中的同位灯按 SENC 的经纬度双精度值比较，避免两盏相邻的灯因浮点投影重合而相互遮掉注记。[原版函数](../../third_party/opencpn/portrayal/lights.inc) · [SDK 适配](../../sdk/src/light_procedure.cpp) · [原版指令记录](../../tests/data/portrayal-reference/lights05-cases.tsv)

原生图层和 Qt 主窗口先用源经纬度范围、显示类别及 SCAMIN 筛选候选，再按 SENC 原序计算第一次可见的灯。平移重绘从每幅图的缓存取得之前的指令。单幅的接边裁剪变体复用同一缓存，拼图中的单元按当前宿主的绘制顺序共用上一盏灯的位置和说明；另起一个宿主会建立独立状态。涉及海员显示参数的切换重算条件规则，并保留原过程的上一盏灯。专测中，A 和 C 是同位红灯，B 在远处。先看 A/C 时 C 的文字省略，首次看整图按 A、B、C 求值时 C 有文字。原版对相应访问顺序的输出、平移返回、改变避让开关及宿主隔离均有记录。Qt 主窗口、QPainter 对照、点选及原生图层共用同一首次可见索引。点选按整个相机视口更新条件状态，然后才用点击窗口搜寻具体墨迹。[原版可见性与缓存](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L7789-L7858) · [首次可见轨迹](../../tests/data/portrayal-reference/lights05-history.tsv)

首次查看屏幕边缘的灯时，原版使用灯位四边各一角分的地理框。绘过后，位图按定位点和完整图块扩张，灯弧按圆心与半径扩张，TX 按实测文字框扩张。扇区的方位虚线和缓存矢量灯芒的透明纹理边缘不计入地理框。首次文字指令被避让时仍会写回测量框。缩放或修改显示设置会围绕灯位缩放有效框并清除有效标志，原版继续用这些边界判断位置，下次扩大时首条实际写回的指令会替换这个框。Qt 和原生图层共用扩张、换日线处理和失效逻辑。独立程序直接执行固定提交的位置检查、缩放和经纬度扩张函数，逐帧记录可见性、有效标志、四条边和灯质命令。30 帧覆盖灯弧、位图、特殊矢量、没有文字的灯芒和跨 180° 经线的扇区。Qt 另以真实字体在 96 和 144 DPI 复核先看到整灯、再平移到只剩文字时的绘图和点选。[原版包围框轨迹](../../tests/data/portrayal-reference/lights05-bounds.tsv) · [上游缩放逻辑](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/s57chart.cpp#L4434-L4476) · [直接复用的经度扩张](../../third_party/opencpn/geoprim/light_bounds.inc)

灯芒按原始 XML 指令栅格化到透明的二次幂纹理，保留 Windows 原版色键、宽笔端帽、整数坐标变换与重复寻址。测试对四种灯芒、三套配色及八档密度（约 3.78 至 31 px/mm），逐一比较纹理中的所有 RGBA 字节。96 组与独立 Windows GDI 对照相同。宽笔轮廓来自对空白路径调用 WidenPath，重建工具只使用笔宽及方向。运行时 SDK 仅使用 C++、显示表及几何数据。测试套件 4 项通过，含初始化及清理。[纹理实现](../../sdk/gl/light_flare.cpp) · [笔形重建工具](../../tools/capture_opencpn_pen_geometry.py) · [独立对照](../../tests/native_lights_test.cpp)

另在同一座巴尔的摩港相机下，两个发行版进程开启独立 SOUNDG，得到相同的 RGB SHA-256 `033937f47c4342326d709f0886e69f9376ede24e664533d08739954f9a3cb171`。ON/OFF 对照提供 58 个源测深的 22,150 个变化像素，可独立检验普通水深字形、位置和颜色。[普通测深参照](../../tests/data/portrayal-reference/us5balba-352-soundings-opencpn-gl.png) · [固定采集清单](../../tests/data/portrayal-reference/us5balba-352-soundings-opencpn-gl.json)

## 复跑

在已有 x86 MSVC、OpenCPN 发行版与同版 wxWidgets 头文件的环境中运行。下列 `$capture` 按 AA5DBASE 说明配置，`$cell` 指向 S-64 Standard/ENC_ROOT/AA5STNDR.000。原生重绘使用此文件和上游原始底图。[采集工具与环境](aa5dbase-reference.md)

```powershell
python -B tools/capture_opencpn_lights.py --source $env:OPENCPN_SOURCE --install $env:OPENCPN_INSTALL --wx-include (Join-Path $env:WX_ROOT include) --output tests/data/portrayal-reference/lights05-cases.tsv
python -B tools/capture_opencpn_reference.py @capture --s64-standard $cell --output build/lights-ref
python -B tools/capture_opencpn_reference.py @capture --s64-standard $cell --mariner-hide NONE --output build/lights-ref
python -B tools/capture_opencpn_reference.py @capture --s64-standard $cell --mariner-hide FERYRT --output build/lights-ref
python -B tools/capture_opencpn_reference.py @capture --show-soundings --output build/lights-ref
python -B tools/check_reference_frame.py $renderer tests/data/portrayal-reference/aa5stndr-lights-opencpn-gl.json $cell (Split-Path $cell) $basemap --native
ctest --test-dir $build -C Release -R '^native_lights$' --output-on-failure
```
