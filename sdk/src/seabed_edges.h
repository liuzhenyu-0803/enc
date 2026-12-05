// 根据 S-57 的 FSPT 引用构建水深区的共边关系。
#pragma once

#include "enc/feature_info.h"
#include "enc/seabed_edge.h"
class GDALDataset;

namespace enc::s57 {
// 返回形状、边属性及深侧源对象索引；取消时丢弃全部中间结果。
std::vector<SeabedEdge> readSeabedEdges(GDALDataset& dataset, const std::vector<FeatureInfo>& objects,
                                        const std::function<bool()>& cancelled);
}
