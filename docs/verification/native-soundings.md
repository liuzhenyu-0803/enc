# 原生普通测深对照

在 NOAA 巴尔的摩港图 `US5BALBA` 第 6 版、更新 3 的固定港区相机中，视口内有 58 个原始 `SOUNDG` 测点，水深为 0.9 到 11.8 米。原版和 SDK 原生图层分别切换显示普通测深，两边改变了同样的 **22,150 个像素**。逐点比较这 22,150 处变化的坐标、开启前 RGB 和开启后 RGB，差异为 **0**。

## 固定输入

- 图像为 2122 × 1203 物理像素，Windows DPI 为 192，安全水深和安全等深线均为 10 米。相机、色表、字体、交换集及宿主底图的身份记录在基准清单内。[普通测深关闭](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.json) · [普通测深开启](../../tests/data/portrayal-reference/us5balba-352-soundings-opencpn-gl.json)
- 基准取自独立运行的 OpenCPN 5.14.2。原生候选通过 `render_chart_frame --native` 重新读取同一 S-57 单元、原版图示资源和宿主数字字体，在 Intel Arc 桌面 OpenGL 上成像。[关闭参考图](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.png) · [开启参考图](../../tests/data/portrayal-reference/us5balba-352-soundings-opencpn-gl.png)

## 核验方式

在已配置参考数据和原版资源的 Windows 构建目录中，可以同时复放两份清单。

```powershell
ctest --test-dir build/task15 -C Release -R '^opencpn_harbor(_soundings)?_native$' --output-on-failure
```

分别用两份清单生成完整候选帧。在每组开启、关闭的 RGB8 图像间逐像素遍历，保留 RGB 有变化的位置。从上到下、从左到右，依次拼接 `x`、`y`（各为 16 位小端无符号数）、关闭时 RGB 三字节、开启时 RGB 三字节。两组记录的 SHA-256 相同。

```text
aec09b05098865651ebc6ed993ecf11a43359d1b486f22341d9a6e2430420329
```

本项覆盖整数与小数的排布、安全水深两侧的颜色、半透明笔画以及延伸到海图边界另一侧的数字。绘制时以源测点判断其所属的有效覆盖，保留完整数字。在奇数物理尺寸上，`RenderMPSArray` 使用的双精度半视口中心以及原版逐字正交变换的浮点舍入会影响纹理边缘。点选沿同一次提交的字形三角形和透明度检查。[点图示](../../sdk/gl/point_marks.cpp) · [宿主数字字体](../../sdk/qt/native_sounding_font.cpp) · [原生图层](../../sdk/gl/chart_layer.cpp)

这个结果覆盖此固定港区相机内的普通测深。海图其它图示由开启、关闭各自的整幅画面对照验收。[整幅画面验收](opencpn-frame.md)
