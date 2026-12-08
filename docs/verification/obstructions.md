# 08.2 碍航物、岩礁及相邻水域

## 真实单元和参考画面

使用 IHO S-64 3.0(.3) 的 `Base/ENC_ROOT/AA5DBASE.000`，第 1 版、更新 0。下列编号都是要素的 `RCID`。S-64 §3.1.1 的基准为日间、基本显示、符号化边界、比例尺 1:60 000，安全等深线和安全水深均为 10 米。经纬度表按东经、北纬排列，可以放大局部辨认线段和面边界。[S-64 参考图，第 73 页](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=73) · [测试数据、指纹及范围](s52-sources.md)

| 对象 | 坐标及源属性 | 10 米 / 10 米下的预期笔迹 | 显示优先级 |
| --- | --- | --- | --- |
| OBSTRN 点 #89 | (9.8392347, 10.0120608)，`VALSOU=10`，`WATLEV=1`，`SCAMIN=200000` | LNDARE01 原图标位，大小为 7 × 7 像素，定位点为 (3,3)。该水面状态表示高潮时部分淹没。原始 10 米保留在属性表，这个分支隐藏水深数字。 | 8 |
| UWTROC 点 #88 | (9.8466215, 10.0120608)，`WATLEV=2`，未编码 `VALSOU`，`SCAMIN=200000` | LNDARE01 原图标位。源记录为始终露出水面，走无水深岩礁的 WATLEV=2 分支。 | 8 |
| OBSTRN 线 #96 | 从 (9.8762943, 10.0102573) 向东至 (9.8835837, 10.0102573)，`WATLEV=7`，未编码 `VALSOU` | 浮动物专用线型，岸线色细虚线。北面的洋红圆标属于另一条点记录 #115，坐标为 (9.8796960, 10.0137456)。 | 4 |
| OBSTRN 面 #74 | 面内探针 (9.8690743, 10.0057593)，`CATOBS=10`（拦浮设施），未编码 `WATLEV` 和 `VALSOU` | 查找行请求 FLTHAZ02；固定版资源缺少这枚符号，中心显示原图集的洋红色问号 QUESMRK1。四周用岸线色细虚线，面内保留底图水色。外环使用空间边 #87，`MASK=2`。 | 4 |
| UWTROC 点 #114，水下对照 | (9.8393611, 10.0050249)，`VALSOU=10`，`WATLEV=3`，`SCAMIN=200000` | 洋红色孤立危险符号 ISODGR51。该水下岩礁与 #89 的水深相同，水面状态不同。 | 8 |

用 GDAL 的 `ST_Intersects` 分别查询要素与 DEPARE、DRGARE 的完整几何。上表五条记录均只与 DEPARE #111（10–30 米）相交。线中点正南 (9.8799390, 10.0089000) 和面南界外 (9.8690743, 10.0044000) 都在 #111，其中均没有 OBSTRN、UWTROC 或 WRECKS。往北的 (9.8400000, 10.0240000) 位于 DEPARE #117（0–10 米），可用来比较同一单元中的浅水底色。点选测试可在局部放大后检查，以便将外侧探针与边界的拾取范围分开。

## 分别改变两项安全设置

| 请求安全等深线 / 安全水深（米） | #89 高潮时部分淹没 | #88 始终露出 | #114 始终在水下 |
| --- | --- | --- | --- |
| 10 / 10 | LNDARE01，优先级 8 | LNDARE01，优先级 8 | ISODGR51，优先级 8 |
| 10 / 9 | LNDARE01，优先级 8 | LNDARE01，优先级 8 | ISODGR51，优先级 8 |
| 5 / 10 | LNDARE01，优先级 4 | LNDARE01，优先级 8 | DANGER51 和 10 米数字，优先级 4 |
| 5 / 9 | LNDARE01，优先级 4 | LNDARE01，优先级 8 | DANGER51 和深水色 10 米数字，优先级 4 |
| 15 / 10 | LNDARE01，优先级 4 | LNDARE01，优先级 4 | DANGER51 和 10 米数字，优先级 4 |

孤立危险判定使用请求的安全等深线。#114 的实测水深和周围水域下限均为 10 米，满足两个临界条件。请求 5 米或 15 米时进入普通点分支。OpenCPN 5.14.2 的 OBSTRN04 对有标深的普通点使用固定 20 米阈值，安全水深控制 SNDFRM02 的数字颜色。#88 和 #89 满足危险判断时，出水属性使其保留通常符号并升至优先级 8。#74、#96 直接查表选定图示。[固定版 OBSTRN04](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp)

