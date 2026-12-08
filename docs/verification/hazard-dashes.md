# Ferry Point 碍航物的黑色点线

在巴尔的摩港固定日间画面上，Ferry Point 文字左下方有一块污浊海底，源记录为 OBSTRN #328。它的南侧边界有一段黑色点线，SDK 和 OpenCPN 的黑点曾交替落在对方的空隙里。[对照原图与相机](../../tests/data/portrayal-reference/us5balba-352-opencpn-gl.json)

## 依据

从第 6 版且已应用三次更新的 US5BALBA 读取六条可见空间边，按要素顺序为 906、50、49、48、907、52。只有 907 反向引用，且有六个内部顶点。OpenCPN 绘制 GLSL 简单虚线时，从同一顶点缓冲区顺读正向和反向边的内部线段。两端连接段各有独立的起点。片元到本段起点的距离决定点线的虚实。[上游顶点读取](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52plib.cpp#L5223) · [片元距离](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/libs/s52plib/src/s52shaders.cpp#L271)

独立复算取图中矩形 `[720,794) × [598,612)` 的 1,036 个像素。按固定相机的投影参数和整数半高 601 投影原始空间边。该设备上的点线宽 3 物理像素，周期 3072 / 312 像素，占空比 0.5。在每个像素中心计算线段覆盖和到段起点的距离，核对 RGB (7,7,7) 的笔迹位置。原绘法的预测与旧 SDK 的 1,036 个位置全部一致。将内部段改为顺读后，预测与 OpenCPN 的 1,036 个位置全部一致。这两种预测之间恰有 125 个位置改变。扩展到该边五段内部线段时，预测改变的 161 处全部得到两幅原始图像印证。

## SDK 复验

早期单独修正线段顺序后，该 1,036 像素窗口的黑色笔迹与 OpenCPN 全部相同。完整 RGB 差异由 136 处降至 12 处，余下均相差一级。五个内部线段一共改变了 161 个像素，160 个恢复为原版 RGB，另一个露出相差一级的图案颜色。原先已相等的位置全部保持一致。这个改动与图幅东缘的航道裁剪分别在两个不相交的区域生效。[SDK 实图与原尺寸差异图](opencpn-frame.md)

SDK 在障碍边上保留源空间引用方向，GL 点线与普通查找表共用相同的内部顶点读取逻辑。定位质量符号、实线及软件路径继续使用完整的要素方向几何。用 `ctest --test-dir build/task15 -C Release -R '^obstruction_reader$' --output-on-failure` 可复查这条真实边的两个连接段和六个内部顶点。[源边专项测试](../../tests/obstruction_reader_test.cpp) · [共用投影逻辑](../../sdk/qt/geo_path.cpp)

固定版在组装 SENC 时给内部段和两端的连接段分别分配身份。相邻要素若反向引用同一空间边，内部段共用绘制优先级，两端仍按各自方向的节点对判定。Ferry Point 的岸线优先级为 7，碍航物为 4。SDK 在共用内部段上保留岸线，同时绘出仍由碍航物持有的连接段。仅按整条边压制时漏掉的 47 个像素在此次整图复放中全部恢复。上述 1,036 像素窗口连同底纹已逐像素相同。[上游空间段身份](https://github.com/OpenCPN/OpenCPN/blob/Release_5.14.2/gui/src/s57chart.cpp#L1007-L1216) · [SDK 边线与点选共用路径](../../sdk/qt/hazard_items.cpp)
