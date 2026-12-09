# 灯光、扇区与灯质文字

桌面查找表中的 `CS(LIGHTS05)` 在固定版本 OpenCPN 5.14.2 实际转入 `LIGHTS06`。普通 Qt 软件画布按 HPGL 的 ST2 绘制半透明灯芒，Windows OpenGL 画布按固定版的缓存矢量符号路径绘制 LIGHTS11、LIGHTS12、LIGHTS13 和 LITDEF11。固定版将灯芒按 5/7 缩小，乘以 0.8 的矢量标定系数及显示器物理密度，再将 HPGL 点截为整数绘入 Windows 内存设备。此路径所得的笔画和多边形不透明，背景由色键产生透明度。SDK 按实际浮点标位线性采样同一张缓存图，并用其可见墨迹点选。宿主调用单图或拼图的 `featuresAt` 时，通过 `OverlayFrame::openGlSurface` 指定使用 OpenGL 画布。[固定版条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp) · [固定版图形](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) · [固定版纹理绘制](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp)

在固定港图的 2122 × 1203 帧上，Intel Arc、Windows OpenGL 4.6、192 DPI、3072 像素／312 毫米，分别取两处灯芒的 54 × 54 像素窗口与 OpenCPN 原始帧比较。下表修正前按任一 RGB 通道相差超过 1 计，修正后要求所有通道逐像素完全相同。坐标原点为帧左上。

| 控点 | 窗口左上角 | 修正前差异 | 修正后差异 | 与原版同色同位置的纯色像素 |
|---|---:|---:|---:|---:|
| LIGHTS #23 红灯 | (1149, 855) | 898 | 0 | 281 / 281 |
| LIGHTS #29 黄灯 | (1011, 1047) | 807 | 0 | 251 / 251 |

原版把点对象按 SENC 顺序加入同一优先级的绘制队列。黄灯与系泊设施重合时，SDK 按该顺序叠绘，再在最终窗口缓冲绘制灯质注记。灯芒保留完整的二次幂纹理与重复寻址，双线性采样在透明边缘也能取到对侧的墨迹。单独隐藏原版灯光后，远端的四个暗色像素均恢复为水色；重新启用灯光时，SDK 与原版的四处 RGB 完全相同。同位短程灯沿用原过程实际执行的 135° 方向。[原版画面和采集条件](opencpn-frame.md)

原生宿主图层另有固定版三灯整幅及航渡线逐类开关实验，覆盖独立 GPU 绘制和普通水深。[原生对照与复跑](native-lights.md)

## 真实海图控点

三张 S-64 §3.1 测试图均为版次 1、更新 0。逐张读取可确认 Base 及 Other 两张没有 LIGHTS 要素。标准显示测试图 `AA5STNDR` 的三条灯光如下。选日间、标准显示、简化点符号，先在 1:70000 观察东侧，再在 1:20000 放大。可在文字组选项中切换 23。[S-64 标准显示参考](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=74)

| 记录 | 经度、纬度 | 图面核对 |
|---|---|---|
| LIGHTS #1 | 10.1565329°, 10.1525477° | COLOUR=1、LITCHR=2；标位东南侧呈 LITYW 黄色灯芒。 |
| LIGHTS #27 | 10.1509944°, 10.1443706° | 白色两闪、5 秒。海上观测扇区 270° 至 0° 的边线，从灯位朝东及朝南，弧通过东南象限。图面灯质为 `Fl2 5s`，源记录的 `SIGGRP=2` 无括号，拾取详情可查两个源角度。 |
| LIGHTS #118 | 10.1506989°, 10.1523641° | 未记录灯色，按 LITDEF11 绘出 CHMGD 色灯芒。 |

巴尔的摩 `US5BALBA` 版次 6、更新 3 的 LIGHTS #23 与 BOYLAT #14 共位，经纬度 −76.5773056°, 39.2145106°。放大到 1:29999 以内后可同时命中灯与浮标，灯质为 Fl R 4s。日间、黄昏及夜间用同一矢量形状，LITRD 按所选色表与底图混色。

Windows GL 的 `BuildHPGLTexture` 在本机参考密度下将红、黄灯芒存入 128 × 256 纹理。`RenderCachedVectorSymbol` 绘制完整矩形。线性过滤和 `GL_REPEAT` 会在次像素位置把首行、首列的墨迹带到矩形远边。固定视口关闭原版 LIGHTS 时，(1276,855)、(1138,1047)、(1149,1110)、(1276,1110) 四点都恢复水色。打开灯标后，SDK 与原版在四点的 RGB 逐通道相等。视口查询和点选覆盖这段半纹素边缘。[整帧复验](opencpn-frame.md)

## 条件分支

普通扇区的半径由射程决定。缺省射程 9 海里取 10 mm，15 至不足 30 海里取 15 mm，30 海里及以上取 20 mm。边线长 25 mm。LITVIS=3、7、8 的弧使用 CHBRN 细笔。角度从海上望向灯位，起止角反向后各自保留一位小数。小于 1° 或正好全周的扇区进入全周圈规则。同位的较窄扇区仍使用其自身射程确定半径。[OpenCPN 条件过程](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp#L1327-L1628)

无扇区的灯以 10 海里为界，短程使用 135° 灯芒，长程使用全周灯圈。泛光灯、聚光灯与条带灯先行选择专用符号。定向灯和源码八进制 016（十进制 14）进入问号分支。短程灯芒和扇区对黄色的枚举集合不同，按原代码分别处理。[颜色与灯圈选择](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp#L407-L480)

图面灯质由 `_LITDSN01` 生成。连续同位灯与上一条显示的灯质相同时省略文字，不同灯质放在第二行。换了标位后重新从第一行开始。扇区灯省略灯色与射程。原生图层、Qt 图面及点选按同一宿主内的首次可见顺序缓存原过程结果。对象详情仍可显示源状态与扇区角度。[生产灯规则](../../sdk/src/light_procedure.cpp) · [原版属性对照](../../tests/data/portrayal-reference/lights05-cases.tsv)

```powershell
$env:ENC_S64_DISPLAY_DIR = "$PWD/build/task08final/iho-s64"
$env:ENC_REQUIRE_REFERENCE_PORTRAYAL = '1'
ctest --test-dir build/task08final -C Release -R '^(nav_symbols|nav_ui)$' --output-on-failure
```