巴尔的摩港图 US5BALBA 的 #341、342、344、346、347、349、350 均为无标深的水下点障碍，使用 OBSTRN01 的 13 × 13 像素图块。#345 的 VALSOU 为 5.2 米、WATLEV 为 3，普通点分支使用 DANGER52 及测深数字。对于有标深的潮间点障碍，OBSTRN04 请求 DANGER53，固定 XML 缺少该符号，OpenCPN 的 SY 解析选用 QUESMRK1。固定库的日、暮、夜原始图块与定位点用于显示和点选。FLTHAZ02 在这版库中同样回退到 QUESMRK1（8 × 14 像素，定位点 3, 7）。[固定版图集定义](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) · [上游 SY 解析](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp)

## 查找条目与图形依据

线 #96 的 `WATLEV=7` 和面 #74 的 `CATOBS=10` 匹配不同几何的明确条目。两条都属于基本显示，表列优先级均为 4。OpenCPN 5.14.2 的线表 `WATLEV7` 和符号化面表 `CATOBS10` 给出相应线型、中心符号和 `Point Symbol` 优先级，枚举的数值为 4。上表的 8 来自点状危险物的条件规则。[线条目](https://legacy.iho.int/mtg_docs/com_wg/DIPWG/DIPWG1/DIPWG1-06.1A_MD07_v1.pdf#page=30) · [面条目](https://legacy.iho.int/mtg_docs/com_wg/DIPWG/DIPWG_Misc/S-52_Maintenance_Documents/MD07_Oct2009.pdf#page=35) · [桌面查找表](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) · [桌面优先级枚举](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52s57.h)

既有 S-52 4.0(.3) 符号附册资料提供轮廓和色名参考。OBSTRN11 的 2.00 × 2.00 毫米方框使用 CSTLN 和 LANDA，UWTROC04 的 4.00 × 3.25 毫米笔迹使用 CHBLK，FLTHAZ02 的 CHMGD 外圈直径为 6.48 毫米。S-64 的基准截图未给出屏幕像素密度，当前点符号与设置切换以固定版 OpenCPN 为验收基准。目标版显示库 4.0(.4) 的正式全量比对另见总体核查。[OBSTRN11](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=190) · [UWTROC04](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=468) · [FLTHAZ02](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=135) · [总体核查](s52-review.md)

## Qt 实测与重放

用 08.1 已发布的 SDK 和 Qt 库重放相同的定位用例，四个目标和 #114 在各自中心均未命中。08.2 的窗口测试在 800 × 600 逻辑像素视口核对五处中心、底下的 #111、边界外的水域和实际像素。点状对象采用 1:12 000，线面采用 1:18 000。线及面南边各有多个实段和间隙。把视口调到 1:60 000 后，可在同一帧区分浅水面 #117 和较深的 #111。合成叠画另在 #89 标位加一条优先级 7 的岸线，以同一像素和点击次序验证危险点优先级在 8 与 4 间切换。

2026-12-05 用 Computer Use 操作 Windows 桌面 Demo，逐一点选了 #89 的小方块、#88 的星形、#96 的虚线和 #74 的洋红圆标。#74 南边界外仅命中水深区 #111，属性为 10–30 米。水下岩礁 #114 在 10 / 10 时显示洋红标志；切到 5 / 10 后出现浅水色点圈和 10 米数字，再切到 5 / 9 后点圈内部透出底图水色。点选仍然返回同一条记录，属性为 VALSOU=10、WATLEV=3。

在仓库根目录运行以下命令可重放五个窗口用例及 SDK 专项。将构建目录改为本机实际路径，并确保测试资料目录含有 Base/ENC_ROOT/AA5DBASE.000。

```powershell
$build = 'build/task082'
$env:ENC_S64_DISPLAY_DIR = (Resolve-Path "$build/iho-s64").Path
$env:ENC_TEST_CELL_DIRECTORY = 'C:\ProgramData\opencpn\SENC'
$env:ENC_REQUIRE_REFERENCE_PORTRAYAL = '1'
try {
    ctest --test-dir $build -C Release -R '^obstruction_(reader|portrayal|reference)$' --output-on-failure
} finally {
    Remove-Item Env:ENC_REQUIRE_REFERENCE_PORTRAYAL
}
```
