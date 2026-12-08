"""静态核对指令引用的 XML 资源、三张 PNG 的矩形及矢量资源的色名。"""

import csv
import re
import struct


PALETTES = ("DAY_BRIGHT", "DUSK", "NIGHT")
BANKS = {"SY": "symbols", "LC": "line-styles", "AP": "patterns"}
HPGL_OPS = {"SP", "SW", "ST", "PU", "PD", "CI", "PM", "FP"}
ARITY = {"AC": {1, 2}, "AP": {1}, "LS": {3}, "LC": {1}, "SY": {1, 2},
         "TX": {9}, "TE": {10}, "CS": {1}}


def atlas_size(directory, filename):
    """只读取 PNG 的尺寸；Qt 运行测试另外检查实际解码是否成功。"""
    if not filename or (directory / filename).name != filename:
        raise ValueError(f"图集文件名无效 {filename!r}")
    with (directory / filename).open("rb") as handle:
        header = handle.read(24)
    if len(header) != 24 or not header.startswith(b"\x89PNG\r\n\x1a\n") or header[12:16] != b"IHDR":
        raise ValueError(f"图集没有 PNG IHDR {filename}")
    return struct.unpack(">II", header[16:24])


def uses_vector(graphic):
    """按固定版分别判断点符号、线型和面图案使用的资源。"""
    hpgl = graphic.findtext("vector/HPGL") or graphic.findtext("HPGL")
    if graphic.tag == "symbol":
        return hpgl and (graphic.find("bitmap") is None or graphic.findtext("prefer-bitmap") in ("no", "false"))
    return hpgl and (graphic.findtext("definition") != "R" or graphic.find("bitmap") is None)


def graphic_issues(graphic, colors, sizes, point_as_line=False):
    """按 Qt 解释器的选择顺序验证矢量或位图，记录可定位的结构缺项。"""
    issues = set()
    bitmap = graphic.find("bitmap")
    vector = graphic.findtext("vector/HPGL") or graphic.findtext("HPGL")
    if point_as_line and not vector:
        return ["no-geometry"]
    if point_as_line or uses_vector(graphic):
        mapping = dict(re.findall(r"(.)(.{5})", graphic.findtext("color-ref", "")))
        for token in vector.split(";"):
            token = token.strip()
            if not token:
                continue
            if token[:2] not in HPGL_OPS:
                issues.add("hpgl-" + token[:2])
            if token.startswith("SP") and mapping.get(token[2:]) not in colors:
                issues.add("pen-" + token[2:])
        if not any(cmd in vector for cmd in ("PD", "CI", "FP")):
            issues.add("no-ink")
    elif bitmap is not None and bitmap.find("graphics-location") is not None:
        loc = bitmap.find("graphics-location")
        x, y = int(loc.get("x")), int(loc.get("y"))
        w, h = int(bitmap.get("width")), int(bitmap.get("height"))
        if min(x, y) < 0 or min(w, h) <= 0 or any(x+w > aw or y+h > ah for aw, ah in sizes):
            issues.add("atlas-bounds")
    else:
        issues.add("no-geometry")
    return sorted(issues)


class Resources:
    """按最后一次定义建立与图形名对应的资源索引；图形和各色表分别核对。"""

    def __init__(self, root, directory):
        """取得三种受支持配色共有的色名，并核对每个图形的有效定义。"""
        palettes = {p.get("name"): p for p in root.findall("color-tables/color-table")}
        self.colors = set.intersection(*({c.get("name") for c in palettes[n].findall("color")} for n in PALETTES))
        sizes = [atlas_size(directory, palettes[n].find("graphics-file").get("name")) for n in PALETTES]
        self.graphics = {}
        self.raster_symbols = set()
        self.line_fallback_issues = ["missing"]
        for op, section in BANKS.items():
            graphics = {}
            for graphic in root.find(section):
                name = graphic.findtext("name")
                if op == "SY":
                    if not uses_vector(graphic) and graphic.find("bitmap/graphics-location") is not None:
                        self.raster_symbols.add(name)
                    else:
                        self.raster_symbols.discard(name)
                if op == "SY" and name == "QUESMRK1":
                    self.line_fallback_issues = graphic_issues(graphic, self.colors, sizes, point_as_line=True)
                    size = graphic.find("vector" if uses_vector(graphic) else "bitmap")
                    period = int(size.get("width")) + int(size.find("origin").get("x")) - int(size.find("pivot").get("x"))
                    if period <= 0:
                        self.line_fallback_issues.append("period")
                graphics[name] = graphic_issues(graphic, self.colors, sizes)
            self.graphics[op] = graphics

    def atlas_symbols(self, instruction):
        """只统计直接引用的原始位图名称，回退符号单列核对。"""
        referenced = re.findall(r"(?:^|;)\s*SY\(\s*([^,);]+)", instruction)
        return sorted({name.strip() for name in referenced} & self.raster_symbols)

    def uncompensated(self, issues):
        """检查上游八字节键和实际缺省 Rule；source_issues 始终保留原始名称。"""
        result = []
        for issue in filter(None, issues.split(";")):
            parts = issue.split(":")
            if len(parts) == 3:
                op, name, reason = parts
                if reason == "missing" and op in {"SY", "LC"}:
                    bank = self.graphics[op]
                    if name[:8] in bank and not bank[name[:8]]:
                        continue
                    fallback = self.line_fallback_issues if op == "LC" else self.graphics["SY"].get("QUESMRK1", ["missing"])
                    if name[:8] not in bank and not fallback:
                        continue
            result.append(issue)
        return ";".join(result)

    def inspect(self, instruction):
        """保留源记录的拼写问题；引号内逗号属于一个文字参数。"""
        ops, procedures, issues, spellings = [], [], set(), set()
        for raw in instruction.split(";"):
            raw = raw.strip()
            if not raw:
                continue
            op, opening, tail = raw.partition("(")
            if not opening or op not in ARITY:
                issues.add("unknown-command:" + op)
                continue
            ops.append(op)
            if not tail.endswith(")") or tail.endswith("))"):
                spellings.add("parenthesis")
            # 格式串可含括号，如 '%4.1lf (m)'。仅剥去指令末尾的闭括号。
            args = next(csv.reader([tail.rstrip(")")], quotechar="'", skipinitialspace=True))
            args = [a.strip() for a in args]
            if len(args) not in ARITY[op]:
                issues.add("arity:" + op)
                continue
            name = args[0]
            if op in self.graphics:
                issue = self.graphics[op].get(name, ["missing"])
                issues.update(f"{op}:{name}:{reason}" for reason in issue)
            elif op == "CS":
                procedures.append(name)
            elif op in ("AC", "LS", "TX", "TE"):
                color = args[0 if op == "AC" else 2 if op == "LS" else -2]
                if color not in self.colors:
                    issues.add("color:" + color)
                if op == "LS" and args[0] not in {"SOLD", "DOTT", "DASH"}:
                    issues.add("line-style:" + args[0])
                if op == "TE" and "%" in re.sub(r"%0?\d*(?:\.\d+)?l?[sdf]", "", args[0]):
                    issues.add("format:" + args[0])
        return ("|".join(dict.fromkeys(ops)), "|".join(dict.fromkeys(procedures)),
                ";".join(sorted(issues)), "|".join(sorted(spellings)))
