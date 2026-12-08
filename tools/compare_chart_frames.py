"""逐像素比较两幅原尺寸无损海图，退出码 0 表示完全相同，1 表示像素不同，2 表示输入无效。"""

import argparse
import hashlib
import json
import sys
from pathlib import Path

from PIL import Image, ImageChops


def read_frame(path):
    """只接受已合成的、不透明的 8 位 PNG 帧，避免隐式缩放、混色或截断位深。"""
    with path.open("rb") as source:
        header = source.read(26)
        if header[:8] != b"\x89PNG\r\n\x1a\n" or header[12:16] != b"IHDR" or header[24:25] != b"\x08":
            raise ValueError(f"Expected 8-bit PNG: {path}")
        source.seek(0)
        with Image.open(source) as image:
            if image.mode not in {"RGB", "RGBA"} or getattr(image, "is_animated", False):
                raise ValueError(f"Expected one RGB or RGBA frame: {path}")
            if image.convert("RGBA").getchannel("A").getextrema() != (255, 255):
                raise ValueError(f"Frame contains uncomposited pixels: {path}")
            return image.convert("RGB")


def compare(reference, actual, mask_path, probes=(), *, require_probes_only=False):
    """始终报告整帧差异；独立的窗口验收要求所有指定窗口逐像素相等。"""
    if require_probes_only and not probes:
        raise ValueError("Regional acceptance requires at least one probe")
    if reference.size != actual.size:
        raise ValueError(f"Frame sizes differ: {reference.size} vs {actual.size}")
    delta = ImageChops.difference(reference, actual)
    red, green, blue = delta.split()
    magnitude = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    mask = magnitude.point([0] + [255] * 255)
    histogram = magnitude.histogram()
    count = sum(histogram[1:])
    report = dict(width=mask.width, height=mask.height, pixels=mask.width * mask.height,
                  differentPixels=count, maxChannelDifference=magnitude.getextrema()[1],
                  differenceBoundsExclusive=mask.getbbox(),
                  maxChannelDifferenceCounts={"0": histogram[0], "1": histogram[1],
                                              "2-8": sum(histogram[2:9]), "9-255": sum(histogram[9:])},
                  actualSha256Rgb=hashlib.sha256(actual.tobytes()).hexdigest())
    # 默认报告窗口而按整帧验收；局部专项测试必须显式指定验收范围。
    if probes:
        report["probes"] = []
        for left, top, right, bottom in probes:
            if not (0 <= left < right <= mask.width and 0 <= top < bottom <= mask.height):
                raise ValueError("Probe must be a non-empty rectangle inside the frame")
            region = (left, top, right, bottom)
            report["probes"].append(dict(boundsExclusive=region, pixels=(right-left)*(bottom-top),
                                         differentPixels=mask.crop(region).histogram()[255]))
    if mask_path:
        with mask_path.open("xb") as output:
            mask.save(output, format="PNG")
    if require_probes_only:
        report["acceptanceScope"] = "probes"
        count = sum(probe["differentPixels"] for probe in report["probes"])
    print(json.dumps(report))
    return int(count != 0)


def main():
    """输入和输出错误单独报告，避免被当成成功或可接受的图示差异。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("actual", type=Path)
    parser.add_argument("--mask", type=Path, help="新 PNG 路径；白色代表不同像素")
    parser.add_argument("--probe", type=int, nargs=4, action="append", default=[],
                        metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"), help="附加核对窗口的左、上、右、下边界（右下不含）")
    args = parser.parse_args()
    try:
        return compare(read_frame(args.reference), read_frame(args.actual), args.mask, args.probe)
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
