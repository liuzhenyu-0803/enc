// SDK 内部共用的 GDAL 单元句柄和面几何解码接口。
#pragma once

#include "enc/catalog.h"

#include <gdal_priv.h>
#include <ogrsf_frmts.h>

#include <memory>
#include <map>
#include <stdexcept>
#include <string_view>

namespace enc::s57 {

// 数据集所有者在释放 GDAL 句柄后同步更新驻留计数。
struct DatasetCloser {
    // 统一正常结束、异常和取消路径上的资源回收。
    void operator()(GDALDataset* dataset) const noexcept;
};

using Dataset = std::unique_ptr<GDALDataset, DatasetCloser>;

// 同一目录、同名单元的文件，键为三位扩展名对应的数值。
using CellFiles = std::multimap<int, std::filesystem::path>;

// 识别基础单元或更新的三位数字扩展名；其他文件返回 -1。
int fileNumber(const std::filesystem::path& file);

// 以目录和规范化单元名进行分组，允许文件系统改变 ASCII 大小写。
std::filesystem::path cellFileKey(const std::filesystem::path& file);

// 直接按单元读取时重新枚举相邻更新，检测目录建索引后新增或移除的文件。
CellFiles findCellFiles(const std::filesystem::path& base);

// 已经核对来源、实际版次与更新号的数据集及其来源摘要。
struct OpenedCell {
    Dataset dataset;
    Cell cell;
};

// 只将整个更新链通过校验的单元交给目录和要素解码器。
OpenedCell openCell(const CellFiles& files, bool topology);

// 打开独立的 GDAL 输入，支持私有内存文件和仅读取文件头的虚拟视图。
Dataset openDataset(const std::string& path, bool topology, bool applyUpdates);

// 严格解析 DSID 等字段，保留缺失或不合法字段的诊断。
int numericField(const OGRFeature& feature, const char* name);

// 校验基础或更新文件的要素、空间记录、地理参数记录与声明的数量。
void checkCellRecords(std::string_view records, const OGRFeature& header, bool base);

// 将线程局部 GDAL 错误附在调用方提供的说明之后。
std::runtime_error readError(const std::string& operation);

// 校验单个经纬度顶点；保留源经度，供视图处理日期变更线。
GeoPoint checkedPoint(double lon, double lat);

// 将多面拆为各自的外环和内环。
void appendPolygons(const OGRGeometry* geometry, std::vector<Polygon>& polygons);

} // namespace enc::s57
