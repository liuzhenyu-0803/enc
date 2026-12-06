// 固定相机位置核对沉船笔迹，允许 GPU 对轮廓采样存在一像素左右的差异。
#pragma once

#include <QDir>
#include <QImage>
#include <QPoint>
#include <QString>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace wreck_probe {

// 任一关键控制点缺失时退出，避免把空场景当作有效基线。
inline void require(bool valid, const char* message)
{
    if (!valid)
        throw std::runtime_error(message);
}

// 用三个通道的最大差值判断墨迹，忽略仅有透明度格式的区别。
inline int colorDelta(QRgb a, QRgb b)
{
    return std::max({std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)),
                     std::abs(qBlue(a) - qBlue(b))});
}

// 建立仅由这艘沉船贡献的可见笔迹掩膜，基础图和移除沉船的图来自同一后端。
inline QImage wreckInk(const QImage& full, const QImage& background, QPoint center)
{
    QImage mask(43, 43, QImage::Format_RGB32);
    const QPoint top = center - QPoint(21, 21);
    require(full.size() == background.size() && full.rect().contains(QRect(top, mask.size())),
            "invalid wreck crop");
    int ink = 0;
    for (int y = 0; y < mask.height(); ++y) {
        for (int x = 0; x < mask.width(); ++x) {
            const QPoint pixel = top + QPoint(x, y);
            const bool changed = colorDelta(full.pixel(pixel), background.pixel(pixel)) > 32;
            mask.setPixel(x, y, changed ? qRgb(255,255,255) : qRgb(0,0,0));
            ink += changed;
        }
    }
    require(ink >= 12, "wreck ink missing above its original background");
    return mask;
}

// 沉船笔迹由两个方向分别核对，以同时发现漏画、错位及额外墨迹。
inline double inkRecall(const QImage& from, const QImage& to)
{
    int marked = 0, matched = 0;
    for (int y = 0; y < from.height(); ++y) {
        for (int x = 0; x < from.width(); ++x) {
            if (qRed(from.pixel(x, y)) < 128) continue;
            ++marked;
            bool hit = false;
            for (int yy = std::max(0, y - 1); yy <= std::min(y + 1, to.height() - 1) && !hit; ++yy)
                for (int xx = std::max(0, x - 1); xx <= std::min(x + 1, to.width() - 1) && !hit; ++xx)
                    hit = qRed(to.pixel(xx, yy)) >= 128;
            matched += hit;
        }
    }
    return marked ? double(matched) / marked : 0;
}

// 在周围两像素内查找对应颜色，仅放宽细线边界与文字抗锯齿差异。
inline bool nearColor(const QImage& image, int x, int y, QRgb target)
{
    for (int yy = std::max(0, y - 2); yy <= std::min(y + 2, image.height() - 1); ++yy) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(yy));
        for (int xx = std::max(0, x - 2); xx <= std::min(x + 2, image.width() - 1); ++xx)
            if (colorDelta(row[xx], target) <= 32) return true;
    }
    return false;
}

// 记录或比较基线图。软件后端逐像素相同，GPU 同时检查大片错色与沉船局部形状。
inline void checkFrame(const QString& referenceDir, bool write, bool gpu, int pose,
                       const QImage& image, const QImage& mask)
{
    if (referenceDir.isEmpty()) return;
    const QDir dir(referenceDir);
    const auto framePath = dir.filePath(QStringLiteral("frame-%1.png").arg(pose));
    const auto inkPath = dir.filePath(QStringLiteral("wreck-%1.png").arg(pose));
    if (write) {
        require(!QFileInfo::exists(framePath) && !QFileInfo::exists(inkPath), "existing reference files");
        require(image.save(framePath) && mask.save(inkPath), "cannot save reference PNG");
        return;
    }
    const auto expected = QImage(framePath).convertToFormat(QImage::Format_RGB32);
    const auto expectedMask = QImage(inkPath).convertToFormat(QImage::Format_RGB32);
    require(expected.size() == image.size() && expectedMask.size() == mask.size(), "invalid reference PNG");
    int changed = 0, unmatched = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        const auto* ref = reinterpret_cast<const QRgb*>(expected.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (row[x] == ref[x]) continue;
            ++changed;
            if (colorDelta(row[x], ref[x]) > 32 &&
                (!nearColor(expected,x,y,row[x]) || !nearColor(image,x,y,ref[x]))) ++unmatched;
        }
    }
    const auto fraction = double(unmatched) / (image.width() * image.height());
    const double recall = inkRecall(expectedMask, mask), precision = inkRecall(mask, expectedMask);
    std::cout << "pose=" << pose << " changed_px=" << changed << " unmatched_px=" << unmatched
              << " unmatched_fraction=" << fraction << " wreck_recall=" << recall
              << " wreck_precision=" << precision << '\n';
    if (gpu && qEnvironmentVariableIsSet("ENC_PROBE_DIAGNOSTICS")) {
        const QDir diagnostics(qEnvironmentVariable("ENC_PROBE_DIAGNOSTICS"));
        require(QDir().mkpath(diagnostics.path()), "cannot create diagnostics directory");
        require(image.save(diagnostics.filePath(QStringLiteral("gpu-%1.png").arg(pose))), "cannot write GPU PNG");
    }
    if (gpu)
        require(fraction <= .015 && recall >= .85 && precision >= .85, "GPU frame differs from raster reference");
    else
        require(changed == 0 && mask == expectedMask, "raster frame differs from original reference");
}
} // namespace wreck_probe