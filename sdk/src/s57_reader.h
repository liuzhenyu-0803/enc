// SDK 内部共用的 GDAL 单元句柄和面几何解码接口。
#pragma once

#include "enc/catalog.h"

#include <gdal_priv.h>
#include <ogrsf_frmts.h>

#include <memory>
#include <stdexcept>

namespace enc::s57 {

// 数据集所有者在释放 GDAL 句柄后同步更新驻留计数。
struct DatasetCloser {
    // 统一正常结束、异常和取消路径上的资源回收。
    void operator()(GDALDataset* dataset) const noexcept;
};

using Dataset = std::unique_ptr<GDALDataset, DatasetCloser>;

// 打开未加密 ENC 并应用配套更新；可选保留空间边和节点索引。
Dataset openDataset(const std::filesystem::path& file, bool topology = false);

// 将线程局部 GDAL 错误附在调用方提供的说明之后。
std::runtime_error readError(const std::string& operation);

// 校验单个经纬度顶点；保留源经度，供视图处理日期变更线。
GeoPoint checkedPoint(double lon, double lat);

// 将多面拆为各自的外环和内环。
void appendPolygons(const OGRGeometry* geometry, std::vector<Polygon>& polygons);

} // namespace enc::s57
