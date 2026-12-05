# 海图 SDK 与 Qt Demo

SDK 提供独立的 S-57 目录读取库 `enc_sdk` 和负责覆盖绘制、点选的 Qt 控件库 `enc_qt`。桌面程序调用这两个库浏览本地海图单元。支持拖动平移、以鼠标位置为中心滚轮缩放、点选查看单元标识、编图比例尺和实际应用的更新号。单击左侧列表可定位单元，工具栏的“显示全部”恢复全目录视野。

## 在本机编译并运行

使用 x64 MSVC、CMake 3.22 或更高版本、Qt 5.15 和含 S-57 驱动的 GDAL 开发包。在仓库根目录通过 PowerShell 执行以下命令。两条依赖路径可替换为实际安装位置。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=D:/Qt/5.15.2/msvc2019_64 -DGDAL_DIR=D:/OSGeo4W/lib/cmake/gdal
cmake --build build --config Release --parallel
.\build\Release\run-demo.cmd "C:\ProgramData\opencpn\SENC"
```

双击 `build\Release\run-demo.cmd` 也可启动，再用“打开海图目录”选择样本。启动器给本次运行配置 Qt、GDAL 和坐标参考数据路径。

## 验收

```powershell
$env:ENC_TEST_CELL_DIRECTORY = 'C:\ProgramData\opencpn\SENC'
ctest --test-dir build -C Release --output-on-failure
```

内存样例覆盖几何边界和点选。设置上述目录后，测试也会读取真实单元。阶段范围与后续的 S-52 绘制计划见[任务清单](docs/tasks/tasks.md)。
