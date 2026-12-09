# 危险物的关联水域

固定桌面版的 GetAssociatedObjects 在所有形状上只测试一个源参考点。点使用 SENC 记录中的标位，线和面使用整个源范围的西南角、东北角投到墨卡托后的中点。凹面缺口、内环或多个几何部件之间都可能包含这个中点。固定版仅搜索优先级 Group 1 的 DEPARE 与 DRGARE 面，按 SENC 的对象顺序取首个命中者；Plain 与 Symbolized 在固定显示库中对这两类水域的面行都为 Group 1。[原版关联搜索](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp#L3491) · [参考点与可关联类别](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57obj.cpp#L209) · [原版按 S-57 全单元顺序写入 SENC](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/o_senc.cpp#L1693)

SDK 在解码时保存两种空间结果。原有 `waters` 保留与每个部件相交、覆盖、接触的完整水域，供查询使用。新增 `portrayalWaters` 记录首个覆盖参考点的水域。分图层读取时按 GDAL 在全单元内的 FID 决定先后。即使先读到 DEPARE，若更早的 DRGARE 同样覆盖该点，也会选中后者。读取完且未找到水域时得到空容器；旧调用方没有提供这项信息时保留 `nullopt`。[解析实现](../../sdk/src/hazard_reader.cpp) · [公开数据结构](../../sdk/include/enc/day_chart.h)

## 原版真实 SENC 对照

用 Windows OpenCPN 5.14.2（5.14.2-0+37fcbab）的独立便携配置打开 NOAA US5BALBA 更新 3、S-64 AA5DBASE 和 AA5OTHER，取得 SENC 201。离线核对使用原版产生的面积、浮点三角网、图幅原点和记录次序，按原版 IsPointInObjArea 的 TRIANGLES、TRIANGLE_STRIP、TRIANGLE_FAN 解释方式与 G_PtInPolygon 的射线规则重放。SDK 回归分别用完整外环和3072 像素 / 312 毫米显示器的默认简化设置从 .000 及更新文件读取几何，逐危险物验证选中的水域类别与 FID，或验证确实无水域。检查的是取水域这一步，最终颜色和图示需要相应的绘制对照。[原版包含判断](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp#L5082) · [原版射线算法](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/geoprim/src/poly_math.cpp#L59) · [64 条独立结果](../../tests/data/portrayal-reference/associated-waters.csv)

| 单元 | 危险物 | DEPARE | DRGARE | 无水域 | 逐记录一致 |
| --- | ---: | ---: | ---: | ---: | ---: |
| US5BALBA | 36 | 33 | 1 | 2 | 36 |
| AA5DBASE | 14 | 14 | 0 | 0 | 14 |
| AA5OTHER | 14 | 14 | 0 | 0 | 14 |

AA5OTHER 另由独立画面采集进程生成一份 SENC。两份文件 SHA-256 均为 `b14e96ca19732a2ef8c260f5b40f147f69b895ff7a3acac2b10177ea87911b65`，重放得到相同的 14 条结果。同批生成的 AA5STNDR 没有 WRECKS、UWTROC 或 OBSTRN，对上述 64 条统计没有贡献。

受控几何另覆盖凹面中心在面外、多部件共用整个要素的参考点、高纬墨卡托中点、跨日期线、孔洞、关联顺序和 UNSARE 的排除。完整交集与绘制使用的水域各自断言。[实图和几何测试](../../tests/wreck_reader_test.cpp)

## 建库密度与边界点

使用同一 OpenCPN 程序、图幅和显示器分别设置 `SENC_LOD_Pixels=0` 和默认值 `2`，每次清空便携缓存重新建库。固定显示器为 3072 像素 / 312 毫米。对 1:12,000 的 US5BALBA，默认值对应 0.3046875 米的外环简化容差。SDK 使用编图比例尺的八分之一和同一物理显示密度换算容差，在要素局部墨卡托米中调用原版 DouglasPeuckerDI。Qt 和原生拼图在解码时传入设备参数；无密度的直接读取调用保留原始边。[上游面简化](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/mygeom.cpp#L490) · [独立建库脚本](../../tools/capture_opencpn_association_lod.py)

| 单元 | 经度，纬度 | LOD 0 的 DEPARE FID | LOD 2 的 DEPARE FID |
| --- | --- | ---: | ---: |
| US5BALBA | −76.5773321，39.2147716 | 379 | 372 |
| US5BALBA | −76.6008045，39.1518843 | 463 | 无 |
| US5BALBA | −76.5772638，39.2244433 | 454 | 431 |
| AA5DBASE | 10，10 | 无 | 无 |
| AA5DBASE | 9.999999，10.000001 | 110 | 110 |
| AA5DBASE | 9.999999，10 | 无 | 无 |
| AA5DBASE | 10，10.000001 | 110 | 110 |
| AA5DBASE | 10.000001，10.000001 | 无 | 无 |

上述位置是特意放在真实水域边界附近的查询点。AA5DBASE 的 DEPARE FID 110 只有一组三角图元。两档缓存中，源南界为 10°，该组从双精度墨卡托米反算的南界为 10.000000000000002°。在 (10°, 10°) 跳过这组图元；向西北内移 0.000001° 后选中该水域。实现对简化后环的全范围做同样的经纬度反算，并在相对于图幅的单精度米中判定包含。对多组三角图元，SDK 依据整个简化多边形判定；不同三角组内部边界和浮点退化三角形尚未逐一对照。[原版图元范围](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/mygeom.cpp#L1356) · [原版双精度反算](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L11725)

## 复跑

在已配置的构建目录中运行以下命令。环境变量指向本机已有的 S-64 解压目录，缺各自输入文件会使该项失败。

```powershell
$env:ENC_S64_DISPLAY_DIR='E:/projects/enc/build/task08final/iho-s64'
cmake --build build/task15 --config Release --target wreck_reader_test
ctest --test-dir build/task15 -C Release --output-on-failure -R '^wreck_reader$'
```

已有固定版 OpenCPN 生成的 `*_US5BALBA.S57` 时，可单独运行 `python -B tools/audit_senc_associations.py <SENC文件路径>`。输出按原版写入顺序包含危险物类别、FID、水域类别、水域 FID；空类别与 -1 代表没有关联水域。对另外两幅图使用相同命令。[SENC 重放脚本](../../tools/audit_senc_associations.py)


要在同一已安装原版程序上独立重建两档 SENC 并检查 S-64 顶点，可以运行下列命令。输出目录须为空；对 US5BALBA 改用携带全部连续更新的基础单元。

```powershell
python -B tools/capture_opencpn_association_lod.py --install D:/OpenCPN --cell build/task08final/iho-s64/Base/ENC_ROOT/AA5DBASE.000 --output build/senc-lod-base
python -B tools/audit_senc_associations.py build/senc-lod-base/AA5DBASE-lod2.S57 --point 10 10 --point 9.999999 10.000001
```
