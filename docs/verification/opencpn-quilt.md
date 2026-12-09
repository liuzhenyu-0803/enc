# OpenCPN 多图选图与覆盖归属对照

基准使用 OpenCPN 5.14.2 固定提交 `bd6986a0854d89c662a3d3cab011e629337fcb88` 的独立 Win32 构建。采集在 OpenCPN 的 GL 绘制和 Quilt 流程中读取参考图、可见图顺序与控制点归属。两次重放的相机参数、单元和点归属一致。三个固定 NOAA 海图及其版次见样本说明。[原版数值数据](../../tests/data/quilt/opencpn-quilt-reference.json) · [海图样本](../../tests/data/quilt/README.md) · [原版 Quilt](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/quilt.cpp)

## 路线与结果

完整图集和缺少西港图的图集分别独立启动。两条路线均在同一进程内从接缝放大、缩小至沿岸，向北平移、放大，再依次平移回接缝、西港和东港，最后继续放大。SDK 用原版采集的相机尺寸、位置、像素比例与显示比例尺复现每个状态。26 个状态的参考图、可见图幅和粗到细绘制顺序全部一致。每条 SDK 路径的 118 个屏内像素归属全部一致。156 个控制点的投影差处于原版取整的 0.5 像素以内。

| 状态 | OpenCPN 与 SDK 的结果 |
| --- | --- |
| 接缝缩到约 1∶60,000 | 沿岸图成为参考图并独占当前覆盖，东西港图退出。 |
| 从沿岸返回港区接缝，约 1∶20,009 | 恢复西港参考图。这一次合成仍以原先沿岸图的编图比例尺筛选其他单元，西港由参考图特例入选，东侧由沿岸图补绘。 |
| 继续同尺度移入东港 | 西港图仍是参考图，东港图已参与拼接并接管东侧。放大到约 1∶6,000 后才切到东港参考图。 |
| 缺西港图的接缝 | 西侧可由沿岸图补绘，东侧由东港图接管。 |

另在同一真实目录的覆盖摘要上注入人工孔洞，核对沿岸补孔、全空位置和接缝两侧共四个控制点，两端均通过。这个增强用例验证 SDK 的覆盖裁决，使用独立人工预期。当前基准范围是海上 ENC、北向上墨卡托视口、固定三幅图与原版默认矢量缩放设置。画面像素验收另行记录。

## 复跑

在已配置项目依赖的 CMake Release 构建中运行。

```powershell
cmake --build build/task15 --config Release --target compare_quilt_route
ctest --test-dir build/task15 -C Release -R '^quilt_route_reference$' --output-on-failure
```

需要重新生成原版数据时，先按固定版源码准备 Win32 原版构建，再在对应的 MSVC 开发者 PowerShell 运行采集脚本。脚本在临时目录中建立全新配置，完整及缺图目录各运行一次，结束后移除临时数据。调用 `--help` 可查看原版安装与构建路径参数。[原版构建脚本](../../tools/capture_opencpn_reference_build.py) · [采集脚本](../../tools/capture_opencpn_quilt_reference.py) · [SDK 比较程序](../../tools/compare_quilt_route.cpp)
