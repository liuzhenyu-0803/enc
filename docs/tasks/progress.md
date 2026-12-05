# 当前任务

## 现场

任务 08 的 PC 绘制已覆盖疏浚和未测水域、海床性质、地标、桥梁、通航和限制区。Qt Demo 可重放 IHO 三张 S-64 显示页，切换类别、点符号、面边界和文字。原位严格检查的沉船、地标和海藻均能从地图点选到原始记录。[复验方法](../verification/display-modes.md)

## 下一步

取得项目可以使用的 S-52 Annex A 4.0(.4) 完整资料，按正式五张查找表和条件过程核对 PC 图示，再在该版 Chart 1 上复验。当前资料足以验证公开参考场景和固定桌面表，尚不能给出目标版全部适用规则的通过结论。[资料清单](../verification/s52-sources.md)

## 验证

Windows x64 Release，Qt 5.15.2 和 GDAL 3.12.3。29 个 CTest 套件全部通过，零跳过。3,053 组独立选行输入全部与实际 SDK 返回的 RCID 一致。四个真图控制场景分别独立比对原始 S-57 记录、显示帧和地图点选。完整回归使用 34 张本地海图以及 IHO 的 Base、Standard、Other 三个交换集。[严格控制点](../verification/s52-review.md) · [查找表覆盖](../verification/lookup-audit.md)
