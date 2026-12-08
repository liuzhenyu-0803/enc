"""复验 OpenCPN 5.14.2 的 SENC 空间边选点和米制 float 坐标，仅用于离线核验。"""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import struct
import subprocess


def float32(value):
    """模拟 SENC 计算覆盖外包框中心时的单精度加法。"""
    return struct.unpack("<f", struct.pack("<f", value))[0]


def load_senc(path):
    """按 o_senc.h 的 packed 记录读取 SENC 版本、图幅范围及 Edge 原始字节。"""
    data = path.read_bytes()
    edges, header = {}, {}
    pos = 0
    while pos < len(data):
        kind, size = struct.unpack_from("<HI", data, pos)
        if size < 6 or pos + size > len(data):
            raise ValueError("无效的 SENC 记录长度")
        payload = data[pos + 6:pos + size]
        pos += size
        if kind in (1, 4, 6):
            header[kind], = struct.unpack("<H", payload)
        elif kind == 7:
            header[kind], = struct.unpack("<I", payload)
        elif kind == 100:
            box = struct.unpack("<8d", payload)
            header["center"] = (float32(box[1] + box[7]) / 2, float32(box[0] + box[4]) / 2)
        elif kind == 96:
            count, = struct.unpack_from("<I", payload)
            offset = 4
            for _ in range(count):
                edge, vertices = struct.unpack_from("<II", payload, offset)
                first = offset + 8
                offset = first + vertices * 8
                if offset > len(payload) or edge in edges:
                    raise ValueError("无效或重复的 SENC 空间边")
                edges[edge] = payload[first:offset]
            if offset != len(payload):
                raise ValueError("SENC Edge 表长度不符")
    if header.get(1) != 201 or "center" not in header:
        raise ValueError("此工具对应固定版 SENC 201")
    return header, edges


def project(point, origin):
    """将 S-57 地理坐标转换为相对于所属图幅中心的简单墨卡托米坐标。"""
    radius = 6378137.0 * 0.9996
    lon = point[0]
    if lon * origin[0] < 0 and abs(lon - origin[0]) > 180:
        lon += 360 if lon < 0 else -360

    def north(lat):
        s = math.sin(math.radians(lat))
        return 0.5 * math.log((1 + s) / (1 - s)) * radius

    return math.radians(lon - origin[0]) * radius, north(point[1]) - north(origin[1])


def retained(points, tolerance):
    """重放 o_senc.cpp 的 1000 点预筛及 LOD_reduce.cpp 的实际距离公式。"""
    step = len(points) // 1000 + 1
    indices = list(range(0, len(points), step))
    if len(indices) <= 5 or tolerance <= 0.01:
        return indices
    keep = {0, len(indices) - 1}
    pending = [(0, len(indices) - 1)]
    while pending:
        first, last = pending.pop()
        ax, ay = points[indices[first]]
        bx, by = points[indices[last]]
        dx, dy = ax - bx, ay - by
        length2 = dx * dx + dy * dy
        largest = 0.0
        selected = None
        for i in range(first + 1, last):
            vx, vy = points[indices[i]][0] - ax, points[indices[i]][1] - ay
            distance2 = vx * vx + vy * vy
            if distance2 == 0:
                continue
            dot = dx * vx + dy * vy
            error2 = length2 - dot * dot / distance2
            if error2 > largest:
                largest, selected = error2, i
        if largest > tolerance * tolerance:
            keep.add(selected)
            pending.extend(((first, selected), (selected, last)))
    return [indices[i] for i in sorted(keep)]


def audit(args):
    """核对应用更新后的 GDAL Edge 与真实 SENC，输出可复查的总数和源 RCID。"""
    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    camera = manifest["camera"]
    identity = manifest["cell"]
    header, stored = load_senc(args.senc)
    if (args.cell.stem, header[4], header[6]) != (identity["id"], identity["edition"], identity["update"]):
        raise ValueError("基准清单、海图文件名、SENC 版次或更新号不一致")
    density = camera["monitorWidthPixels"] / camera["displayWidthMM"]
    tolerance = header[7] * 0.125 / (density * 1000) * 2
    cmd = [args.ogrinfo, "-json", "-features", "-oo", "RETURN_PRIMITIVES=ON",
           "-oo", "RETURN_LINKAGES=ON", str(args.cell), "Edge", "COALNE", "DEPCNT", "DEPARE"]
    layers = {layer["name"]: layer["features"] for layer in json.loads(subprocess.check_output(cmd))["layers"]}
    counts = Counter()
    selected = {}
    mismatches = []
    seen = set()
    for feature in layers["Edge"]:
        rcid = feature["properties"]["RCID"]
        if rcid in seen:
            raise ValueError("GDAL 返回重复的 Edge RCID")
        seen.add(rcid)
        coords = (feature["geometry"] or {}).get("coordinates", [])
        points = [project(p, header["center"]) for p in coords]
        keep = retained(points, tolerance)
        expected = b"".join(struct.pack("<ff", *points[i]) for i in keep)
        # 上游省略无中间顶点的 Edge，仅保存连接节点。
        if stored.get(rcid) != (expected if coords else None):
            mismatches.append(rcid)
        counts["sourceEdges"] += 1
        counts["emptyEdges"] += not coords
        counts["sourceVertices"] += len(coords)
        counts["sencVertices"] += len(keep)
        counts["reducedEdges"] += len(keep) != len(coords)
        selected[rcid] = len(coords) - len(keep)
    mismatches.extend(sorted(stored.keys() - seen))
    usage = {}
    for kind in ("DEPCNT", "COALNE", "DEPARE"):
        ids = {rcid for obj in layers[kind] if obj["properties"]["PRIM"] == 2
               for rcid, mask in zip(obj["properties"]["NAME_RCID"], obj["properties"]["MASK"]) if mask != 1}
        usage[kind] = {"edges": len(ids), "removedInteriorVertices": sum(selected[i] for i in ids)}
    print(json.dumps({"toleranceMeters": tolerance, "edges": counts, "lineUses": usage,
                      "mismatchedEdgeIds": mismatches}, ensure_ascii=False, indent=2))
    return bool(mismatches)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("cell", type=Path)
    parser.add_argument("senc", type=Path)
    parser.add_argument("--ogrinfo", default="ogrinfo")
    raise SystemExit(audit(parser.parse_args()))
