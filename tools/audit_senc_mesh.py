"""从 OpenCPN 201 缓存独立计算水域图元指纹，或列出某个水域的命中图元序号。"""
import argparse
from collections import Counter
import math
from pathlib import Path
import struct

from audit_senc_associations import contains, hit_triangle, triangles
from audit_senc_edges import float32, load_senc, project


def records(path):
    """读取原版输出的每条 DEPARE / DRGARE 面记录，以全单元 FID 为键。"""
    data = path.read_bytes()
    offset = 0
    waters = {}
    code = fid = None
    while offset < len(data):
        kind, length = struct.unpack_from("<HI", data, offset)
        if length < 6 or offset + length > len(data):
            raise ValueError("SENC 记录长度无效")
        record = data[offset+6:offset+length]
        offset += length
        if kind == 64:
            code, fid, _ = struct.unpack("<HHB", record)
        elif kind == 82 and code in (42, 46):
            waters[fid] = record
    return waters


def chunks(waters, modes):
    """按 FID、原始图元类型和顶点数、纳度范围及原始 float 顶点顺序生成指纹输入。"""
    for fid, record in sorted(waters.items()):
        yield struct.pack("<I", fid)
        contours, groups = struct.unpack_from("<II", record, 32)
        offset = 44 + 4*contours
        for _ in range(groups):
            mode, count, *bounds = struct.unpack_from("<BI4d", record, offset)
            modes[mode] += 1
            modes["vertices"] += count
            # 与 C++ llround 相同，半整数向远离零的方向取整。
            fixed = [math.trunc(value*1.e9 + math.copysign(.5, value)) for value in bounds]
            yield struct.pack("<BI4q", mode, count, *fixed)
            offset += 37
            yield record[offset:offset+8*count]
            offset += 8*count


def main():
    """打印可用于回归的 FNV-1a 或查询点在单一水域上命中的全部图元。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("senc", type=Path)
    parser.add_argument("--fid", type=int, help="源水域 FID；与 --point 搭配")
    parser.add_argument("--point", nargs=2, type=float, action="append", metavar=("LON", "LAT"))
    args = parser.parse_args()
    header, _ = load_senc(args.senc)
    waters = records(args.senc)
    if (args.fid is None) != (args.point is None):
        parser.error("--fid 和 --point 配合使用")
    if args.point:
        for lon, lat in args.point:
            lon, lat = float32(lon), float32(lat)
            xy = tuple(map(float32, project((lon, lat), header["center"])))
            hits = [i for i, (box, parts) in enumerate(triangles(waters[args.fid]))
                    if contains(box, lon, lat) and any(hit_triangle(t, xy) for t in parts)]
            print(f"{args.fid} ({lon}, {lat}) {hits}")
        return
    modes = Counter()
    digest = 14695981039346656037
    for chunk in chunks(waters, modes):
        for byte in chunk:
            digest = ((digest ^ byte) * 1099511628211) & ((1 << 64) - 1)
    print(f"{len(waters)} waters, {modes[4]} triangles / {modes[5]} strips / {modes[6]} fans,"
          f" {modes['vertices']} vertices, FNV-1a {digest:016x}")


if __name__ == "__main__":
    main()
