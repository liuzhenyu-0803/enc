# OpenCPN 的海图覆盖边、编图比例区和 OverZoom

本项对照 Windows 原版 OpenCPN 5.14.2。海图要素取原版 OpenGL 的 `OVERLAY_CHARTS` 帧，宿主提示取同一帧 `OVERLAY_OVER_SHIPS` 和 `OVERLAY_OVER_EMBOSS` 两次读回的差值。测试使用独立便携配置、独立 SENC 缓存、白天配色和墨卡托投影。参考源码固定为 [Release_5.14.2 的提交 bd6986a0](https://github.com/OpenCPN/OpenCPN/tree/bd6986a0854d89c662a3d3cab011e629337fcb88)。

## 海图绘制规则

| 输入 | OpenCPN 5.14.2 实际处理 |
| --- | --- |
| `M_COVR`、`M_CSCL` 面 | 在明线和符号化边界两个查找表中都是 Other、Group 1，指令均为 `CS(DATCVR01)`。运行的条件过程仅返回 `LC(HODATA01)` 加指令终止符。该线型由显示库给出的 HPGL 定义。 |
| 编图比例属性 `CSCALE`、航海用途接边 | `DATCVR01` 源码在注释中描述以局部编图比例、航海用途驱动的额外显示。5.14.2 的有效代码未从这两个输入生成接边直线、倍率文字或阴影图案。 |
| `OVERSC01` 图案 | 显示表确有 `AP(OVERSC01)`，对应制图对象 `$AREAS` 的 `$SCODE=OVERSC01`。遇到普通较小比例尺相邻图幅不会因此自动给覆盖面填充该图案。 |
| 显示类别 | `ObjectRenderCheckCat` 同时检查图面显示类别、元要素开关和自定义类别过滤。原版便携配置默认关闭元要素。`CATCOV` 对覆盖/无覆盖多边形的作用独立于面要素能否绘制。 |

固定源码见 [面要素查找表](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/data/s57data/chartsymbols.xml#L1430-L1447)、[DATCVR01](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52cnsy.cpp#L89-L167)、[图案专用条目](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/data/s57data/chartsymbols.xml#L3559-L3569) 和 [类别过滤](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L10759-L10828)。

## 覆盖边、共享边及私有边的原版实图

所有运行都从 US5BALBA 第 6 版、更新 0 的完整基础单元启动。原始数据含一个 `M_COVR`，不含 `M_CSCL`。原版生成的 SENC 同时记录一条类型 64 的 M_COVR 要素和一条类型 98 的覆盖多边形。它们分别供显示规则和图幅覆盖使用。[SENC 建立要素记录](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/o_senc.cpp#L1692-L1734) · [建立覆盖多边形](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/o_senc.cpp#L3378-L3425)

为使局部比例区能被独立检验，采集器在临时副本里将 RCID 593 的小面由 `M_QUAL` 改为 `M_CSCL`，属性改为 `CSCALE=6000`。第一份保留原拓扑边 1106；这条边还被 RCID 614、381、469、1874 使用。第二份复制相同边坐标到独立空间记录 31000，只让 M_CSCL 引用这份记录，两份的其余要素均保留。两份 SENC 均含一个 M_CSCL。GDAL 读回证实独立边版本的 RCID、CSCALE、边编号和闭合面都与上述设计相符。这里的比例区来自构造对照，真实覆盖边来自原始 NOAA 单元。

| 拍摄对象 | 成对设置 | `OVERLAY_CHARTS` 整帧差异 |
| --- | --- | ---: |
| NOAA 的 M_COVR 东边界 | 自定义显示类别，元要素开启，单独切换 M_COVR | 0 像素 |
| 合成 M_CSCL，共享边 1106 | 自定义显示类别，元要素开启，单独切换 M_CSCL | 0 像素 |
| 合成 M_CSCL，共享边 1106 | 普通 Other，全部正常类别，质量标志关闭，仅切换元要素 | 0 像素 |
| 合成 M_CSCL，独立边 31000 | 自定义显示类别，元要素开启，单独切换 M_CSCL | 682 像素 |
| 同一独立边，普通 Other 模式 | 全部正常类别，质量标志关闭，仅切换元要素 | 363 像素，范围 `[984,546,1136,681)` |

经过两处控制，独立比例区边界确实能在原版显示。同形几何共享空间记录时会参与全图边优先级；原版按优先级扫描线和面边，再把每段边的最高值回填到各引用对象。不能从单个共享边视口的零差异推导出该类一律隐藏。普通 Other 模式的两个全帧均在同一中心 `(-76.5806,39.2121)`、分母 2929.51245 下读回，显示全部普通要素、打开海图文字和灯光说明、关闭独立水深数字与航标名称。局部编图比例尺分母与当前显示分母之比约 2.05，而这两次宿主 OverZoom 都开启，与参考图幅的 12000 分母相符。[边优先级扫描](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/s57chart.cpp#L733-L803) · [线型与条件规则参与优先级计算](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/libs/s52plib/src/s52plib.cpp#L8055-L8150)

海图层的原版整帧参见 [覆盖边类别开启](../../tests/data/portrayal-reference/scale/coverageOn.png)、[独立比例区关闭元要素](../../tests/data/portrayal-reference/scale/privateMetaOff.png) 和 [开启元要素](../../tests/data/portrayal-reference/scale/privateMetaOn.png)。[原版采集清单](../../tests/data/portrayal-reference/scale/scale-reference.json) 记录各进程的相机、颜色通道、参数、输入及像素哈希。清单中 `classFilter` 为 `null` 表示普通 Other，空字符串表示自定义显示模式下关掉全部可选类，类名表示只打开该可选类。基础显示对象仍按原版规则绘制。

## SDK 对照

Qt 和原生 GL 分别重建独立边与共享边两个 S-57 单元，以 Other 模式分别关闭、开启元要素，再比较每张 2122×1203 全帧的 RGB。共享边的两张原版画面与独立边关闭元要素时的原图一致，因此三个场景在清单中共同引用 `privateMetaOff.png`。

闭合空间边 1106 的首尾连接节点是同一个节点。OpenCPN 依照显示优先级、查找表和同组数据原始次序首次建立节点到边、边到节点的连接段；之后其它物标引用同一对连接段。SDK 对连接段采用该首个物标的方向，边内部仍按原空间记录的顺序绘制。线型出现遮盖竞争时，Group 1 的覆盖边让给占用同一空间边的高优先级线型。两条线只有地理坐标相同且空间编号不同时，各自参与绘制。Qt 的符号化线端也沿用上一个完整 HPGL 图案留下的笔宽。[连接段装配](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/s57chart.cpp#L1001-L1165) · [同组源序](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/s57chart.cpp#L4407-L4428)

## 宿主的 OverZoom

分子为当前参考图幅的原生编图比例尺分母。单图模式取当前图幅，拼图模式取 quilt 的参考图幅。分母为当前视口显示比例尺分母。当二者之比严格大于 3.9，英文界面显示 `OverZoom`，等于 3.9 时不显示。MBTiles 有单独的倍率分支。宿主另有隐藏该提示的独立开关。[尺度选择](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/chcanv.cpp#L5808-L5822) · [阈值和位置](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/chcanv.cpp#L12901-L12936) · [GL 绘制阶段](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/gl_chart_canvas.cpp#L4409-L4421)

| NOAA US5BALBA，原生 1:12000 | 实际显示比例尺分母 | 倍率 | 两阶段之间变化的像素 |
| --- | ---: | ---: | ---: |
| 阈值下方 | 3173.4646 | 3.78136 | 0 |
| 阈值上方 | 2929.3530 | 4.09647 | 2268 |

同一台机器两次独立启动都得到上述像素数。画布为 2122×1203 物理像素，窗口 DPI 为 192，活动样式为 MUI_flat。插件向原版查询的主工具栏矩形为 `(4,4,88,732)`，提示的纹理起点为 `(92,0)`。改变的像素范围为 `x=[93,290), y=[11,43)`。截图保留画布左上 600×120。插件测得 Dialog 字体为 Microsoft YaHei UI 9 pt，按原版窗口 DC 的字号选择得到 28 pt 粗体、测量框 401×100。原版再用内存 DC 制作浮雕纹理，最终可见墨迹为 197×32。[字体与浮雕生成](https://github.com/OpenCPN/OpenCPN/blob/bd6986a0854d89c662a3d3cab011e629337fcb88/gui/src/chcanv.cpp#L13147-L13264)

| 浮雕之前 | 浮雕之后 |
| --- | --- |
| ![宿主浮雕绘制前](../../tests/data/portrayal-reference/scale/overzoom-before.png) | ![宿主浮雕绘制后](../../tests/data/portrayal-reference/scale/overzoom-after.png) |

## Qt 灯质文字的一次波动

全套回归期间，Qt 的 `sharedMetaOn` 一次出现 917 个不同像素，范围为 `x=[1757,1857), y=[88,114)`。位置对应 LIGHTS #29 的灯质文字 Fl W 2s。原生 GL 的同一画面通过，随后单独重复 Qt 测试 5 轮，四个场景每轮均为零差异。该次失败只有边界和像素数，无法据此确定是字形栅格化、落点还是混合引起。CTest 现会在这样的失败时把完整实际帧保存到构建目录的 `Testing/Temporary/scale-qt` 或 `scale-native`，继续按零像素差判定。

## 复跑

在装有现成开发工具的 x86 Visual Studio 命令行运行下列命令，传入 Windows 原版应用、对应的源代码及 wxWidgets 3.2.9 的头文件目录。wxWidgets 仅用于与原版进程的诊断插件 ABI 一致。该工具会在临时目录复制运行时、编译只读插件、创建私有海图和配置，在进程退出后清理。

```powershell
python -B tools/capture_opencpn_scale_reference.py --install D:/OpenCPN --source E:/projects/opencpn --wx-include <wxWidgets-3.2.9/include> --output build/scale-reference
```

采集器为这台 192 DPI 机器选取两档视口缩放，实际比例以原版回传值为准。更换显示器后，如两档分母未跨过 3.9 倍阈值，程序会明确报错。生成查图对照所需的私有边单元可调用同一脚本的 `make_scale_cell(base_bytes, True)`，其中 `base_bytes` 来自仓库样本压缩包里的 `ENC_ROOT/US5BALBA/US5BALBA.000`。该派生单元的 SHA-256 为 `6322b1294c376218e4034b3ff3f756e93594096d702cebd323cf8c6ed7c21e7c`。
