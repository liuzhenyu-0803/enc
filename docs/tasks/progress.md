# 当前任务

## 现场

PC 前置验收已收尾，当前无进行中的任务。海图 SDK 已具备开始接入 Android Mapbox OpenGL ES 自定义图层的条件。移动端首轮按平面 Mercator、正北向上、零倾斜验证。

## 下一步

下个任务是在 Android 真机的 Mapbox 渲染回调中链接 arm64 SDK，接上移动字形服务，核对底图与海图控制点、接缝、上下文恢复和真机帧耗时。[接入设计、依赖和操作步骤](../design/mapbox-android-layer.md)

## 验证

固定桌面环境下八幅 OpenCPN 参考图全部整幅 RGB 零差异。独立 EGL 宿主可绘制、拾取并重建相同图像。三幅真实 NOAA 海图的连续拖动在目标 PC 上分别测得桌面 GL 和 ANGLE ES 的 P95 为 21.66 ms 和 24.55 ms。其它图示分支继续按固定场景增加对照，正式 S-52 显示库任务维持暂停。[画面对照](../verification/native-gl-overlay.md) · [计时和内存](../verification/native-route-performance.md)
