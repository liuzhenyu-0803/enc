"""从真实 OpenCPN SENC 面三角网离线复验危险物的首个关联水域，输出源 FID。"""
import argparse
import math
import struct
from pathlib import Path

from audit_senc_edges import float32, load_senc, project


CLASSES = {42: "DEPARE", 46: "DRGARE", 86: "OBSTRN", 153: "UWTROC", 159: "WRECKS"}


def triangles(record):
    """按 Osenc 201 的 BBox、轮廓与索引布局读取 GL_TRIANGLES、STRIP、FAN 原始米坐标。"""
    contours, groups = struct.unpack_from("<II", record, 32)
    offset = 44 + 4 * contours
    for _ in range(groups):
        mode, count, west, east, south, north = struct.unpack_from("<BI4d", record, offset)
        offset += 37
        points = list(struct.iter_unpack("<2f", record[offset:offset+8*count]))
        offset += 8*count
        if mode == 4:
            parts = [points[i:i+3] for i in range(0, count, 3)]
        elif mode == 5:
            parts = [points[i:i+3] for i in range(count-2)]
        elif mode == 6:
            parts = [[points[0], points[i], points[i+1]] for i in range(1, count-1)]
        else:
            raise ValueError(f"SENC 未知三角图元 {mode}")
        yield (west, east, south, north), parts


def hit_triangle(triangle, point):
    """重放固定版 G_PtInPolygon 的向东射线及 CCW 的严格大于判据。"""
    def ccw(a, b, c):
        return (b[0]-a[0])*(c[1]-a[1]) > (b[1]-a[1])*(c[0]-a[0])
    far = (1e8, point[1])
    hits = sum((ccw(point, far, a) != ccw(point, far, b) and ccw(a, b, point) != ccw(a, b, far))
               for a, b in zip(triangle, triangle[1:]+triangle[:1]))
    return hits % 2 == 1


def contains(bounds, lon, lat):
    """LLBBox::Contains 对两个跨日期线的范围方向分别调节经度。"""
    west, east, south, north = bounds
    if east > 180 and lon < east - 360:
        lon += 360
    elif west < -180 and lon > west + 360:
        lon -= 360
    return west <= lon <= east and south <= lat <= north


def source_reference(bounds, origin):
    """Set*Geometry 先投影源框两角，GetAssociatedObjects 从墨卡托米反算一次。"""
    west, east, south, north = bounds
    x1, y1 = project((west, south), origin)
    x2, y2 = project((east, north), origin)
    radius = 6378137.0 * .9996
    s = math.sin(math.radians(origin[1]))
    y0 = .5 * math.log((1 + s) / (1 - s)) * radius
    lon = origin[0] + (x1 + x2) * .5 / (math.radians(1) * radius)
    lat = math.degrees(2 * math.atan(math.exp((y0 + (y1 + y2) * .5) / radius)) - math.pi / 2)
    return lon, lat


def objects(senc):
    """使用原始 SENC 记录次序与源图幅相同的墨卡托原点，不读取 SDK 表示。"""
    data = senc.read_bytes()
    header, _ = load_senc(senc)
    origin = header["center"]
    waters, hazards = [], []
    offset = 0
    code = fid = None
    while offset < len(data):
        kind, size = struct.unpack_from("<HI", data, offset)
        record = data[offset+6:offset+size]
        offset += size
        if kind == 64:
            code, fid, _ = struct.unpack("<HHB", record)
        elif kind == 82 and code in (42, 46):
            south, north, west, east = struct.unpack_from("<4d", record)
            waters.append((code, fid, (west, east, south, north), list(triangles(record))))
        elif kind in (80, 81, 82) and code in (86, 153, 159):
            if kind == 80:
                lat, lon = struct.unpack("<2d", record)
                west = east = lon
                south = north = lat
            else:
                south, north, west, east = struct.unpack_from("<4d", record)
            lon, lat = source_reference((west, east, south, north), origin)
            hazards.append((code, fid, lon, lat))
    return origin, waters, hazards


def associated_water(origin, waters, lon, lat):
    """用 GetAssociatedObjects 搜索次序和固定版三角命中规则匹配一个地理参考点。"""
    point = tuple(map(float32, project((float32(lon), float32(lat)), origin)))
    for code, fid, bbox, mesh in waters:
        if contains(bbox, lon, lat) and any(contains(box, float32(lon), float32(lat))
                and any(hit_triangle(t, point) for t in group) for box, group in mesh):
            return CLASSES[code], fid
    return "", -1


def reference(senc):
    """按 SENC 危险物次序导出源对象和关联水域。"""
    origin, waters, hazards = objects(senc)
    return [(CLASSES[code], fid, *associated_water(origin, waters, lon, lat)) for code, fid, lon, lat in hazards]


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("senc", type=Path)
    cli.add_argument("--point", type=float, nargs=2, action="append", metavar=("LON", "LAT"),
                     help="直接核对地理位置的首个关联水域，可重复使用")
    args = cli.parse_args()
    if args.point:
        origin, waters, _ = objects(args.senc)
        print("lon,lat,water,water_fid")
        for lon, lat in args.point:
            print(",".join(map(str, (lon, lat, *associated_water(origin, waters, lon, lat)))))
        return
    print("object,fid,water,water_fid")
    for record in reference(args.senc):
        print(",".join(map(str, record)))


if __name__ == "__main__":
    main()
