# 原生灯光和航渡线整幅对照

## 固定海图

S-64 的 AA5STNDR，版次 1、更新 0，固定相机为 10.1535°E、10.1486°N，实测 0.7201440382242202 px/m。参考图由两个独立启动的 OpenCPN 5.14.2 发行版进程在 OVERLAY_CHARTS 阶段读取相同的 OpenGL 目标，各自建立 SENC。SDK 原生图层另行解析原始单元、绘制海图，只有字体由 Windows 宿主提供。固定 Intel Arc、192 DPI、3072 px / 312 mm、MSAA 0，2122 × 1203 的 2,552,766 个 RGB 像素全部相同，最大通道差 0。RGB 的 SHA-256 为 `38764a0bbae89d8bcb48962196a57beefd749909f66f9decc3cf40fd64df3f25`。[发行版原图](../../tests/data/portrayal-reference/aa5stndr-lights-opencpn-gl.png) · [帧清单与输入摘要](../../tests/data/portrayal-reference/aa5stndr-lights-opencpn-gl.json)

| 记录 | 原版在这张图上的可见内容 |
|---|---|
| LIGHTS #1 | 白灯的黄色灯芒及灯质 |
| LIGHTS #118 | 灯色缺失，使用 LITDEF11 的洋红灯芒 |
| LIGHTS #27 | 扇区弧、黑色轮廓、两条虚线边以及灯质 `Fl(2) 5s`。两侧原始角度 270° 和 0° |
| FERYRT #28、#29、#135 | 两条黑色航渡线及一条洋红航渡线；每条线包含交替的矢量笔迹和末端实线 |

发行版读取 `[Settings/ObjectFilter]` 的用户分类开关后，可在同一视口单独隐藏 FERYRT。MARINERS_STANDARD 的全部类开启时，整图与 OTHER 原参照的 RGB 及 PNG 摘要都相同。只关 FERYRT 后有 1,199 个像素变化，边界框为 x ∈ [0,414)、y ∈ [58,619)。单类关闭帧的 RGB SHA-256 为 `4387fc49ea3463d20582b8fe8bf2b47ff52649531b7f90b937e107f9a7ab8151`。原先的 899 个 SDK 差异中，779 处属于原航渡线笔身，120 处是 SDK 多画的线尾像素。上游 HPGL 笔身透明度为 255/256。最后一组 HPGL 已设置的笔宽继续用于不足一周期的尾段。SDK 统一按此规则提交复合线。[复合线绘制](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L6540-L6836) · [HPGL 笔迹](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L11925-L12019)

## 图形与文字

SDK 移植固定标签的 LIGHTS06、LITDSN01、灯弧片元和矢量灯芒逻辑。该标签同位灯改转 45° 的代码被注释；运行分支保持 135°。同位同灯质消重，不同灯质使用第二行。扇区灯质不追加灯色。原版的设备毫米影响扇区半径、线宽和虚线长度。独立小屏测试用 73 mm 宽和 312 mm 宽、同一像素密度，验证灯弧取显示器宽度；桌面缩窄窗口不改变该物理宽度。[条件与灯质](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp) · [移植入口](../../sdk/gl/light_marks.cpp) · [灯弧](../../sdk/gl/light_arcs.cpp)

灯芒按原始 XML 指令栅格化到透明的二次幂纹理，保留 Windows 原版色键、宽笔端帽、整数坐标变换与重复寻址。测试对四种灯芒、三套配色及八档密度（约 3.78 至 31 px/mm），逐一比较纹理中的所有 RGBA 字节。96 组与独立 Windows GDI 对照相同。宽笔轮廓来自对空白路径调用 WidenPath，重建工具只使用笔宽及方向。运行时 SDK 仅使用 C++、显示表及几何数据。测试套件 4 项通过，含初始化及清理。[纹理实现](../../sdk/gl/light_flare.cpp) · [笔形重建工具](../../tools/capture_opencpn_pen_geometry.py) · [独立对照](../../tests/native_lights_test.cpp)

另在同一座巴尔的摩港相机下，两个发行版进程开启独立 SOUNDG，得到相同的 RGB SHA-256 `033937f47c4342326d709f0886e69f9376ede24e664533d08739954f9a3cb171`。ON/OFF 对照提供 58 个源测深的 22,150 个变化像素，可独立检验普通水深字形、位置和颜色。[普通测深参照](../../tests/data/portrayal-reference/us5balba-352-soundings-opencpn-gl.png) · [固定采集清单](../../tests/data/portrayal-reference/us5balba-352-soundings-opencpn-gl.json)

## 复跑

在已有 x86 MSVC、OpenCPN 发行版与同版 wxWidgets 头文件的环境中运行。下列 `$capture` 按 AA5DBASE 说明配置，`$cell` 指向 S-64 Standard/ENC_ROOT/AA5STNDR.000。原生重绘使用此文件和上游原始底图。[采集工具与环境](aa5dbase-reference.md)

```powershell
python -B tools/capture_opencpn_reference.py @capture --s64-standard $cell --output build/lights-ref
python -B tools/capture_opencpn_reference.py @capture --s64-standard $cell --mariner-hide NONE --output build/lights-ref
python -B tools/capture_opencpn_reference.py @capture --s64-standard $cell --mariner-hide FERYRT --output build/lights-ref
python -B tools/capture_opencpn_reference.py @capture --show-soundings --output build/lights-ref
python -B tools/check_reference_frame.py $renderer tests/data/portrayal-reference/aa5stndr-lights-opencpn-gl.json $cell (Split-Path $cell) $basemap --native
ctest --test-dir $build -C Release -R '^native_lights$' --output-on-failure
```
