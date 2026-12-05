# 灯光、扇区与灯质文字

桌面查找表中的 `CS(LIGHTS05)` 在固定版本 OpenCPN 5.14.2 实际转入 `LIGHTS06`。本 SDK 使用该桌面库的 LIGHTS11、LIGHTS12、LIGHTS13、LITDEF11、LIGHTS81、LIGHTS82 及 QUESMRK1 原始矢量，保留笔迹、定位点和透明度。灯芒填色的 ST2 表示半透明，HPGL 另有独立的不透明轮廓。相同的笔迹用于灯色切换和点选。[固定版条件过程](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp) · [固定版图形](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml)

## 真实海图控点

三张 S-64 §3.1 测试图均为版次 1、更新 0。逐张读取可确认 Base 及 Other 两张没有 LIGHTS 要素。标准显示测试图 `AA5STNDR` 的三条灯光如下。选日间、标准显示、简化点符号，先在 1:70000 观察东侧，再在 1:20000 放大。可在文字组选项中切换 23。[S-64 标准显示参考](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=74)

| 记录 | 经度、纬度 | 图面核对 |
|---|---|---|
| LIGHTS #1 | 10.1565329°, 10.1525477° | COLOUR=1、LITCHR=2；标位东南侧呈 LITYW 黄色灯芒。 |
| LIGHTS #27 | 10.1509944°, 10.1443706° | 白色两闪、5 秒。海上观测扇区 270° 至 0° 的边线，从灯位朝东及朝南，弧通过东南象限。图面灯质为 Fl(2) W 5s，拾取详情可查两个源角度。 |
| LIGHTS #118 | 10.1506989°, 10.1523641° | 未记录灯色，按 LITDEF11 绘出 CHMGD 色灯芒。 |

巴尔的摩 `US5BALBA` 版次 6、更新 3 的 LIGHTS #23 与 BOYLAT #14 共位，经纬度 −76.5773056°, 39.2145106°。放大到 1:29999 以内后可同时命中灯与浮标，灯质为 Fl R 4s。日间、黄昏及夜间用同一矢量形状，LITRD 按所选色表与底图混色。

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
