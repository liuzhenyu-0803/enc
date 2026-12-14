# 任务 05 日间等深线与测深值核对

## 深度设置与绘制规则

生产端直接调用固定版 DEPARE01、DEPCNT02、SNDFRM02。PC Demo 普通窗口的安全等深线、安全水深、浅水等深线和深水等深线初值依次为 8、8、2、15 米。用户可调节这些值及水色档数。两限皆缺的 DEPARE 在普通面和符号化面分别命中 RCID 32076 / 32415，填色为 DEPIT。UNSARE 仍按自己的查找表绘制。独立 x86 wx 运行采集了 97 对指令和显示类别，其中 6 组缺少 DRVAL2，原版此时读取未初始化的上限。SDK 取浅限加 0.01 米，所列 6 组与该发布环境的观测相符。[深度规则参考输入输出](../../tests/data/portrayal-reference/depth-conditions.tsv) · [采集脚本](../../tools/capture_opencpn_depth_conditions.py)


固定版原函数还生成了 234 组可重复的海员参数对照，包含四档与两档水色、阈值倒序、三种单位、干出高度、舍入和测量质量，逐条比较返回的完整指令。在 x86 MSVC 环境运行同一采集脚本，加上 --mariner-settings 即生成该表。[海员参数参考输入输出](../../tests/data/portrayal-reference/depth-mariner-settings.tsv)

| 设置或数据 | 日间画面的预期行为 |
| --- | --- |
| 安全等深线 | 在每个参与绘制的单元中，从有几何和 `VALDCO` 的 `DEPCNT` 选取等于请求值的档位，缺少时取下一档更深、且不超过当前深水阈值的线。侧栏列出各单元的实际值，提示取深一档或“无足够深的线”。找不到候选时，原版 DEPCNT02 仍会强调精确等于请求值的深度线。 |
| 等深线线型 | 普通线使用 DEPCN，安全线使用较粗的 DEPSC。`DEPCNT02` 读取要素的 `QUAPOS`，值 2 至 9 使用虚线，值 1 或 10 返回空指令。SENC 只给点补入空间定位质量。普通线沿用源 `SCAMIN`，未编码时默认 100000002。安全线进入基本类别，`DEPCNT02` 写入 100000001；比例尺分母超过该值时隐藏。 |
| 水深面与线状水深区 | `DEPARE` 面按 `DRVAL1`、`DRVAL2` 和当前海员参数着色。四档水色使用浅水、安全、深水三条分界，两档水色只用安全等深线。线状 `DEPARE` 另按深度区间判断是否强调。侧栏的数值只代表 `DEPCNT` 的实际档位，线状水深区不会增加一个档位。 |
| 安全水深 | 与安全等深线分别设置。打开“显示测深值”时，原版 SNDFRM02 将水深和安全水深换成标注单位后，对正水深加该单位的 0.01，对零和负值减 0.01，再比较安全水深。修正后不超过阈值用 SNDG2，超过用 SNDG1。点选显示原始测深。缩小到显示比例尺分母超过 `SCAMIN` 时隐藏该组测深点。 |
| 测深标注单位 | 侧栏可选英尺、米和英寻。四个深度阈值始终以米输入。普通 SOUNDG、沉船和碍航物数字都执行同一 SNDFRM02。选择英尺时，原函数在较浅水域使用专门的整数码位和取整分支。 |
| 米制测深标注 | 绝对值小于 31 米时保留到十分位，非零十分位放在右下方；从 31 米起显示整数部分。负值表示干出高度，增加下划线。扫测（`TECSOU=6`）加托形标记；低可靠度（`QUASOU=3/4/5/8/9`、`STATUS=18` 或空间节点 `QUAPOS=2…9`）加圆圈。 |

