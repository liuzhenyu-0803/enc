// 源边分辨率随校准密度选择，保留 SENC 的连接节点和内部点顺序。
#pragma once
#include "geo_path.h"
#include "gl_chart_primitives.h"
#include <optional>
#include <enc/day_chart.h>
#include <mutex>
#include <map>

namespace enc::qt {
class SencLines {
  public:
    SencLines(const GeoPoint& origin, int scale, double longitude, OverlayProjection projection);
    int add(const Ring&, const std::vector<LineEdgeEnd>&);
    int addEdge(const Ring&, bool reversed, int recordId);
    std::optional<GlLinePlacement> placement(const QTransform&) const;
    QPointF projectPoint(const GeoPoint&) const;
    QPainterPath path(int index, double pixelsPerMm) const;
    QPainterPath path(const std::vector<int>& indices, double pixelsPerMm) const;
    std::size_t bytes() const;

  private:
    struct Line {
        std::vector<QPointF> meters;
        std::vector<LineEdgeEnd> edges;
        mutable QPainterPath path;
    };
    QPainterPath compile(const Line&, double tolerance) const;
    const QPainterPath& cached(int index, double pixelsPerMm) const;
    QPointF projectMeters(QPointF meters) const;
    GeoPoint origin_;
    double north_, scale_, longitude_;
    OverlayProjection projection_;
    std::vector<Line> lines_;
    std::map<std::pair<int, bool>, int> edgeIndices_;
    mutable std::mutex mutex_;
    mutable double density_ = 0;
};
}
