# S-64 陆标局部整图对照

IHO S-64 3.0(.3) 的 `Other/ENC_ROOT/AA5OTHER.000` 第 1 版、更新 0，在陆标组内提供 15 个不同 `CATLMK` 的点状 `LNDMRK`，视口东侧还与面状陆标 RCID 149 相交。原生 GL 和 Qt GL 各自从该 S-57 单元生成一幅完整画面，与发布版 OpenCPN 5.14.2 的对照结果均为 **0 / 2,552,766 像素差异**。本场景选择的是 §3.1.3 单元的陆标局部。[原版整图](../../tests/data/portrayal-reference/aa5other-landmarks-opencpn-gl.png) · [采集参数与散列](../../tests/data/portrayal-reference/aa5other-landmarks-opencpn-gl.json) · [S-64 输入资料](s52-sources.md)

| 图中位置 | 实际点状陆标，从西往东 |
| --- | --- |
| 北排 | 碟形天线、旗杆、火炬塔、桅杆、风向袋（RCID 140、139、158、159、160） |
| 中排 | 纪念碑、柱、方尖碑、雕像、圆顶（138、137、161、162、163） |
| 南排 | 雷达扫描天线、塔、风车、风力发动机、尖塔（136、135、164、165、166） |

逐项确认时，用原生复放工具在相同相机下再绘一次，传入 `--native --omit-class LNDMRK`。剔除该类后，整帧只剩 RGB `(200, 184, 122)` 陆地底色。加回该类共有 20,587 个像素改变，15 个点状陆标各自的局部都产生了可见笔迹。不同属性在简化点表中可能选到同一图示。

## 复现

相机为北纬 10.1111°、东经 10.1770°，原版实测比例尺约 1:8798。使用白昼色表、简化点、符号化面界和 Other 显示类别。两份隔离的原版程序目录和配置独立启动，采集相机与 `OVERLAY_CHARTS` RGB。两次原图及 SDK 两条路径的 RGB SHA-256 均为 `bcc1bd674dc7a088f1ec05fa01d0bd5eee1e180b98a5e0b929361f03ba9dc874`。环境使用 Intel Arc OpenGL `4.6.0 - Build 32.0.101.8132`，2122 × 1203 物理像素，192 DPI，RGB10_A2，MSAA 关闭。[原版采集器](../../tools/capture_opencpn_reference.py) · [SDK 复放器](../../tools/render_chart_frame.cpp)

已配置本地 S-64 交换集和 `ENC_TEST_OPENCPN_PIXELS=ON` 的构建可直接运行原生门禁。

```powershell
ctest --test-dir build/task15 -C Release -R '^opencpn_s64_landmarks_native$' --output-on-failure
```