固定显示表中，等深线的绘制优先级为 5，线状水深区为 3。两者进入基本显示后仍沿用原优先级。初始查找行属于基本类别或 Group 1 时，原版跳过常规 SCAMIN；仅在条件过程执行后升级为基本类别的沉船和岩礁仍受源 SCAMIN 限制。[规则建链](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp#L4341) · [类别与比例尺](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L10840) · [安全线重设比例尺](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp#L843)

普通测深由原版 SNDFRM02 选择数字和修饰符，Qt 与原生 GL 用同一设备字体、码位与 SENC 标位。沉船上的 VALSOU 数字则按 WRECKS02 指定的 SY 图形绘制。单幅绘制时，归属于当前图幅的普通测深字形可以伸出覆盖外缘。多幅原生拼图按每个测点的原始标位决定归属，整组数字和修饰符可以跨越内部接缝，仍受所有参与单元的有效覆盖并集约束。[接缝复验](../verification/native-gl-overlay.md#多幅接缝上的符号和文字)

巴尔的摩港开启普通测深的独立原图为 2122 × 1203 像素，两条 GL 路径复绘的 2,552,766 个 RGB 像素全部相同。[原版整图](../../tests/data/portrayal-reference/us5balba-352-soundings-opencpn-gl.png) · [采集设置](../../tests/data/portrayal-reference/us5balba-352-soundings-opencpn-gl.json)

安全等深线的 30 米默认值、向深一档选线以及测深点按另一阈值强调，见 IHO S-52 6.1(.1) §3.2.2 和 IMO MSC.232(82) §§5.8–5.9。合规的 S-57 ENC 以米编码深度，测深值以测深基准面为参照。SDK 的通用安全等深线和安全水深初值均为 30 米，PC Demo 启动时传入自己的设置。[IHO S-52 §3.2.2](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20Edition%206.1.1%20-%20June%202015.pdf#page=40) · [IMO MSC.232(82)](https://wwwcdn.imo.org/localresources/en/KnowledgeCentre/IndexofIMOResolutions/MSCResolutions/MSC.232%2882%29.pdf#page=6) · [IHO S-57 附录 B.1 附件 A §§2.1.3–2.1.4、5.3](https://iho.int/uploads/user/pubs/standards/s-57/S-57%20Appendix%20B.1%20Annex%20A_Ed%204.4.0_FINAL.pdf)

日间软件对照沿用 OpenCPN `Release_5.14.2`。线型、数字码位与修饰标记参考 DEPCNT02、SOUNDG02 及其单点 SNDFRM 逻辑。DAY_BRIGHT 中 DEPSC 为 (82, 90, 92)，DEPCN 与 SNDG1 均为 (125, 137, 140)，SNDG2 为 (7, 7, 7)。SDK 自绘数字和标记，当前验证覆盖条件选择、码位和桌面像素。正式显示库全量图形、物理尺寸及 S-64 参考画面对照留给任务 08。[OpenCPN 条件规则](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp) · [OpenCPN 图示与色表](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml)

## 真实交换集的独立控制值

用 GDAL 对基础文件应用同目录连续更新，逐一统计 `DEPCNT` 对象的 `VALDCO` 和 `SOUNDG` 多点几何的各个 Z 值。下表的组数是源测深要素数，点数是这些要素中三维测点的总数。三个原始交换集的来源、版本及指纹见[港区样本说明](../../tests/data/quilt/README.md)和[西幅更新样本说明](../../tests/data/updates/README.md)。

| 单元（版次 / 更新） | 等深线档位，米（各档对象数） | 测深组 / 点 | 原始测深范围，米 | 请求 10 米时 |
| --- | --- | ---: | ---: | --- |
| US5BALBA 西幅（6 / 3） | 0 (26)、1.8 (36)、3.6 (22)、5.4 (15)、9.1 (7)、15.2 (2) | 16 / 187 | 0.3–16.2 | 15.2 米 |
| US5BALBB 东幅（15 / 12） | 0 (46)、1.8 (55)、3.6 (41)、5.4 (27)、9.1 (11)、15.2 (5) | 50 / 1347 | 0.1–17.5 | 15.2 米 |
| US3MD1AA 沿岸（1 / 0） | 0 (5)、5.4 (31)、9.1 (15)、10.9 (8) | 17 / 703 | 0.1–41.4 | 10.9 米 |

请求 9.1 米时三幅图都能精确命中。请求 30 米时三图均无足够深的 `DEPCNT`。沿岸图有超过 30 米的测点，单个测点不能提供等深线几何。任务清单中只有 5、20 米线、请求 10 米的场景使用构造数据覆盖。

| 单元与源 RCID | 经度，纬度（度） | 原始数据与核对项 |
| --- | --- | --- |
| 西幅，DEPCNT 572 | −76.5757471，39.2224300 | 15.2 米线上的顶点。请求 10 米和 15.2 米时都强调此线。 |
| 东幅，DEPCNT 820 | −76.5293688，39.2170705 | 15.2 米线上的顶点。 |
| 沿岸，DEPCNT 1324 | −76.2359791，39.2672698 | 10.9 米线上的顶点。 |
| 西幅，DEPCNT 480 | −76.5906125，39.1832762 | 1.8 米，空间边 409 的 QUAPOS=4，原版 SENC 的线对象没有这个属性，绘制连续实线。 |
| 西幅，SOUNDG 1854 / 1859 | −76.5867314，39.2139294 / −76.5767598，39.2220070 | 1.2 米和 15.9 米。安全水深为 10 米时，前一测点使用深色，后一测点使用灰色。 |
| 西幅，SOUNDG 1877 | −76.5756212，39.2238216 | 10.0 米。按 SNDFRM02 的 0.01 米修正，安全水深 10.0 米时仍为灰色，调到 10.1 米时转深；整数 10 不带十分位。 |
| 沿岸，SOUNDG 2235 | −76.3998770，38.8407450 | 39.3 米，按整数码位显示 39，阈值判断使用修正后的 39.31 米。 |

两张港图的测深点 `SCAMIN` 均为 17999，沿岸图为 259999。人工检查港图测深值时，将比例尺放大到约 1:12000。三图测深要素及其引用的孤立节点均未触发扫测、低可靠度或干出标记。

另用本机既有基础文件核对修饰属性。以下数据按更新 0 读取，两项低可靠度条件均使用圆圈，扫测使用托形标记。负测深的绘制通过构造场景验证。

| 基础文件（版次） | SOUNDG RCID | 经度，纬度（度） | 深度及源属性 |
| --- | ---: | --- | --- |
| US2EC02M（47） | 1926 | −77.5905699，33.9513279 | 18.2 米，TECSOU=6 |
| US2EC01M（31） | 7468 | −75.3020040，24.2110540 | 7.3 米，QUASOU=9 |
| US1GC09M（74） | 5070 | −96.9261152，20.9182982 | 8.2 米，STATUS=18 |

## 重放

在配置了 GDAL 的 PowerShell 中，从仓库根目录执行以下命令。将 `$build` 设为启用了测试的构建目录。第一条查询按线值统计对象，第二条将西幅的 187 个测点拆开后核对 10 米边界点，第三条核对低精度空间边。[GDAL S-57 驱动选项](https://gdal.org/en/stable/drivers/vector/s57.html)

```powershell
$build = 'build/task05'
$west = Join-Path $build 'fixtures/ENC_ROOT/US5BALBA/US5BALBA.000'
ogrinfo -ro -q -oo UPDATES=APPLY $west -dialect SQLite -sql 'SELECT VALDCO, COUNT(*) AS total FROM DEPCNT GROUP BY VALDCO ORDER BY VALDCO'
ogrinfo -ro -q -oo UPDATES=APPLY -oo SPLIT_MULTIPOINT=ON -oo ADD_SOUNDG_DEPTH=ON $west SOUNDG -where 'RCID=1877 AND DEPTH=10' -spat -76.57563 39.22381 -76.57561 39.22383
ogrinfo -ro -q -oo UPDATES=APPLY -oo RETURN_PRIMITIVES=ON $west Edge -where 'RCID=409'
ctest --test-dir $build -C Release -R depth --output-on-failure
```

Qt 控件操作与接边检查见[桌面 Demo 验收步骤](../../README.md)。共享空间边的两侧深度仍可查询。画面仅对原图编码的 DEPCNT 和线状 DEPARE 执行安全线选择。
