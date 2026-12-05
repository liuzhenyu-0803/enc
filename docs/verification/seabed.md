# 疏浚区、安全边界与海床图示

本页覆盖任务 08.3、08.6。坐标顺序为经度、纬度，水深单位为米。S-64 3.0(.3) §3.1 提供总览及类别设置。表中的局部视口放大到原始要素，便于区分边线与面内符号。桌面符号来源为 OpenCPN 5.14.2 的 `chartsymbols.xml`。水深区与空间共边判定另参考 IHO 公布的 Presentation Library 4.0.0 草案 §13.2.1。[S-64 Base](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=73) · [S-64 Other](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=77) · [DEPARE03](https://legacy.iho.int/iho_pubs/draft_pubs/PresLib_e4.0.0/Part_I/S-52_PresLib_e4.0.0_Part%20I_Clean_Draft.pdf#page=127)

## 08.3 水深、图案和共边

在日间打开 S-64 的 `Base/ENC_ROOT/AA5DBASE.000`，版次 1、更新 0。按表切换类别和安全等深线，关闭测深数字。拾取列表可查源类名、RCID 和属性。

| 对象与位置 | 视口及设置 | 对照项目 |
|---|---|---|
| 疏浚区 DRGARE #57，9.913000°, 10.074000° | 1:12000，标准显示，安全等深线 10 → 60 | DRVAL1=50，DRVAL2 缺失。先显示 DEPDW 深水底色，再转为 DEPMS；两次均叠加 DRGARE01 点纹。普通边界使用 CHGRF 虚线。 |
| #57 北侧空间边 #72，9.91084475°, 10.07972125° | 1:10000，基本显示，安全等深线 10 → 60 | 北侧 DEPARE #116 编码 0 至 10 米。10 米时北侧不安全、南侧安全，边上可拾取深侧 #57 并看到 DEPSC 实线。60 米时两侧都不安全，强调线消失。 |
| DEPCNT #97，9.8581064°, 10.0222077° | 1:12000，标准显示，安全等深线 10 | VALDCO=10，复用空间边 #103，深度分界以安全线强调。保留或移除该段的派生共边，整帧相同。 |
| UNSARE #1，9.990000°, 10.160000° | 1:15000，标准显示 | NODTA 底色、NODATA03 图案，边界 CHGRD 实线。向西至 9.971000°, 10.160000° 退出该面。 |
| NOAA 疏浚区 DRGARE #472，−76.576404°, 39.200383° | US5BALBA 版次 6，1:6000，安全等深线 3.85，隐藏文字 | 单独打开 .000 时 DRVAL1=3.9，底色 DEPMD；加入 .001 至 .003 后同位置为 3.8，底色 DEPMS。测试在临时目录复制原始文件，分别通过目录和单元读取入口打开。 |

## 08.6 海藻、海床性质与测深

打开 `Other/ENC_ROOT/AA5OTHER.000`，版次 1、更新 0。以下局部使用日间、其他显示，安全等深线和安全水深均为 10 米。[官方 Other 参考画面](https://iho.int/uploads/user/pubs/standards/s-64/S-64%20Ed%203.0.3_EN_Clean_Final.pdf#page=77)

| 对象与位置 | 比例尺 | 对照项目 |
|---|---|---|
| 点 WEDKLP #64，10.3113588°, 10.0229631° | 1:20000 | 图面出现 CHGRD 色 WEDKLP03 海藻符号，可拾取 #64。切换到标准显示后符号与命中均消失。 |
| 面 WEDKLP #70，10.300090°, 10.021985° | 1:20000 | 面内标位出现相同符号。1:12000 查看西界 10.29745255°, 10.02144175°，可见 CHGRF 虚线，并可拾取 #70。向西移 0.0008° 已在面外。 |
| 点 SBDARE #94，10.1858595°, 10.0948445° | 1:15000 | NATSUR=1，按海床材料缩写显示 M，文字组 25 关闭后文字消失。 |
| SOUNDG #215，10.1898822°, 10.0516914° | 1:20000 | 拾取 6.3 米测深所在的 SOUNDG 记录。关闭测深后，数字和测深对象命中一同消失。 |

## 重放

将 `ENC_S64_DISPLAY_DIR` 指向包含 `Base`、`Standard`、`Other` 的 S-64 解包目录。设置 `ENC_REQUIRE_REFERENCE_PORTRAYAL=1` 要求真实数据缺失时测试失败。NOAA 交换集由 CMake 从仓库内的原始压缩包解开。

```powershell
$env:ENC_S64_DISPLAY_DIR = "$PWD/build/task08final/iho-s64"
$env:ENC_REQUIRE_REFERENCE_PORTRAYAL = "1"
ctest --test-dir build/task08final -C Release -R '^seabed_reference$' --output-on-failure
```

640 × 480 的 Qt 控件实测重现了表中两次水色切换、疏浚区与未测区的纹理、海藻点及面标位、面外空对照，以及按文字组显隐的海床文字。测深开关同时改变数字与 SOUNDG 拾取。独立内存拓扑用例另检查空数据集、单侧或双侧掩蔽、连接节点装配、QUAPOS、取消读取，以及内陆水域敞口与线状闸门的区分。

2026-12-05 在 Windows、Qt 5.15.2 的 Release 构建强制使用实际交换集运行，QtTest 的 `seabed_reference_test` 报告 7 项通过、0 项跳过。
