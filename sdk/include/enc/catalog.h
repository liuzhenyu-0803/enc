// S-57 海图单元目录。坐标和元数据独立于显示框架与 GDAL 对象的生命周期。
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace enc {

// 一个地理坐标点，经纬度以度为单位。
struct GeoPoint {
    double lon = 0;
    double lat = 0;
};

// 外环和内环均沿原始几何的顶点顺序记录。
using Ring = std::vector<GeoPoint>;

// 海图单元的一块覆盖面，内环保留该面中的空洞。
struct Polygon {
    Ring outer;
    std::vector<Ring> holes;
};

// 目录中常驻的单元摘要。有效覆盖为 coverage 的并集减去 exclusions 的并集。
struct Cell {
    std::string id;
    int scale = 0;
    int update = 0;
    std::vector<Polygon> coverage;
    std::vector<Polygon> exclusions;
    // 被选中时从同一基础文件读取详细要素。
    std::filesystem::path sourcePath;
    // 目录索引所依据的版次及各实际输入文件的内容指纹，供详细读取核对。
    int edition = 0;
    std::vector<std::uint64_t> sourceFingerprints;
    // S-57 DSID_INTU 航海用途（1 至 6，依次为总览、一般、沿岸、近岸、港口、靠泊）。
    int usage = 0;
};

// 成功读取的单元与带文件路径的错误说明均按 UTF-8 传递。
struct Catalog {
    std::vector<Cell> cells;
    std::vector<std::string> errors;
    // 本次扫描直接复用的摘要数和实际交给 GDAL 重建的单元组数（含失败项）。
    std::size_t reusedCells = 0;
    std::size_t rebuiltCells = 0;
};

// 当前由 SDK 持有的详细 GDAL 数据集数，跨后台读取线程汇总。
std::size_t residentDatasetCount() noexcept;

// 递归读取目录中的基础单元及其相邻更新。取消时丢弃本次扫描的部分结果。
Catalog readCatalog(const std::filesystem::path& directory,
                    const std::function<bool()>& cancelled = {});

// 重新枚举源目录，按当前文件内容复用磁盘摘要。缓存目录不可用时仍正常读取海图。
Catalog readIndexedCatalog(const std::filesystem::path& directory,
                           const std::filesystem::path& cacheDirectory,
                           const std::function<bool()>& cancelled = {});

} // namespace enc
