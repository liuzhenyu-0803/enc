# PC 自动航线规划验收

## 新建小艇航线

从「我的航线」新建，选好起终点后打开「自动规划」。六项模拟值依次为吃水 0.80、水深预留 0.20、单侧距离 2.00、船宽 2.50、水上高度 1.60、净空预留 0.50，单位为米。艇体尺寸参考 [Bénéteau Flyer 650 Open](https://www.beneteau.com/flyer-2004-2016/flyer-650-open)，取最大吃水，船宽取整至 2.50 米。各项余量为软件演示值，不可用于实航。

摘要显示水深要求大于 1.00 米、两侧各 3.25 米。点「参数」可查看必需净高 2.10 米、净宽 6.50 米。无需手填即可生成候选。切换「航线检查」与「自动规划」或收起面板后再打开，修改值和明确填入的零应保留。已保存的航线按原记录恢复。

仅打开「自动规划」摘要时，未检查的原稿不新增检查带。已有检查报告时，风险区间、标记和选中项高亮保持原样。修改船况或检查范围会使原报告失效。

## 一次可复现的试用

启用测试构建后，在仓库根目录运行以下命令。

```powershell
.\build\task15\Release\run-demo.cmd --scene auto-route
```

历史港图 US5BALBA 第 6 版、更新 3，起点为 (-76.58055, 39.21520)，终点为 (-76.57680, 39.21730)，经度在前。历史样例仍填入吃水 2 米、预留 0.5 米、单侧距离 15 米，第二行保留未填。**这些数值仅用于软件复现。** 普通 `--scene simulation` 不指定起终点，新建时采用上面的小艇参数。

1. 观察原航线穿过 Ferry Point，再点「生成航线」。历史样例直接输入坐标，原航程约 399 米。候选绕经南侧，增加 3 个转向点，共 4 段，显示 507 米。默认模拟航速 12 节，预计 1 分 23 秒。地图手点存在像素取整，同一视野下可能显示 508 米。
2. 点「查看全程」，按住「按住看原航线」观察原稿穿过陆地 LNDARE #618，松开后恢复候选。小窗口查看全程时面板临时隐藏，点底栏「查看候选」可回到原方案。改参数、放弃或收起都不会采用未确认的结果。
3. 点「采用航线」更新草稿，可直接保存或回放。试播后点「结束」回到编辑页，按 Ctrl+Z 可恢复原稿。点「航线检查」可查看本次复查结果，恢复原稿后可重新检查。
4. 在原稿上展开参数，把样例吃水改到 9 米，其余不变。9.5 米阈值高于起点水深区 US5BALBA #381 的上限 9.10 米，界面应提示图载水深不足并保留原稿。使用空白场景在无图水域点选两端，应提示覆盖不足。

## 水深范围待核实

1. 在历史图幅 US3MD1AA 上，按截图近似还原起点 (-76.48684, 38.91588)、终点 (-76.28871, 39.00106)，经度在前。吃水 1 米、水深预留 0.2 米、单侧距离 2 米、船宽 5 米、水上高度和净空预留各 10 米。
2. 起点处 DEPARE #1317 为 0.00 至 5.40 米，水深要求大于 1.20 米，检查带每侧 4.5 米。严格 SDK 返回起点 `NoData`。PC 模拟纳入待核实区继续搜索，完整路线仍为 `NoPath`，保留原稿。直连距起点约 768 米首次穿陆。在西经 76.395 度单独核对跨湾水道，桥梁 #790 图载净高 17.60 米小于所需的 20 米，#787 的桥孔位置待核实。
3. 用相同起点和桥前终点 (-76.395, 38.96) 检查。吃水 5.30 米时阈值为 5.50 米，提示起点水深不足。点「检查原航线」核对 #1317。改回 1 米后重新规划，候选应绕陆，标出距起点约 0 至 1.80 海里的待核实区间。点选橙色点线、切换区间、定位、对比原稿并采用，检查列表和回放仍须保留提示。用小艇默认值也应能生成带提示的模拟候选。
4. 用相同起点和短段终点 (-76.48384, 38.91718) 复验，在 (-76.48534, 38.91653) 加途经点。先检查原稿，再生成待核实候选。列表切换到末段，点地图起点应选回首段。放弃候选后，原稿里程及检查结果不变，仍可回放，退出模拟仍保留待核实状态。
5. 合成样本另验上下限等于阈值、仅有下限、倒置、未测、疏浚区、重叠图、浅测点、仅侧带相交、绕行与加权搜索优先级、分段隔离及候选复查时水深变更。

## 限制区和跨湾桥

在历史图幅 US3MD1AA 上，按截图参照物近似还原三个指定点，依次为 (-76.44728, 38.78325)、(-76.45299, 38.74257)、(-76.35540, 39.01814)。经度在前，单位为度。测试输入为吃水 0.2 米、水深预留 0.2 米、单侧距离 1 米。

1. 自动规划定位到第 1 段的指定途经点 1，显示 RESARE #2208、RESTRN=8 和图载说明。检查范围碰到限制区，生成失败时没有改动原稿。可定位、重选或删除，删除后可撤销。
2. 再填船宽 3 米、水上高度 4 米、净空预留 1 米。直接检查原稿，要求净宽和净高均为 5 米。#790 和 #787 分别显示图载净高 17.60 米、55.40 米。两条记录都缺少本算法可确认的唯一桥孔，显示「桥孔位置待核实」。
3. 独立的合成图例核验能确定支撑位置的固定桥。居中穿孔可直连，偏离桥孔时搜索改道，缺少位置、净空不够或压到桥墩时不放行。正式样本不写入特殊通行规则。

## 自动验证

```powershell
cmake --build build/task15 --config Release --parallel 6 --target EncDemo passage_test route_depth_test auto_route_test water_grid_test route_search_test auto_route_ui_test route_check_test route_check_ui_test simulation_ui_test navigation_test
ctest --test-dir build/task15 -C Release --output-on-failure -R '^(passage|route_depth|auto_route|water_grid|route_search|auto_route_ui|route_check|route_check_ui|simulation_ui|navigation)$'
```

| 用例 | 主要覆盖 |
| --- | --- |
| `water_grid` | 详图优先、内环、排除面、缺深与未测、点线面阻塞、亚格小岛、限制、日期线、变更与取消。另将 651 个格子和独立的 GEOS 几何相交结果逐格核对 |
| `route_search` | 精确端点、窗口边界、距离变换、窄道、斜穿格角、折返、短航段合并开关和米制边界、代价上限、待核实水深与侧带净距、搜索及合并取消 |
| `auto_route` | 直连、相距 10 米的指定点、可合并与必须保留的绕岛转向、跨日期线扩窗、绕过覆盖缺口、桥梁和进入限制、无解、发布前图幅失效及复查命中新风险 |
| `passage` | 限制组合与冲突、待核实和作业提示、静态桥孔与桥墩、精度和局部基准、候选复核、真实记录 |
| `route_depth` | 水深范围与缺失资料、直检和搜索一致性、指定点与侧带、绕行复查、真实 US3MD1AA #1317 |
| `auto_route_ui` | 真实窗口点选、短航段合并阈值修改与候选失效、历史样例、限制面高亮、受阻点定位与编辑、两条桥梁详情、无图、取消、回退、采用、对比、航线取景、复算、目录重载、回放、撤销和窄窗 |
| `navigation`、`simulation_ui`、`route_check`、`route_check_ui` | 原手动流程、球面回放和矢量检查回归 |

如需留存真实画面，可在执行 `auto_route_ui` 前将 `ENC_AUTO_ROUTE_SCREENSHOTS` 设为已有截图目录。常规测试不生成这些文件。设计与适用范围见[技术方案](../design/auto-route.md)。

## 实测记录

2026 年 12 月 18 日，Windows x64 Release、Qt 5.15.2，PC 模拟待核实候选版。下列 20 项回归通过。近岸起点与桥前终点按精确坐标复现，截图船况的候选增加 3 个自动转向点，长约 13,694 米，前约 3,340 米保留水深待核实记录。小艇默认参数也可生成候选。原跨湾终点继续搜索后返回无解。补充同一区域的多段点选验证后，在 100%、150% 和 200% 缩放下分别运行 `uncertainDraftReplay`、`depthRange`，均通过。

2026 年 12 月 18 日，水深区间版 Windows x64 Release、Qt 5.15.2。下列 20 项回归同轮通过。一次整轮测试中，`route_drag_ui` 的单指移动与 `route_point_menu_ui` 的单指点选未通过。两项原样单跑及整组重跑均通过，没有放宽断言，首次失败的成因未确认。另以 `QT_SCALE_FACTOR=1.5` 和 `2` 复测，每档 6 项界面测试均通过。

```powershell
$env:ENC_TEST_CELL_DIRECTORY = 'C:\ProgramData\opencpn\SENC'
ctest --test-dir build/pc-depth -C Release --output-on-failure -R '^(passage|auto_route(_ui)?|water_grid|route_.*|simulation_ui|navigation|day_chart|catalog_index|update_chain|depth_reader|nav_reader|coverage)$'
```

2026 年 12 月 18 日，Windows x64 Release、Qt 5.15.2，启用本机 34 单元目录的集成用例。以下 19 项测试全部通过，含两处桥梁的真实窗口详情、限制区定位及源图形、重选、删除和撤销。限制区和两座桥的判断来自历史数据，仅作软件复现。

```powershell
$env:ENC_TEST_CELL_DIRECTORY = 'C:\ProgramData\opencpn\SENC'
ctest --test-dir build/pc-passage -C Release --output-on-failure -R '^(passage|auto_route(_ui)?|water_grid|route_.*|simulation_ui|navigation|day_chart|catalog_index|update_chain|depth_reader|nav_reader|coverage)$'
```

2026 年 12 月 17 日，Windows x64 Release、Qt 5.15.2。Ferry Point 样例直连出现 6 项记录，候选全程复查读取 1 幅有效图，命中 0 项。结果仅涵盖这份历史样本和已实现的检查规则。

首轮 `simulation_ui` 等待两幅港图同时可见时发生一次超时。原测试单独连续运行 3 次通过，未修改断言、测试参数或系统设置。随后整组 29 项同轮通过，耗时 86.31 秒。另以 `QT_SCALE_FACTOR=1.5` 复测 `simulation_ui`、`route_check_ui` 和 `auto_route_ui`，3 项通过。

```powershell
ctest --test-dir build/task15 -C Release --output-on-failure -R '^(navigation|simulation_ui|route_check|route_check_ui|route_search|water_grid|auto_route|auto_route_ui|native_main_window|viewport_ui|update_ui|chart_quilt|coverage|day_chart|update_chain|catalog_index|chart_cache|viewport_edge|viewport_residency|viewport_transition|depth_reader|depth_ui|nav_reader|nav_ui|reference_scene|native_scene|wreck_reader|obstruction_reader|feature_visibility)$' --timeout 90
```
