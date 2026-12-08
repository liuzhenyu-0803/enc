"""采集 OpenCPN Windows 参考使用的实心宽笔矢量轮廓。输出与海图、视口、灯色和位图无关。"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import math
from pathlib import Path


class Transform(c.Structure):
    """GetPath 所用的世界到设备变换，保留设备坐标的十六分之一像素。"""
    _fields_ = [(name, c.c_float) for name in ("xx", "xy", "yx", "yy", "x", "y")]


class Pen:
    """在空内存设备上只查询 GDI 的 WidenPath 轮廓，不绘制或读取任何海图。"""
    def __init__(self):
        gdi = c.windll.gdi32
        ptr, integer = c.c_void_p, c.c_int
        def api(name, result, *args):
            fn = getattr(gdi, name)
            fn.restype, fn.argtypes = result, args
            return fn
        self.dc = api("CreateCompatibleDC", ptr, ptr)(None)
        api("SetGraphicsMode", integer, ptr, integer)(self.dc, 2)
        self.transform = api("SetWorldTransform", w.BOOL, ptr, c.POINTER(Transform))
        self.select = api("SelectObject", ptr, ptr, ptr)
        self.make = api("CreatePen", ptr, integer, integer, w.DWORD)
        self.remove = api("DeleteObject", w.BOOL, ptr)
        self.done = api("DeleteDC", w.BOOL, ptr)
        self.move = api("MoveToEx", w.BOOL, ptr, integer, integer, ptr)
        self.line = api("LineTo", w.BOOL, ptr, integer, integer)
        self.path = api("GetPath", integer, ptr, c.POINTER(w.POINT), c.POINTER(c.c_ubyte), integer)
        self.begin, self.end, self.widen, self.flatten, self.abort = [
            api(name, w.BOOL, ptr) for name in ("BeginPath", "EndPath", "WidenPath", "FlattenPath", "AbortPath")]

    def outline(self, x, y, width):
        """返回由两端相同圆笔头及其公切边构成的设备轮廓。"""
        identity, fine = Transform(1, 0, 0, 1, 0, 0), Transform(1/16, 0, 0, 1/16, 0, 0)
        pen = self.make(0, width, 0xffffff)
        old = self.select(self.dc, pen)
        try:
            self.transform(self.dc, c.byref(identity))
            if not all((self.begin(self.dc), self.move(self.dc, 0, 0, None), self.line(self.dc, x, y),
                        self.end(self.dc), self.widen(self.dc), self.flatten(self.dc),
                        self.transform(self.dc, c.byref(fine)))):
                raise OSError("Cannot resolve the Windows wide-pen path")
            count = self.path(self.dc, None, None, 0)
            if count < 4:
                raise OSError("Missing pen outline")
            points, flags = (w.POINT*count)(), (c.c_ubyte*count)()
            if self.path(self.dc, points, flags, count) != count:
                raise OSError("Cannot read pen outline")
            return [(p.x, p.y) for p in points]
        finally:
            self.abort(self.dc)
            self.select(self.dc, old)
            self.remove(pen)


def nib(device, width):
    """保存每个支撑点及其未外扩的端帽坐标，直接测定相邻切线并列时的选边顺序。"""
    shapes = {}
    for step in range(720):
        angle = step*math.pi/360
        shape = device.outline(round(400*math.cos(angle)), round(400*math.sin(angle)), width)
        shapes[shape[0]] = shape
    tips = sorted(shapes, key=lambda p: -math.atan2(p[1], p[0]))
    caps = [shapes[tips[i-1]][1] for i in range(len(tips))]
    normals = [(x + (x > 0) - (x < 0), y + (y > 0) - (y < 0)) for x, y in caps]
    entries = []
    for index, (x, y) in enumerate(normals):
        other = (index+1) % len(tips)
        xx, yy = normals[other]
        dx, dy = x-xx, y-yy
        if dy*x - dx*y < 0:
            dx, dy = -dx, -dy
        chosen = device.outline(dx, dy, width)[0]
        if chosen not in (tips[index], tips[other]):
            raise ValueError("Ambiguous wide-pen tangent")
        entries.append((*tips[index], *caps[index], int(chosen == tips[other])))
    return entries


def main():
    """按支持的屏幕物理密度范围生成 2–20 像素宽的通用设备画笔。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    lines = ["// 由 tools/capture_opencpn_pen_geometry.py 采集的设备矢量笔头，以 1/16 像素为单位。", ""]
    device = Pen()
    offsets = [0, 0]
    lines.append("static constexpr NibVertex penVertices[] = {")
    count = 0
    try:
        for width in range(2, 21):
            offsets.append(count)
            entries = nib(device, width)
            count += len(entries)
            lines.append(f"    // {width} 像素宽的椭圆笔头。")
            for i in range(0, len(entries), 4):
                row = ["{" + ",".join(map(str, item)) + "}" for item in entries[i:i+4]]
                lines.append("    " + ", ".join(row) + ",")
    finally:
        device.done(device.dc)
    lines.extend(["};", "static constexpr int penOffsets[] = {" + ",".join(map(str, offsets + [count])) + "};", ""])
    args.output.write_bytes("\n".join(lines).encode("utf-8"))


if __name__ == "__main__":
    main()
