# 灯光、扇区与灯质文字

桌面查找表中的 `CS(LIGHTS05)` 在固定版本 OpenCPN 5.14.2 实际转入 `LIGHTS06`。普通 Qt 软件画布按 HPGL 的 ST2 绘制半透明灯芒，Windows OpenGL 画布按固定版的缓存矢量符号路径绘制 LIGHTS11、LIGHTS12、LIGHTS13 和 LITDEF11。固定版将灯芒按 5/7 缩小，乘以 0.8 的矢量标定系数及显示器物理密度，再将 HPGL 点截为整数绘入 Windows 内存设备。此路径所得的笔画和多边形不透明，背景由色键产生透明度。SDK 按实际浮点标位线性采样同一张缓存图，并用其可见墨迹点选。宿主调用单图或拼图的 `featuresAt` 时，通过 `OverlayFrame::openGlSurface` 指定使用 OpenGL 画布。[固定版条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp) · [固定版图形](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) · [固定版纹理绘制](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp)

在固定港图的 2122 × 1203 帧上，Intel Arc、Windows OpenGL 4.6、192 DPI、3072 像素／312 毫米，分别取两处灯芒的 54 × 54 像素窗口与 OpenCPN 原始帧比较。下表修正前按任一 RGB 通道相差超过 1 计，修正后要求所有通道逐像素完全相同。坐标原点为帧左上。

| 控点 | 窗口左上角 | 修正前差异 | 修正后差异 | 与原版同色同位置的纯色像素 |
|---|---:|---:|---:|---:|
| LIGHTS #23 红灯 | (1149, 855) | 898 | 0 | 281 / 281 |
| LIGHTS #29 黄灯 | (1011, 1047) | 807 | 0 | 251 / 251 |

原版把点对象按 SENC 顺序加入同一优先级的绘制队列。黄灯与系泊设施重合时，SDK 按该顺序叠绘，再在最终窗口缓冲绘制灯质注记。灯芒保留完整的二次幂纹理与重复寻址，双线性采样在透明边缘也能取到对侧的墨迹。单独隐藏原版灯光后，远端的四个暗色像素均恢复为水色；重新启用灯光时，SDK 与原版的四处 RGB 完全相同。固定版纹理缓存未把灯芒方向纳入键，尚缺同位 45° 灯的独立参考画面。若单独生成 45° 纹理会使整束灯色被原点裁去，SDK 保留原方向的矢量灯芒。[原版画面和采集条件](opencpn-frame.md)

原生宿主图层另有固定版三灯整幅及航渡线逐类开关实验，覆盖独立 GPU 绘制和普通水深。[原生对照与复跑](native-lights.md)

## 真实海图控点

三张 S-64 §3.1 测试图均为版次 1、更新 0。逐张读取可确认 Base 及 Other 两张没有 LIGHTS 要素。标准显示测试图 `AA5STNDR` 的三条灯光如下。选日间、标准显示、简化点符号，先在 1:70000 观察东侧，再在 1:20000 放大。可在文字组选项中切换 23。[S-64 标准显示参考](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=74)

| 记录 | 经度、纬度 | 图面核对 |
|---|---|---|
| LIGHTS #1 | 10.1565329°, 10.1525477° | COLOUR=1、LITCHR=2；标位东南侧呈 LITYW 黄色灯芒。 |
| LIGHTS #27 | 10.1509944°, 10.1443706° | 白色两闪、5 秒。海上观测扇区 270° 至 0° 的边线，从灯位朝东及朝南，弧通过东南象限。图面灯质为 Fl(2) W 5s，拾取详情可查两个源角度。 |
| LIGHTS #118 | 10.1506989°, 10.1523641° | 未记录灯色，按 LITDEF11 绘出 CHMGD 色灯芒。 |

巴尔的摩 `US5BALBA` 版次 6、更新 3 的 LIGHTS #23 与 BOYLAT #14 共位，经纬度 −76.5773056°, 39.2145106°。放大到 1:29999 以内后可同时命中灯与浮标，灯质为 Fl R 4s。日间、黄昏及夜间用同一矢量形状，LITRD 按所选色表与底图混色。

Windows GL 的 `BuildHPGLTexture` 在本机参考密度下将红、黄灯芒存入 128 × 256 纹理。`RenderCachedVectorSymbol` 绘制完整矩形。线性过滤和 `GL_REPEAT` 会在次像素位置把首行、首列的墨迹带到矩形远边。固定视口关闭原版 LIGHTS 时，(1276,855)、(1138,1047)、(1149,1110)、(1276,1110) 四点都恢复水色。打开灯标后，SDK 与原版在四点的 RGB 逐通道相等。视口查询和点选覆盖这段半纹素边缘。[整帧复验](opencpn-frame.md)

## 条件分支

- 扇区方位按从海上望向灯位解释。普通扇区弧半径 20 mm，边线长 25 mm。两个同位扇区有正角度的交集时，较窄扇区弧延至 25 mm，端点仅相接时两弧都是 20 mm。弱、遮蔽及部分遮蔽的扇区按 LITVIS 绘 CHBLK 虚线。该半径、线型和重叠判定采用 IHO 公开流程。项目继续保留原桌面规则对小于 1° 的扇区绘全周圈的行为。[LIGHTS06 扇区图及图 9](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=144)
- 无扇区的短程灯通常以 135° 绘制。与另一盏灯共位且含白、黄或橙色时转到 45°。白红用红，白绿用绿，蓝黄及橙色用黄。航空、航空障碍和莫尔斯灯保留灯芒；定向灯及莫尔效应灯依据 ORIENT 反向投绘，缺定向值时用问号。其他无扇区的长程灯沿用已选桌面全周圈的色别半径。[LIGHTS06 灯芒、颜色与方向](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=142)
- 图面灯质使用文字组 23；对象名使用宿主的名称组。依次组合类别、灯质、周期分组、颜色、周期、高度、射程和状态。测量值最多保留一位小数。图面保留定向灯来向，普通扇区的起止角可由对象详情读取。测试采用带原始属性的实际记录及受控多灯组合。[IHO 关于图面灯质及文字组](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=142)

在含真实 S-64 文件的构建目录运行以下检查。各表的目标像素、透明度和尺寸直接由参考定义核对；附加合成样本覆盖蓝黄、橙色、共位灯排序、跨 0° 扇区相交与相切，以及定向灯文字。

2026-12-05 在 Windows、Qt 5.15.2 的 Release 构建强制使用真实 S-64 数据复验。QtTest 的 `nav_symbols_test` 报告 8 项通过、0 项跳过，包含实际三图与共位灯组合。

```powershell
$env:ENC_S64_DISPLAY_DIR = "$PWD/build/task08final/iho-s64"
$env:ENC_REQUIRE_REFERENCE_PORTRAYAL = '1'
ctest --test-dir build/task08final -C Release -R '^(nav_symbols|nav_ui)$' --output-on-failure
```
