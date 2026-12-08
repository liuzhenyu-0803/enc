# S-52 绘制核查的依据

当前图示开发和验收使用 OpenCPN 5.14.2 的规则、资源和桌面 OpenGL 原图。下列 IHO 资料记录标准背景、测试数据与将来可独立复核的项目。任务 08.7 暂停期间，PC 性能复测和 Mapbox 接入均使用项目已选定的 OpenCPN 基准。[绘制验收要求](../requirements/pc-sdk-demo.md)

## 规范版本与可用证据

本项目沿用 S-57 ENC 的 S-52 主文档 **6.1(.1)**（2014 年版，澄清至 2015 年 6 月）和 Annex A 显示库 **4.0(.4)**（2014 年版，澄清至 2025 年 3 月）。配套显示测试使用 **S-64 3.0(.3)**（2020 年 12 月）。同一目录中的 S-52 Annex A:100 5.0(.0) 与 S-64:100 4.0(.0) 对应 S-100 ECDIS 的性能标准。版本于 2026-12-05 核查。[IHO 标准目录](https://iho.int/en/standards-and-specifications) · [生效版本及澄清号说明](https://iho.int/en/standards-in-force)

| 依据 | 本任务可作出的判断 |
| --- | --- |
| S-52 主文档 6.1(.1) | 可直接查阅显示要求。逐条选择符号、优先级和条件规则还需显示库。[主文档](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20Edition%206.1.1%20-%20June%202015.pdf) |
| S-52 Annex A 4.0(.4) | 完整包内有 Part I 附录 A 的色表、附录 B–F 的五张查找表、条件符号化资料、DAI 和 ECDIS Chart 1。已检索本机项目、海图应用和常用下载目录，尚未定位该版完整资料。IHO 的订购说明标价 500 欧元。正式逐条核对可使用项目有权使用的副本。[官方组件清单](https://iho.int/uploads/user/pubs/standards/s-52/AnnexAS52_Arborescence_4.0.4.pdf) · [获取说明](https://iho.int/uploads/user/pubs/standards/s-52/How%20to%20Order_EN.pdf) |
| 公开的 Part I 符号附册 4.0(.3) | 该附册澄清至 2020 年 12 月，可独立核对具体符号的形状、定位点、尺寸和色名。例如 PDF 第 48 页的红色简化锥形浮标 BOYLAT14，外接框为 4.33 × 4.39 mm，笔画宽 0.3 mm。以毫米验收还需记录设备像素密度及缩放。与 4.0(.4) 的条目差异需核对该版原件。[BOYLAT14 图示与量值](https://iho.int/uploads/user/pubs/standards/s-52/S-52%20PresLib%20Ed%204.0.3%20Part%20I%20Addendum_Clean.pdf#page=48) |
| ECDIS Chart 1 | IHO 随显示库提供图例和 S-57 特殊单元。4.0(.4) 组件清单可核对文件标识；网上旧版勘误公告中的 Chart 1 针对 3.4。[Chart 1 说明](https://iho.int/en/enc-portrayal-s-57) · [旧版绘制公告](https://iho.int/en/s-52-portrayal-bulletins) |
| S-64 3.0(.3) | 官方提供未加密交换集和带预期画面的手册。可在单个用例内核对显示类别、要素可见性、空间关系和叠画效果。手册截图的像素包含出版和缩放处理，采用项目固定的桌面色表核对精确 RGB。[测试资料入口](https://iho.int/uploads/user/pubs/standards/s-64/S-64_Download_Links_Document.pdf) · [桌面色表参考](../design/chart-palettes.md) |
| OpenCPN 5.14.2、NOAA 实际单元与 Qt 合成测试 | OpenCPN 提供可追溯的桌面实现参考，NOAA 单元提供来源要素、几何及属性，合成图便于固定像素和构造条件分支。结论限于指明的实现版本、数据和断言。正式显示库覆盖和整机型式认可各有单独的检验对象。[OpenCPN 源文件](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/data/s57data/chartsymbols.xml) · [实际单元来源](../../tests/data/quilt/README.md) |

## 官方场景的重放条件

从 IHO 下载索引选择 **Unencrypted ENC Test Data Sets** 和测试手册。在压缩包的 `S-64_ENC_Unencrypted_TDS/3.1 ENC Display` 下，保留每个子目录独立的 `ENC_ROOT`。本机已将三个交换集与手册放在仓库的 `build/task08/iho-s64` 下，可分别打开。手册第 ii 页说明复制和分发条件；仓库仅记录来源、指纹和项目核查结果。[官方下载索引](https://iho.int/uploads/user/pubs/standards/s-64/S-64_Download_Links_Document.pdf) · [手册及原件使用条款](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=2)

以下场景都将安全等深线和安全水深设为 **10 米**，采用符号化边界。手册给出目标比例尺和图例，未指定视口像素尺寸及中心经纬度。表内中心由官方单元 `M_COVR` 外包框计算，供重放时定位，顺序为东经、北纬。

| 手册与单元 | 视口中心、比例尺 | 官方图示的检查内容 |
| --- | --- | --- |
| §3.1.1 · `Base/ENC_ROOT/AA5DBASE.000` | 9.91666665°, 10.08333335°；1:60000 | 选择 Base，观察水陆分带及分布在其中的障碍、沉船等显示对象。实际包内文件名与手册 Setup 一致。[第 73 页](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=73) |
| §3.1.2 · `Standard/ENC_ROOT/AA5STNDR.000` | 10.083335°, 10.083335°；1:70000 | 选择 Standard 和简化点符号，水陆底图上可见灯、昼标及区域边界；继续按手册开启文字组，最后切回 Base 比较显示对象。[第 74–76 页](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=74) |
| §3.1.3 · `Other/ENC_ROOT/AA5OTHER.000` | 10.2500000°, 10.08333335°；1:60000 | 选择 Other，若提供等深线标注则开启；再以 1:20000 看局部并切回 Base。用于分辨显示类别和可选内容。[第 77–79 页](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=77) |

**可复查的源记录。** 用 GDAL 读取 Base，在 (9.8542193°, 10.0117818°) 有 `WRECKS #112`，`CATWRK=2`、`WATLEV=2`；在 (9.8469977°, 10.0054839°) 有 `WRECKS #113`，`VALSOU=10`、`WATLEV=3`。两点位于 `DEPARE #111` 的 10–30 米水域。该单元另有 10 米等深线 `DEPCNT #97`；(9.84°, 10.06°) 在 `LNDARE #109` 内。点记录及水深区的空间关系用于定位测试，符号选择还需结合水面状态、安全等深线及条件符号化规则。[官方 Base 参考画面](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=73)

在 Standard，(10.083335°, 10.119205°) 位于陆地 `LNDARE #189`，(10.083335°, 10.073208°) 位于水深区 `DEPARE #62`。东北部 `LIGHTS #27` 位于 (10.1509944°, 10.1443706°)，为白色闪光，周期 5 秒，扇区界限 270° 和 0°。三处可分别检查底图、叠加和原始对象。Qt Demo 若缺少某项显示类别、边界模式或文字选择，应记录具体缺项；仅复现局部对象时保留局部结论。[官方 Standard 参考画面](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=74)

### 文件指纹

| 文件 | SHA-256 |
| --- | --- |
| 未加密 ZIP，2,676,974 字节 | `01fe16330e1a704f1e65de43ca97724623fd8e619d31c6e49ea7f960ecac6057` |
| 官方手册，本机保存为 `S-64-3.0.3.pdf` | `ff7c19f510f95be30964e8c5ae9601f25a71785d774a44fe91469976b2846e12` |
| AA5DBASE.000 | `012d08bfc42a3c7e7a2e2032020365bb76eca00501efb9ae2c42975c4c77c743` |
| AA5STNDR.000 | `a6e931ce13ba771bd69041c08357771b8b9579680110b55054219b47bca20430` |
| AA5OTHER.000 | `719bcc67c2ee27ae7cf6993ce3f07aa4b3e9361dee16a527b5f7f0d921050e01` |
