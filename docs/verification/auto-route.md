# PC 自动航线规划验收

## 一次可复现的试用

启用测试构建后，在仓库根目录运行以下命令。

```powershell
.\build\task15\Release\run-demo.cmd --scene auto-route
```

历史港图 US5BALBA 第 6 版、更新 3，起点为 (-76.58055, 39.21520)，终点为 (-76.57680, 39.21730)，经度在前。样例填入吃水 2 米、预留 0.5 米、单侧距离 15 米。**这些数值仅用于软件复现，不是船舶参数建议。** 普通 `--scene simulation` 不预设起终点和船况。

1. 观察原航线穿过 Ferry Point，再点「生成候选航线」。历史样例直接输入坐标，原航程显示 399 米。候选绕经南侧，增加 3 个转向点，共 4 段，显示 507 米。默认模拟航速 12 节，预计 1 分 23 秒。地图手点存在像素取整，同一视野下可能显示 508 米。
2. 点「查看全程」，按住「按住看原航线」观察原稿穿过陆地 LNDARE #618，松开后恢复候选。改参数、放弃或收起都不会采用未确认的结果。
3. 点「采用航线」更新草稿，再点「完成规划」可保存或回放。点「结束模拟」回到完成页，点「编辑航线」后再「撤销」可恢复原稿。通过「检查航线」可单独查看原稿的记录。
4. 在原稿上把样例吃水改到 6 米，其余不变。新的 6.5 米阈值超过起点处水深区下限，界面应说明受阻并保留原稿。使用空白场景在无图水域点选两端，应提示覆盖不足。

## 自动验证

```powershell
cmake --build build/task15 --config Release --parallel 6 --target EncDemo auto_route_test water_grid_test route_search_test auto_route_ui_test route_check_test route_check_ui_test simulation_ui_test navigation_test
ctest --test-dir build/task15 -C Release --output-on-failure -R '^(auto_route|water_grid|route_search|auto_route_ui|route_check|route_check_ui|simulation_ui|navigation)$'
```

| 用例 | 主要覆盖 |
| --- | --- |
| `water_grid` | 详图优先、内环、排除面、缺深与未测、点线面阻塞、亚格小岛、限制、日期线、变更与取消。另将 651 个格子和独立的 GEOS 几何相交结果逐格核对 |
| `route_search` | 精确端点、窗口边界、距离变换、窄道、斜穿格角、折返、抽稀、搜索取消和上限 |
| `auto_route` | 直连、保留途经点、跨日期线扩窗、绕过覆盖缺口、桥梁和进入限制、无解、发布前图幅失效及复查命中新风险 |
| `auto_route_ui` | 真实窗口点选、历史样例、无图、起点受阻、取消、回退、采用、对比、航线取景、复算、目录重载、回放、撤销和窄窗 |
| `navigation`、`simulation_ui`、`route_check`、`route_check_ui` | 原手动流程、球面回放和矢量检查回归 |

如需留存真实画面，可在执行 `auto_route_ui` 前将 `ENC_AUTO_ROUTE_SCREENSHOTS` 设为已有截图目录。常规测试不生成这些文件。设计与适用范围见[技术方案](../design/auto-route.md)。

## 实测记录

2026 年 12 月 17 日，Windows x64 Release、Qt 5.15.2。Ferry Point 样例直连出现 6 项记录，候选全程复查读取 1 幅有效图，命中 0 项。结果仅涵盖这份历史样本和已实现的检查规则。

首轮 `simulation_ui` 等待两幅港图同时可见时发生一次超时。原测试单独连续运行 3 次通过，未修改断言、测试参数或系统设置。随后整组 29 项同轮通过，耗时 86.31 秒。另以 `QT_SCALE_FACTOR=1.5` 复测 `simulation_ui`、`route_check_ui` 和 `auto_route_ui`，3 项通过。

```powershell
ctest --test-dir build/task15 -C Release --output-on-failure -R '^(navigation|simulation_ui|route_check|route_check_ui|route_search|water_grid|auto_route|auto_route_ui|native_main_window|viewport_ui|update_ui|chart_quilt|coverage|day_chart|update_chain|catalog_index|chart_cache|viewport_edge|viewport_residency|viewport_transition|depth_reader|depth_ui|nav_reader|nav_ui|reference_scene|native_scene|wreck_reader|obstruction_reader|feature_visibility)$' --timeout 90
```
