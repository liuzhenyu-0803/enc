# 巴尔的摩港视口接边样本

三个交换集可在同一目录中打开。港图西幅沿用任务 03 的固定样本，东幅和沿岸图保存于本目录。均为 2026 年 12 月 5 日获取的 NOAA 原始压缩包，内含来源说明和使用协议。软件回归使用这些固定版本，当前航行数据由 NOAA 发布。[NOAA 产品目录](https://www.charts.noaa.gov/ENCs/ENCs.shtml) · [NOAA 使用协议](https://www.charts.noaa.gov/ENCs/ENC_Agreement.shtml)

| 单元 | S-57 航海用途 | 编图比例尺 | 版次 / 更新 | 来源 |
| --- | --- | --- | --- | --- |
| US3MD1AA | 3，沿岸 | 1:180000 | 1 / 0 | [NOAA 沿岸图](https://www.charts.noaa.gov/ENCs/US3MD1AA.zip) |
| US5BALBA | 5，港口 | 1:12000 | 6 / 3 | [西幅样本和水深控制点](../updates/README.md) |
| US5BALBB | 5，港口 | 1:12000 | 15 / 12 | [NOAA 港图东幅](https://www.charts.noaa.gov/ENCs/US5BALBB.zip) |

两张港图的覆盖区从北纬 39.150° 延伸到 39.225°，共同边界是西经 76.575°。Qt 窗口测试把这一边界放到屏幕中央，在北纬 39.222° 分别点选西经 76.576°、76.574°，再向北点选 39.227° 的沿岸图。西幅另有一个已知水深控制点，供像素比对。含内部无数据孔洞、跨日期线和局部读取失败的情形另有独立测试。[桌面复验步骤](../../../README.md)

原始 ZIP 的 SHA-256：

```text
b5d04d8679bcd622e7828e333c87344c04ee09090dd726daf418f9d875f4d4ac  US3MD1AA.zip
bb3c3d5226c1d62ac4e953f5c05be6316ac1bea238e19b14617c2263c4e10dd8  US5BALBB.zip
```
