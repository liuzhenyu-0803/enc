# 任务 06 航标、灯光、标注与要素查询

## 从源记录到画面

SDK 在应用单元更新后保存对象类别、S-57 记录号（RCID）、名称和已填写的海图属性。名称优先取 `OBJNAM`，缺失时取 `NOBJNM`。同一条线拆成不同定位精度的片段时，这些片段指向同一条记录。浮标、灯和顶标即使引用同一位置也各自保留身份。名称解码遵从单元的 DSSI 编码设置。详情中的列表保留源枚举值及次序。[GDAL S-57 驱动](https://gdal.org/en/stable/drivers/vector/s57.html)

日间航标以项目选定的 OpenCPN 5.14.2 Simplified 点查找表、DAY_BRIGHT 色表和灯光条件规则作桌面对照。SDK 自绘矢量符号和名称、灯质字形。普通航标在图上使用简化形状，例如真实的红白安全水域浮标在简化图上是带黑边的红圆。灯的扇区界限取自源记录，按海上看向灯的真方位反向投绘；弧的屏幕半径用于示意。小于 1° 的扇区依所选桌面参考使用圆形，属性页保留两个真实方位值。S-52 正式显示库与 Chart 1 的全量对照列入任务 08。[OpenCPN 查找表、色表与符号](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) · [OpenCPN 条件规则](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52cnsy.cpp) · [IHO S-52 显示库说明](https://iho.int/en/enc-portrayal-s-57)

两张点表分别控制简化点和传统点。按源记录属性选取浮标、立标、昼标及顶标的图形；顶标条件过程还区分同位浮动和固定平台。灯光采用独立的条件过程，几何和灯质文字共用标位。图面灯质与详情中保留的完整属性可以分别核对。[灯光验收](../verification/lights.md) · [显示模式](../verification/display-modes.md)

## 在同一位置选多个对象

`enc::qt::MapView::featuresAt` 接受控件的逻辑像素坐标，返回由上到下排列的 `FeatureHit`。每项包括源单元、原始对象，点到测深数字时另含该测点深度。查询使用已发布画面的几何、有效覆盖掩膜、比例尺、深度设置和空间索引。面按实际内部命中，线和符号有 3 个逻辑像素的选取余量，可点击伸进屏幕的标注。点击标位可同时选中该位置上实际显示的灯和航标。图幅接边或孔洞处按屏幕位置的绘图单元归属查询。

Demo 自动打开“要素属性”。下拉框保留命中次序，选择其中一项会显示该对象的源属性。平移、缩放和发布目录变化时会清除旧位置的属性。点击和切换候选均复用已发布的绘制缓存。

## 使用真实海图复核

以下控制值使用 GDAL 读取仓库随附的 NOAA 原始交换集，并应用对应目录中的连续更新。港图中的 12、13 号浮标和灯光均有 `SCAMIN=29999`。可放大到约 1:12000 检查。[固定样本与版本](../../tests/data/quilt/README.md)

| 单元与经纬度 | 原始记录 | 对照项 |
| --- | --- | --- |
| US5BALBA，−76.5773056°，39.2145106° | BOYLAT 14、LIGHTS 23 | Curtis Bay Lighted Buoy 12。浮标 `CATLAM=2`、`COLOUR=3`，灯为闪光 `LITCHR=2`、红色、周期 4 秒。图示灯质 **Fl R 4s**。 |
| US5BALBA，−76.5797746°，39.2089213° | BOYLAT 13、LIGHTS 32 | Curtis Bay Channel Lighted Buoy 13。浮标 `CATLAM=1`、`COLOUR=4`，灯为快闪 `LITCHR=4`、绿色、周期 1 秒。图示灯质 **Q G 1s**。 |
| US5BALBA，−76.5893400°，39.1649363° | BCNLAT 1、DAYMAR 19 | Marley Creek Daybeacon 7 与共位昼标，昼标源属性 `TOPSHP=19`。 |
| US3MD1AA，−76.4149556°，38.6492945° | BOYSAW 256、TOPMAR 578、LIGHTS 310 | Chesapeake Channel Lighted Buoy CR，红白浮标、球形顶标、白色莫尔斯灯 **Mo(A) W 8s**。此处用于区分源文件记录与当前简化表所绘对象。 |
| US5BALBA，−76.575348°，39.223290° | DEPARE 382 → 1876 | 加入更新 .002 后，同一点的水深面由 9.1–15.2 米改为 15.2–18.2 米。重新点击核对记录号与两项原始深度。 |

从仓库根目录可用以下命令独立核对港图。第二列的 RCID 来自 S-57 记录，OGR 打印的层内序号另行编号。

```powershell
$cell = 'build/task06/fixtures/ENC_ROOT/US5BALBA/US5BALBA.000'
ogrinfo -ro -q -oo UPDATES=APPLY $cell BOYLAT -where 'RCID IN (13,14)'
ogrinfo -ro -q -oo UPDATES=APPLY $cell LIGHTS -where 'RCID IN (23,32)'
ctest --test-dir build/task06 -C Release -R 'nav_|viewport_ui' --output-on-failure
```
