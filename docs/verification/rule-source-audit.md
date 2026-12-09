# 海上 ENC 物标与 OpenCPN 源码的逐类核对

基准为 OpenCPN 5.14.2 的提交 `bd6986a0854d89c662a3d3cab011e629337fcb88`。核对 171 类、1764 条候选记录。原版解释器和三个绘制循环共执行 5,297 组指令输入，各组依次比较解析结果、对象绘制、面填充、文字绘制，按顺序保留每一条指令和参数。

[逐条查看 RCID、匹配条件、源指令、测试组数和例外原因](rule-source-audit.csv)。

五表数字为候选记录数。对合法属性能选中的行，另核对运行时 RCID、显示优先级、显示类别及完整源指令。条件过程同时覆盖已记录的原函数输出、空返回和非空替换链。其输入属性和显示开关另由各过程的回归测试验证。

| 物标 | 简化点 | 纸图点 | 线 | 普通面界 | 符号面界 | 条件过程 |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| ACHARE | 1 | 1 | 0 | 2 | 2 | RESARE01, RESTRN01 |
| ACHBRT | 1 | 1 | 0 | 1 | 1 | — |
| ADMARE | 0 | 0 | 0 | 1 | 1 | — |
| AIRARE | 1 | 1 | 0 | 2 | 2 | — |
| ARCSLN | 0 | 0 | 0 | 1 | 1 | — |
| ASLXIS | 0 | 0 | 1 | 0 | 0 | — |
| BCNCAR | 5 | 14 | 0 | 0 | 0 | — |
| BCNISD | 1 | 8 | 0 | 0 | 0 | — |
| BCNLAT | 33 | 37 | 0 | 0 | 0 | — |
| BCNSAW | 7 | 8 | 0 | 0 | 0 | — |
| BCNSPP | 11 | 43 | 0 | 0 | 0 | — |
| BERTHS | 1 | 1 | 1 | 1 | 1 | — |
| BOYCAR | 5 | 37 | 0 | 0 | 0 | — |
| BOYINB | 1 | 3 | 0 | 0 | 0 | — |
| BOYISD | 1 | 15 | 0 | 0 | 0 | — |
| BOYLAT | 17 | 54 | 0 | 0 | 0 | — |
| BOYSAW | 1 | 13 | 0 | 0 | 0 | — |
| BOYSPP | 18 | 57 | 0 | 0 | 0 | — |
| BRIDGE | 1 | 1 | 7 | 7 | 7 | — |
| BUAARE | 1 | 1 | 0 | 1 | 1 | — |
| BUISGL | 24 | 24 | 0 | 4 | 4 | — |
| CANALS | 0 | 0 | 1 | 2 | 2 | — |
| CAUSWY | 0 | 0 | 2 | 2 | 2 | — |
| CBLARE | 0 | 0 | 0 | 1 | 1 | RESTRN01 |
| CBLOHD | 0 | 0 | 9 | 0 | 0 | — |
| CBLSUB | 0 | 0 | 2 | 0 | 0 | — |
| CGUSTA | 1 | 1 | 0 | 0 | 0 | — |
| CHKPNT | 1 | 1 | 0 | 1 | 1 | — |
| COALNE | 0 | 0 | 5 | 0 | 0 | QUAPOS01 |
| CONVYR | 0 | 0 | 9 | 3 | 3 | — |
| CONZNE | 0 | 0 | 0 | 1 | 1 | — |
| COSARE | 0 | 0 | 0 | 1 | 1 | — |
| CRANES | 1 | 1 | 0 | 2 | 2 | — |
| CTNARE | 1 | 1 | 0 | 1 | 1 | — |
| CTRPNT | 1 | 1 | 0 | 0 | 0 | — |
| CTSARE | 1 | 1 | 0 | 1 | 1 | — |
| CURENT | 3 | 3 | 0 | 0 | 0 | — |
| CUSZNE | 0 | 0 | 0 | 1 | 1 | — |
| DAMCON | 2 | 2 | 2 | 2 | 2 | — |
| DAYMAR | 6 | 150 | 0 | 0 | 0 | TOPMAR01 |
| DEPARE | 0 | 0 | 1 | 2 | 2 | DEPARE01, DEPCNT02 |
| DEPCNT | 0 | 0 | 1 | 0 | 0 | DEPCNT02 |
| DISMAR | 2 | 2 | 0 | 0 | 0 | — |
| DMPGRD | 1 | 1 | 0 | 2 | 2 | RESTRN01 |
| DOCARE | 0 | 0 | 0 | 2 | 2 | — |
| DRGARE | 0 | 0 | 0 | 1 | 1 | DEPARE01 |
| DRYDOC | 0 | 0 | 0 | 1 | 1 | — |
| DWRTCL | 0 | 0 | 13 | 0 | 0 | — |
| DWRTPT | 0 | 0 | 0 | 5 | 5 | RESTRN01 |
| DYKCON | 0 | 0 | 2 | 1 | 1 | — |
| EXEZNE | 0 | 0 | 0 | 1 | 1 | — |
| FAIRWY | 0 | 0 | 0 | 5 | 5 | RESTRN01 |
| FERYRT | 0 | 0 | 3 | 2 | 2 | — |
| FLODOC | 0 | 0 | 1 | 1 | 1 | — |
| FNCLNE | 0 | 0 | 2 | 0 | 0 | — |
| FOGSIG | 1 | 1 | 0 | 0 | 0 | — |
| FORSTC | 2 | 2 | 1 | 2 | 2 | — |
| FRPARE | 0 | 0 | 0 | 1 | 1 | — |
| FSHFAC | 5 | 5 | 2 | 5 | 5 | — |
| FSHGRD | 0 | 0 | 0 | 1 | 1 | — |
| FSHZNE | 0 | 0 | 0 | 1 | 1 | — |
| GATCON | 4 | 4 | 5 | 1 | 1 | — |
| GRIDRN | 1 | 1 | 0 | 1 | 1 | — |
| HRBARE | 0 | 0 | 0 | 1 | 1 | — |
| HRBFAC | 4 | 4 | 0 | 4 | 4 | — |
| HULKES | 1 | 1 | 0 | 1 | 1 | — |
| ICEARE | 0 | 0 | 0 | 1 | 1 | — |
| ICNARE | 1 | 1 | 0 | 1 | 1 | RESTRN01 |
| ISTZNE | 0 | 0 | 0 | 1 | 1 | RESTRN01 |
| LAKARE | 0 | 0 | 0 | 1 | 1 | — |
| LAKSHR | 0 | 0 | 1 | 0 | 0 | — |
| LIGHTS | 1 | 1 | 0 | 0 | 0 | LIGHTS05 |
| LITFLT | 1 | 3 | 0 | 0 | 0 | — |
| LITVES | 1 | 3 | 0 | 0 | 0 | — |
| LNDARE | 1 | 1 | 1 | 1 | 1 | QUAPOS01 |
| LNDELV | 1 | 1 | 1 | 0 | 0 | — |
| LNDMRK | 38 | 79 | 2 | 4 | 4 | — |
| LNDRGN | 1 | 1 | 0 | 3 | 3 | — |
| LOCMAG | 1 | 1 | 1 | 1 | 1 | — |
| LOGPON | 1 | 1 | 0 | 1 | 1 | — |
| LOKBSN | 0 | 0 | 0 | 1 | 1 | — |
| MAGVAR | 1 | 1 | 1 | 1 | 1 | — |
| MARCUL | 1 | 1 | 1 | 1 | 1 | RESTRN01 |
| MIPARE | 1 | 1 | 0 | 1 | 1 | RESTRN01 |
| MORFAC | 6 | 8 | 3 | 1 | 1 | — |
| M_ACCY | 0 | 0 | 0 | 1 | 1 | — |
| M_COVR | 0 | 0 | 0 | 1 | 1 | DATCVR01 |
| M_CSCL | 0 | 0 | 0 | 1 | 1 | DATCVR01 |
| M_HOPA | 0 | 0 | 0 | 1 | 1 | — |
| M_NPUB | 0 | 0 | 0 | 1 | 1 | — |
| M_NSYS | 0 | 0 | 0 | 4 | 4 | — |
| M_PROD | 0 | 0 | 0 | 0 | 1 | — |
| M_QUAL | 0 | 0 | 0 | 7 | 7 | — |
| M_SDAT | 0 | 0 | 0 | 1 | 1 | — |
| M_SREL | 0 | 0 | 0 | 1 | 1 | — |
| M_VDAT | 0 | 0 | 0 | 1 | 1 | — |
| NAVLNE | 0 | 0 | 3 | 0 | 0 | — |
| NEWOBJ | 2 | 2 | 2 | 2 | 2 | SYMINS01 |
| OBSTRN | 10 | 10 | 5 | 8 | 8 | OBSTRN04 |
| OFSPLF | 1 | 1 | 0 | 1 | 1 | — |
| OILBAR | 0 | 0 | 1 | 0 | 0 | — |
| OSPARE | 0 | 0 | 0 | 1 | 1 | RESTRN01 |
| PILBOP | 1 | 1 | 0 | 1 | 1 | — |
| PILPNT | 1 | 1 | 0 | 0 | 0 | — |
| PIPARE | 1 | 1 | 0 | 4 | 4 | RESTRN01 |
| PIPOHD | 0 | 0 | 3 | 0 | 0 | — |
| PIPSOL | 1 | 1 | 6 | 0 | 0 | — |
| PONTON | 0 | 0 | 1 | 1 | 1 | — |
| PRCARE | 1 | 1 | 0 | 1 | 1 | RESTRN01 |
| PRDARE | 14 | 14 | 0 | 9 | 9 | — |
| PYLONS | 1 | 1 | 0 | 1 | 1 | — |
| RADLNE | 0 | 0 | 1 | 0 | 0 | — |
| RADRFL | 1 | 1 | 0 | 0 | 0 | — |
| RADRNG | 0 | 0 | 0 | 1 | 1 | — |
| RADSTA | 2 | 2 | 0 | 0 | 0 | — |
| RAILWY | 0 | 0 | 1 | 0 | 0 | — |
| RAPIDS | 1 | 1 | 1 | 1 | 1 | — |
| RCRTCL | 0 | 0 | 13 | 0 | 0 | — |
| RCTLPT | 2 | 2 | 0 | 2 | 2 | — |
| RDOCAL | 5 | 5 | 5 | 0 | 0 | — |
| RDOSTA | 2 | 2 | 0 | 0 | 0 | — |
| RECTRC | 0 | 0 | 13 | 13 | 13 | — |
| RESARE | 0 | 0 | 0 | 4 | 3 | RESARE02 |
| RETRFL | 1 | 1 | 0 | 0 | 0 | — |
| RIVERS | 0 | 0 | 1 | 1 | 1 | — |
| ROADWY | 1 | 1 | 1 | 1 | 1 | — |
| RSCSTA | 1 | 1 | 0 | 0 | 0 | — |
| RTPBCN | 1 | 1 | 0 | 0 | 0 | — |
| RUNWAY | 1 | 1 | 1 | 2 | 2 | — |
| SBDARE | 1 | 1 | 1 | 6 | 6 | — |
| SEAARE | 1 | 1 | 0 | 1 | 1 | — |
| SILTNK | 10 | 10 | 0 | 2 | 2 | — |
| SISTAT | 1 | 1 | 0 | 0 | 0 | — |
| SISTAW | 1 | 1 | 0 | 0 | 0 | — |
| SLCONS | 1 | 1 | 1 | 1 | 1 | SLCONS03 |
| SLOGRD | 1 | 1 | 0 | 8 | 8 | — |
| SLOTOP | 0 | 0 | 6 | 0 | 0 | — |
| SMCFAC | 1 | 1 | 0 | 1 | 1 | — |
| SNDWAV | 1 | 1 | 1 | 1 | 1 | — |
| SOUNDG | 1 | 1 | 0 | 0 | 0 | SOUNDG02 |
| SPLARE | 1 | 1 | 0 | 1 | 1 | RESTRN01 |
| SPRING | 1 | 1 | 0 | 0 | 0 | — |
| STSLNE | 0 | 0 | 1 | 0 | 0 | — |
| SUBTLN | 0 | 0 | 0 | 1 | 1 | RESTRN01 |
| SWPARE | 0 | 0 | 0 | 1 | 1 | — |
| TESARE | 0 | 0 | 0 | 1 | 1 | RESTRN01 |
| TIDEWY | 0 | 0 | 1 | 1 | 1 | — |
| TOPMAR | 3 | 81 | 0 | 0 | 0 | TOPMAR01 |
| TSELNE | 0 | 0 | 1 | 0 | 0 | — |
| TSEZNE | 0 | 0 | 0 | 1 | 1 | — |
| TSSBND | 0 | 0 | 1 | 0 | 0 | — |
| TSSCRS | 0 | 0 | 0 | 1 | 1 | RESTRN01 |
| TSSLPT | 0 | 0 | 0 | 2 | 2 | RESTRN01 |
| TSSRON | 0 | 0 | 0 | 1 | 1 | RESTRN01 |
| TS_FEB | 4 | 4 | 0 | 4 | 4 | — |
| TS_PAD | 1 | 1 | 0 | 1 | 1 | — |
| TS_PNH | 1 | 1 | 0 | 1 | 1 | — |
| TS_PRH | 1 | 1 | 0 | 1 | 1 | — |
| TS_TIS | 1 | 1 | 0 | 1 | 1 | — |
| TUNNEL | 1 | 1 | 2 | 2 | 2 | — |
| TWRTPT | 0 | 0 | 0 | 5 | 5 | — |
| T_HMON | 1 | 1 | 0 | 1 | 1 | — |
| T_NHMN | 1 | 1 | 0 | 1 | 1 | — |
| T_TIMS | 1 | 1 | 0 | 1 | 1 | — |
| UNSARE | 0 | 0 | 0 | 1 | 1 | — |
| UWTROC | 1 | 1 | 0 | 0 | 0 | OBSTRN04 |
| VEGATN | 16 | 16 | 1 | 15 | 15 | — |
| WATFAL | 1 | 1 | 2 | 0 | 0 | — |
| WATTUR | 1 | 1 | 1 | 1 | 1 | — |
| WEDKLP | 1 | 1 | 0 | 1 | 1 | — |
| WRECKS | 3 | 3 | 0 | 3 | 3 | WRECKS02 |

## 无有效 ENC 属性见证的候选行

这些记录仍经过原版解释器的静态指令核对。下表记录固定版查表及对象字典给出的限制。

| 查找表 | 物标 | RCID | 原因 |
| --- | --- | ---: | --- |
| Plain | DEPARE | 32075 | 优先命中 RCID 32076 |
| Symbolized | DEPARE | 32414 | 优先命中 RCID 32415 |
| Paper | BCNSPP | 93806 | 对象字典没有属性 BOYSHP |
| Paper | BCNSPP | 30071 | 对象字典没有属性 CATLAM |

## 复跑

在已配置项目依赖的 MSVC 开发者 PowerShell 中运行。参数分别指向本地 OpenCPN 仓库、固定版资源、S-57 对象字典和 Release 探针。

```powershell
python -B tools/verify_opencpn_rule_programs.py --source E:/projects/opencpn --symbols D:/OpenCPN/s57data --dictionary D:/OSGeo4W/apps/gdal/share/gdal/s57objectclasses.csv --probe build/task15/Release/native_rule_probe.exe --report docs/verification/rule-source-audit.md
```

[源码核对工具](../../tools/verify_opencpn_rule_programs.py) · [原生绘制入口与条件过程证据](native-rule-coverage.md)
