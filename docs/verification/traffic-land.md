# 08.4 地标、陆地与桥梁和 08.5 航行区域

重放使用 S-64 3.0(.3) 的 §3.1 原始单元、日间色表、简化点和 10 米安全等深线、10 米安全水深。标准显示测试页的官方截图使用 1:70 000。下表放大到 1:12 000 至 1:24 000，便于在 Qt 中区分相邻符号和边界。坐标均为经度在前、纬度在后。[S-64 标准显示测试页](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=74)

## 地标和岸上构筑物

| 原图与记录 | 观察位置和预期 |
| --- | --- |
| AA5STNDR，点 LNDMRK #2 | 在 (10.15545, 10.10963) 查看黑色实心点和外圈，点选次序中 #2 位于陆面 LNDARE #189 之上。切为基本显示后，同一像素显示陆色。此点 CONVIS=1，未编码名称。 |
| AA5STNDR，点 LNDMRK #24 | 在 (10.13776, 10.11633) 点选，名称为“5”，CATLMK=17、FUNCTN=21、CONVIS=1。该组合选择 BUIREL13，其查找行仅画符号，名称可在属性面板读取。 |
| AA5STNDR，面 LNDMRK #38 | (10.1443, 10.1210) 为 CHBRN 棕色填充，左边界 (10.14162, 10.120795) 为 CHBLK 黑线。边外 (10.1407, 10.120795) 恢复陆色。 |
| AA5OTHER，点 LNDMRK #135 | (10.1729379, 10.107199) 是 CATLMK=17 的普通塔，CONVIS 未编码。固定桌面库的查找记录 31220 把这类塔归为标准类别，使用 TOWERS01 的末次图集定义，实心纹素为 RGB(34,31,31)。标准及其他显示均可见，基本显示时消失。 |
| AA5DBASE，LNDARE #61、#58 | 小岛点 (9.9899484, 10.081876) 使用 LNDARE01 的 7 × 7 图块，日间实心纹素为 RGB(83,89,93)。线中点 (9.99024625, 10.0779179) 有岸线色细线，向南到 (9.99024625, 10.0770) 已在线外。 |
| AA5DBASE，BRIDGE #3 及 COALNE #26 | (9.9309624, 10.1174641) 为可开桥线和洋红双圈，底下是陆面 #21。此桥未编码开闭净空，切换文字不产生数字。图中北侧 (9.931, 约 10.12799) 可另点选岸线 #26。 |

## 航行区域

三组面以下方的水深面作对照。在北朝上视图依次选取符号、边界和外侧，检查下表的符号与位置。切换普通边界及符号化边界时，面内空白处应始终保留底下的水色。边界符号有重复周期，可沿面边移动数个像素比较实际笔迹。[桌面查找表](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml)

| AA5STNDR 记录 | 符号与水深面 | 水色对照点 | 边界控制点 | 外侧控制点 |
| --- | --- | --- | --- | --- |
| FAIRWY #43 | (10.121545, 10.153585)，TRAFIC=3，ORIENT=92，灰色单箭头略偏东南。下方为 DEPARE #188。 | (10.11755, 10.153585) | (10.1137, 10.153585)，普通模式为灰色细虚线，符号化模式为 NAVARE51 | (10.1126, 10.153585) |
| ACHARE #197 | (10.011172, 10.15608)，ACHARE51 锚符号。未编码 RESTRN。下方为 DEPARE #188。 | (10.0120, 10.1584) | (10.00964, 10.15998)，普通模式为 CHMGF 虚线，符号化模式沿边重复锚地图形 | (10.00964, 10.1613) |
| RESARE #161 | (10.131081, 10.069913)，缺少 CATREA 和 RESTRN，使用 RSRDEF51。感叹号圆圈偏在定位点西侧。下方为 DEPARE #62。 | (10.136, 10.070) | (10.1226382, 10.0690183)，普通模式为 CHMGD 虚线，符号化模式为 CTYARE51 | (10.1212, 10.0688) |

另在 (10.019462, 10.041089) 和 (10.051854, 10.041364) 复验 RESARE #85、#86。两者都使用浅洋红色，中心分别显示“ESSA”和“PSSA”。关闭普通海图文字后，两个中心符号仍可见且可点选。原库两个点符号名称都缺少定义，SDK 根据公开附册提供形状和尺度。[ESSA 符号](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=128) · [PSSA 符号](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=202)

条件回归另给出入区、锚泊、捕鱼和其他航行限制的单值与组合输入。编码了多种限制时，检查主符号、附加信息、边界和提升后的优先级。在普通边界下，用带名称的 CATREA=4 自然保护区验证文字组 29 开关，并以另一文字组和缺名称作负对照。三张官方测试图中的 #161 没有名称，这个文字正例采用构造属性。[条件过程历史流程图](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=167) · [规范版本及覆盖边界](s52-sources.md)

## 在 Qt 中重放

在仓库根目录打开第一组地标和第二组航行区域。命令中的数据目录可改为本机准备好的 S-64 §3.1 目录。

```powershell
$build = '.\build\task08final'
$data = (Resolve-Path '.\build\task08\iho-s64').Path
& "$build\Release\run-demo.cmd" --scene landmark2 "$data\Standard\ENC_ROOT"
& "$build\Release\run-demo.cmd" --scene fairway43 "$data\Standard\ENC_ROOT"
```

锚地和限制区的场景名分别为 `anchorage197` 和 `restricted161`。专项测试从官方原图读取数据，实际调用地图控件绘制与点选，固定视口为 800 × 600 逻辑像素。

2026-12-05，在 MSVC Release、Qt 5.15.2 的离屏控件运行 `traffic_reference`，8 个测试数据项及初始化、清理均通过，零跳过。

```powershell
$env:ENC_S64_DISPLAY_DIR = $data
$env:ENC_REQUIRE_REFERENCE_PORTRAYAL = '1'
ctest --test-dir $build -C Release -R '^traffic_reference$' --output-on-failure
```
