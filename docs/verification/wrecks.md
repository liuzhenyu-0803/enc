# 08.1 沉船绘制复验

## 四处源记录

经纬度按经度、纬度排列，水深以米计。NOAA 采用 US5BALBA 第 6 版，顺序应用到更新 3。IHO 采用 AA5DBASE 第 1 版、更新 0。用 OGR 的几何相交运算逐一查询 DEPARE 和 DRGARE，四处分别只与表中一个水深面相交。

| 单元、RCID | 实际位置及属性 | 相交水深面 | 安全等深线、安全水深均为 10 米时的图示 |
| --- | --- | --- | --- |
| US5BALBA #352 | 点 (−76.5779364, 39.2159234)，`CATWRK=1`、`WATLEV=3`、`VALSOU=3.1`、`EXPSOU=1`、`QUASOU=6`、`SCAMIN=29999` | #373，1.8–3.6 | 所在水域已浅于设置值。显示带浅水底色的点圈 DANGER01 和沉船的 3.1 米水深。关闭独立测深点后仍能看到、选中该沉船。 |
| AA5DBASE #112 | 点 (9.8542193, 10.0117818)，`CATWRK=2`、`WATLEV=2`，无 `VALSOU` | #111，10–30 | 上露船体 WRECKS01，灰色。原始记录中的水深保持缺失。 |
| AA5DBASE #113 | 点 (9.8469977, 10.0054839)，`WATLEV=3`、`VALSOU=10` | #111，10–30 | 沉船水深和水深面下限同时等于安全线，显示洋红色孤立危险标志 ISODGR01，优先级 8。 |
| AA5DBASE #77 | 面，内部探针 (9.866, 10.013)，`CATWRK=2`、`WATLEV=2`，无 `VALSOU`；外环引用空间边 #90，`MASK=2` | #111，10–30 | 出水部分以 CHBRN 棕色填充，实线边界用 CSTLN。面内可选 #77，南边外的水域不能选到该记录。 |

IHO S-64 第 73 页的基本显示图采用日间、1:60 000、两项水深均为 10 米和符号化边界。图中最南侧水带可以从西向东找到 #113 的洋红圈叉、其东北方 #112 的灰色上露船体、再向东的 #77 棕色面。这里复核沉船图形；整页显示类别和其他对象由后续任务复核。[IHO S-64 3.0(.3)，§3.1.1](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=73)

## 分开改变安全等深线和安全水深

| AA5DBASE #113 的请求安全等深线 | 安全水深 | 期望的实际画面 |
| --- | --- | --- |
| 10 | 10 | ISODGR01；在安全水域中，此沉船达到危险判定阈值。 |
| 5 | 10 | DANGER01，圈内有 DEPVS 浅水色和 10 米数字。单元可选中的等深线仍是 10 米；航海员请求的值已降为 5 米。 |
| 5 | 9 | DANGER02，点圈透明，透出底下水域，保留 10 米数字。此步仅改变安全水深。 |
| 15 | 10 | DANGER01；周边水域下限 10 米已经浅于请求的安全等深线。 |

普通点与孤立危险的临界条件取自 IHO 公开的 4.0.0 历史流程；点圈填色、形状及色名核对正式的 4.0(.3) 符号附册。OpenCPN 5.14.2 桌面表的默认入口名为 WRECKS02，其实现采用 DANGER51/52、安全等深线选取普通点圈，并添加 “Wk” 字样。本项目在这些差异上采用上表的 IHO 流程。完整 4.0(.4) 正式包的逐项一致性仍待核对。[UDWHAZ05](https://docs.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Redline.pdf#page=223) · [WRECKS05 点状分支](https://docs.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Redline.pdf#page=234) · [DANGER01/02 图形](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=101) · [ISODGR01 图形](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=159) · [OpenCPN 实现](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp)

## 实窗验收

2026-12-05 通过 Computer Use 在 Windows Qt Demo 完成实窗验收。关闭普通测深后，港图 #352 仍显示 3.1 米，原位水深区 #373 的属性为 1.8 至 3.6 米。#112 点选为上露沉船且无 VALSOU。#113 的四组设置均得到上表图示，恢复 10 米和 10 米后洋红标志重现。#77 面内首先命中沉船，南侧边界外只命中 #111，属性表显示 10 至 30 米。

## 重跑

从仓库根目录运行，`ENC_S64_DISPLAY_DIR` 指向解压后含 `Base/ENC_ROOT/AA5DBASE.000` 的目录。测试页的 SHA-256 为 `012d08bfc42a3c7e7a2e2032020365bb76eca00501efb9ae2c42975c4c77c743`；仓库自带的 NOAA 交换集位于 `tests/data/updates/US5BALBA.zip`。[参考数据与获取说明](s52-sources.md)

```powershell
$env:ENC_REQUIRE_REFERENCE_PORTRAYAL = '1'
$env:ENC_S64_DISPLAY_DIR = (Resolve-Path 'build/task081/iho-s64').Path
ctest --test-dir build/task081 -C Release -R '^(wreck_reader|wreck_portrayal|wreck_reference|reference_scene)$' --output-on-failure
```

`wreck_reference` 读取真实单元，采集正常 MapView 的画面和点击清单。#352 与仅移除沉船图层的同一画面对照，排除附近测深和等深线的干扰。#77 检查内部、同一条边上三个位置及外侧水域。#113 在同一份已加载单元上改变设置，再恢复原始画面。为单独检验优先级，测试最后在 #113 的位置额外叠加一条优先级 7 的合成岸线，核对升至 8 的危险物在其上方、普通优先级 4 的沉船在其下方。真实交换集保持原样。

原严格检查的 1440 × 1440 视口中，#352 中心命中 `DEPCNT #577、WRECKS #352、SOUNDG #1868、DEPARE #373`；#112 命中 `WRECKS #112、DEPARE #111`。在固定投影下把显示比例尺分母从 200000 改为 200001，#113 的普通符号消失，安全等深线为 10 米时仍能看到并选中孤立危险符号。可选的“在浅水区另显示孤立危险”模式和正式显示库全量验收留待后续核对。
