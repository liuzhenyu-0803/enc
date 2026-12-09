# SENC 空间边与港图实测

在 US5BALBA 第 6 版、第 3 次更新的固定相机下，替换等深线和岸线的选点及局部坐标精度，共改变 90 个像素，其中 89 个与 OpenCPN 参考帧恢复一致。这两项约占本轮全帧差异的 0.16%。

## 原始空间边核对

从隔离的 OpenCPN 5.14.2 Windows 程序重新生成该图幅的 SENC 201。采集清单给出的物理屏幕宽度为 3072 像素、312 mm，原始编图比例尺为 1:12000。上游取八分之一编图比例尺和默认 2 像素，得到简化阈值 0.3046875 m。使用 GDAL 读取图幅及连续更新，按 Edge RCID 核对 SENC 的向量边记录。

| 项目 | 核对结果 |
| --- | ---: |
| 原始 Edge | 1,078 |
| 有中间点的 Edge | 740 |
| 仅有连接节点的 Edge | 338 |
| 原始中间点 | 6,132 |
| SENC 保留中间点 | 5,932 |
| 发生简化的 Edge | 89 |
| 有坐标或存在性差异的 Edge | 0 |

SENC 对仅有连接节点的边省略中间点记录。其余 740 条边的 47,456 字节浮点坐标全部匹配。关键细节是图幅外包框先按 float 加总经纬度再除以二，求出局部墨卡托原点。取点按上游在单条边内部实际执行的距离公式，两端连接节点单独保存。证据见固定版的 [图幅阈值](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp#L4050)、[空间边写出](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/o_senc.cpp#L2608) 与 [LOD 算法](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/geoprim/src/LOD_reduce.cpp#L36)。

## 全帧对照

两张图均由同一份 SDK、同一台 Intel Arc 的桌面 OpenGL 独立重绘，尺寸 2122 × 1203，MSAA 为 0。实验在解码之后、绘制之前按要素源记录、空间边方向、掩蔽位及连续三点替换各条线的内部顶点。单独往返 SENC 精度时，将线顶点转成图幅局部简单墨卡托米坐标，经 float 舍入后还原地理位置。所有图形使用同一相机、显示设置和更新链。像素数按一个位置任意 RGB 通道不同计一次。

| 改变的输入 | 对照原用例发生变化的像素 | 恢复一致 | 从一致变为有差异 |
| --- | ---: | ---: | ---: |
| 仅 DEPCNT 的原始边选点 | 86 | 85 | 0 |
| 仅 COALNE 的原始边选点 | 2 | 2 | 0 |
| 两类线的选点及 float 坐标往返 | 90 | 89 | 0 |

本轮 SDK 原始帧有 54,774 个位置与参考不同。两类线共移除 133 个中间点，等深线 90 个、岸线 43 个；固定选点后还差 54,687 个位置，再按 SENC 精度还原顶点后还差 54,685 个位置。其余变化的 1 个像素在实验前后均与参考不同。这些是该次独立实验的数字，整体绘制继续更新时，全帧差异应重新测量。[固定相机及参考图摘要](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.json)

## 复核方法和实现范围

使用同一图幅启动固定版 OpenCPN 并等待 SENC 转换完成。持有该次生成的 `*_US5BALBA.S57` 后，可运行下列命令逐边验证。工具使用 Python 标准库和 GDAL 的 `ogrinfo`，字节不匹配时打印 Edge RCID 并返回非零状态。

```powershell
python tools/audit_senc_edges.py tests/data/portrayal-reference/us5balba-352-opencpn-gl.json <US5BALBA.000路径> <生成的S57缓存路径> --ogrinfo <ogrinfo路径>
```

固定版 S57Reader 把 MASK 复制到 GDAL 属性，Osenc 通过 NAME_RCID 与 ORNT 生成绘图边索引。SDK 按相同规则保留所有空间边引用和方向，输出 DayFeature 时将同质量且连通的边合并，供绘制和拾取共用。桌面 GL 已按空间边及引用方向复用 SENC 显示几何，在校准密度改变时更新缓存。面填充另有三角化和边界选点，本次数字只覆盖 DEPCNT 与 COALNE 的线。源海图坐标保留供读取和查询。[审计工具](../../tools/audit_senc_edges.py)

## 实线 GPU 顶点变换

OpenCPN 的 RenderGLLS 从 SENC 顶点缓冲读取单精度局部墨卡托米坐标。在对象矩阵中先把相机与图幅的位移存成 float，再加整数半视口宽、高。顶点着色器按 `MVMatrix * TransformMatrix * vec4(position, 0, 1)` 的次序相乘，最后由驱动栅格化宽线。SDK 在桌面 Web Mercator 的实线通路保留同一顺序。虚线的相位使用另一个着色器，输入的是设备端点与片元中心的距离。[上游实线对象矩阵](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L4429) · [上游顶点着色器](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52shaders.cpp#L49) · [SDK 原生图元](../../sdk/qt/gl_chart_primitives.cpp)

此前 CPU 先把顶点投到屏幕，再把屏幕像素转 float。两种算式在数学上等价，但 GPU 的亚像素舍入使三处对象的线边缘各偏过一个像素。对齐对象矩阵后，BUISGL 258 的 2 个像素、DEPCNT 584 的 4 个像素、SILTNK 292 的 2 个像素全部相同。单独重放关闭文字与正常显示这两组画面，均与各自的 OpenCPN 捕获逐像素相等；正常显示帧含 2,552,766 个 RGB 像素。[完整帧与复现方法](opencpn-frame.md)
