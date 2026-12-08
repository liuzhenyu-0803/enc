# 桌面 OpenGL 面图案

在 US5BALBA 第 6 版、第 3 次更新的固定帧上，码头的 CROSSX01 使用 16×16 图集原像素。图案中的棕色和露出的蓝色在物理屏幕上相邻，远看接近均匀填充。右侧疏浚区的 DRGARE01 每个纹理单元有两个独立灰点。[参考相机与帧摘要](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.json)

| 实图探针（左、上、右、下，右下不含） | OpenCPN 和 SDK 的逐像素结果 |
| --- | --- |
| 西侧码头内部 (544, 522, 572, 553) | 868 个像素全部相同，658 个原图棕色、210 个露底水色 |
| 疏浚区 (1280, 290, 1450, 610) | 两帧各有 16 个图案原色灰点，坐标集合完全相同 |
| Ferry Point 附近的 OBSTRN，RCID 328，(692, 543, 851, 608) | 固定帧复验中，包含填充、岸线与点状边界的 10,335 个像素全部相同 |
| 同一 OBSTRN 的纯填充内部 (745, 581, 805, 598) | 1,020 个像素全部相同；早期 Qt 预乘画刷曾有 52 处一级色差 |

原先的桌面绘制把位图按毫米放大并插值，也将矢量点直接绘入视口。固定 OpenCPN 的 AP 则以最近邻采样原始像素，把纹理透明补齐到二次幂，隔行偏移半个纹理宽度。矢量 AP 先按屏幕校准密度生成离屏纹理，无参数 HPGL PD 向右绘一个物理像素。alpha 通道来自当期图集，无 alpha 的原图才用 (2,2,2) 色键。上游面积着色器使用实际帧缓冲纵坐标计算相位。[AP 绘制与纹理构造](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L9786) · [片元着色器](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52shaders.cpp#L310)

相位由单元 CATCOV=1 的完整地理范围、图幅内要素位置和相机计算。OpenCPN 将面积对象墨卡托外包框中心的纬度值兼作图幅局部的东西、南北米坐标。按该公式在这张图上得到设备位置 (−3699, 5655)，DRGARE01 原色点在 (x mod 64, y mod 128) 的四个位置为 (14,74)、(33,94)、(46,10)、(1,30)。[面积对象标位](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57obj.cpp#L348) · [AP 设备位置](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L9840)

Windows 图形会话的 `depth_portrayal_test glAreaPatternTextures` 在真实 OpenGL 颜色附件中覆盖三套配色的 CROSSX01、孔洞、疏浚灰点和污浊海底 FOULAR01 的透明度。黄昏、夜间的原始 CROSSX01 纹理均全透明。Qt 软件后端继续采用其物理图案绘制规则。[绘制代码](../../sdk/qt/gl_area_pattern.cpp) · [回归测试](../../tests/depth_portrayal_test.cpp)

FOULAR01 的半透明纹理还受 Windows 位图和最终颜色混合的取整影响。独立复算先按 wxWidgets 的公式将每通道乘 alpha 并四舍五入，再反算直通道并取整。按上游的直通道透明混合，把 32×32 图集纹理叠在该处已知水色上，可复现内部探针的全部 1,020 个参考像素。桌面 GL 按该顺序上传和混合纹理，实测 52 处一级色差全部消除。[上游纹理构造](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L9786) · [wxWidgets 的 Windows 位图转换](https://github.com/wxWidgets/wxWidgets/blob/v3.2.9/src/msw/dib.cpp#L676)

## 疏浚区边界

US5BALBA 中相邻疏浚区共用空间边。OpenCPN 的虚线从每一对相邻顶点的起点重新计算相位。内部顶点始终按空间边记录的原方向读取，首末连接段则按要素的 ORNT 绘制。桌面 GL 用片元中心到起点的距离除以 3 mm 周期，小数部分小于 0.66 时着色。SDK 将两种方向保存在编译几何中，各个源段按真实起点向 OpenGL 提交，片元着色器由 gl_FragCoord 计算虚线相位。描绘覆盖外缘时只对所属区间补画外半幅；两条途径都沿用相同的孔洞、设备像素比和裁剪。[空间边及连接段](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp#L1047) · [线段提交](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L5231) · [片元阈值](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52shaders.cpp#L263)

在同一固定帧内，仅统计参考水色 DEPMS (151,196,241) 与边线灰 CHGRF (162,179,182) 彼此替换的像素。原有 2,716 个，修正方向和相位后剩 726 个，同级先画面填充与图案、再画边线后剩 1 个。三条共用连接段 RCID 1008、1022、1024 在右侧区域的可读像素分别为 1,284、1,404、1,226，全部与参考相同。RCID 1024 内部段在 (1235,964) 的归一化相位为 0.6600919，旧径向渐变将其舍入为边线灰；片元直接计算后与上游相同，显示水色。这次疏浚区探针针对同级填充与边界。跨优先级的对照见下节。[上游绘制顺序](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp#L1702)

Windows Intel Arc、Release 下，方向回归覆盖三面共边、视口裁剪、覆盖孔洞和 DPR 1、2。固定港图实际疏浚空间段在同一 2122×1203 RGB8 帧缓冲交错绘制，两种方式各预热 10 帧并测 50 帧，每帧等 GPU 完成。当时的原 Qt 虚线中位数/P95 为 0.59/0.90 ms，径向渐变为 0.96/1.51 ms。800×600 三图实窗路线另测得 72 次相机响应中位数/P95 为 2.34/16.99 ms，6 次停靠最慢 67.04 ms，冷启动首张详图 853 ms，峰值工作集 315 MiB。以上计时来自径向渐变实现，未测本次新增的原生 GL 片元路径。[回归测试](../../tests/depth_portrayal_test.cpp) · [三图路线和计时口径](viewport-performance.md)

## 不同优先级的叠放

固定港图使用拼接模式。OpenCPN 先提交全部优先级的面填充，再依次提交面上的边界和符号、线对象、点对象，最后在独立文字通路处理标注。SDK 在 OpenGL 路径沿用该次序，文字避让和最终提交使用相同的候选次序。宿主如传入 3 级叠绘回调，会在低、高优先级两组图元之间执行一次。所有文字都在完整图面上叠加，点选逆序检查实际图元及可见标签。[图元通路](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp#L1693) · [拼接图上补画文字](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/gl_chart_canvas.cpp#L4518)

在相同静态库、图幅和相机下对比原同级交错顺序，整帧与参考图不等的像素从 7,953 降至 7,536。改动影响 563 个像素，其中 419 个恢复完全相同，2 个原本相同的像素每通道最多差一级。图边外侧 x≥1471 的 783,153 个像素在两次绘制中均与参考完全相同。这组数据用于比较调度顺序，正式整帧验收数随其余图示修复更新。[固定帧记录](opencpn-frame.md)

独立 GPU 回归叠放低优先级运河线和高优先级建筑面，以及低优先级点标和高优先级安全等深线。逐像素核对上层墨迹，并检查同一位置的点选首项和 3 级宿主回调的生效位置。该固定帧只有一个可见 ENC 单元，未检验多单元之间的文字互斥，也未比较关闭拼接时在对象内部绘制文字的次序。[回归场景](../../tests/depth_portrayal_test.cpp)
