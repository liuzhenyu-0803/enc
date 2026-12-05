// 目录扫描内部使用的磁盘摘要索引，源文件始终是版本判断的依据。
#pragma once

#include "s57_reader.h"

#include <optional>

namespace enc::s57 {

// 固定的 FNV-1a 64 位内容指纹；分块累计和一次读取相同，可跨进程复用。
std::uint64_t contentFingerprint(std::string_view bytes,
                                 std::uint64_t state = 14695981039346656037ULL);

// 一次扫描独占一份索引快照；发布时原子替换对应源目录的索引文件。
class CatalogIndex {
public:
    // 尝试载入与本目录及当前 GDAL 版本匹配的完整索引。
    CatalogIndex(const std::filesystem::path& directory, const std::filesystem::path& cacheDirectory);
    // 按实际更新序列与内容指纹匹配；命中时移出摘要，避免复制覆盖几何。
    std::optional<Cell> take(const CellFiles& files, const std::function<bool()>& cancelled);
    // 只保存已通过海图校验且未在目录中重复的单元，取消时放弃发布。
    void save(const Catalog& catalog, const std::function<bool()>& cancelled) const;
private:
    std::filesystem::path file_;
    std::string directory_;
    std::map<std::filesystem::path, Cell> cells_;
};

} // namespace enc::s57
