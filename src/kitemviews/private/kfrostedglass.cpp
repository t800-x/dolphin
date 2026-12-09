/*
 * SPDX-FileCopyrightText: 2026 KDE Contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "kfrostedglass.h"

#include <QGraphicsBlurEffect>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QPainter>

namespace
{
// The snapshot is blurred at a fraction of its size and scaled up again. This keeps
// the blur cheap while looking just as smooth as blurring the full resolution.
constexpr int DownscaleFactor = 4;
// Colours are exaggerated before blurring, so that the frosted glass keeps the
// vibrancy of the content instead of turning into a grey mush.
constexpr qreal Saturation = 4.0;
// Opacity of the tint that is laid over the blurred content, matching the sidebar.
constexpr qreal TintOpacity = 0.75;

/**
 * Blurs \a image with a QGraphicsBlurEffect. Qt has no blur for plain images, but
 * it has one for graphics items, so the image makes a short trip through a scene.
 */
QImage blurred(const QImage &image, qreal radius)
{
    QGraphicsScene scene;
    QGraphicsPixmapItem item(QPixmap::fromImage(image));
    QGraphicsBlurEffect effect;
    effect.setBlurRadius(radius);
    effect.setBlurHints(QGraphicsBlurEffect::QualityHint);
    item.setGraphicsEffect(&effect);
    scene.addItem(&item);

    QImage result(image.size(), QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    // Render the original image rect explicitly: the blur effect extends the
    // scene bounds beyond it, which would otherwise shift the rendered image.
    const QRectF imageRect(0, 0, image.width(), image.height());
    scene.render(&painter, imageRect, imageRect);
    return result;
}

/** Scales the saturation of every pixel of \a image by \a factor. */
void boostSaturation(QImage &image, qreal factor)
{
    image = image.convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            QColor color = QColor::fromRgb(line[x]);
            float hue = 0;
            float saturation = 0;
            float value = 0;
            float alpha = 0;
            color.getHsvF(&hue, &saturation, &value, &alpha);
            saturation = qMin(saturation * factor, 1.0f);
            color.setHsvF(hue, saturation, value, alpha);
            line[x] = color.rgb();
        }
    }
}

/**
 * Adds a deterministic, barely visible noise to \a image. Without it, the blurred
 * gradient is quantized to 8 bit per channel and shows banding.
 */
void addDitherNoise(QImage &image)
{
    for (int y = 0; y < image.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int delta = (((x * 73856093) ^ (y * 19349663)) & 0x3) - 2; // -2 .. 1
            const QRgb color = line[x];
            line[x] = qRgb(qBound(0, qRed(color) + delta, 255), qBound(0, qGreen(color) + delta, 255), qBound(0, qBlue(color) + delta, 255));
        }
    }
}
} // namespace

QImage KFrostedGlass::render(const QImage &content, const QColor &tint, qreal blurRadius)
{
    if (content.isNull()) {
        return QImage();
    }

    const QSize smallSize(qMax(1, content.width() / DownscaleFactor), qMax(1, content.height() / DownscaleFactor));
    QImage small = content.scaled(smallSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    boostSaturation(small, Saturation);

    const QImage blurredUpscaled = blurred(small, blurRadius / DownscaleFactor).scaled(content.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

    // The blur fades out at its edges; lay it over the tint colour and tint it again
    // so that the result is opaque and has no dark fringe.
    QImage result(content.size(), QImage::Format_RGB32);
    result.fill(tint);
    QColor tintColor = tint;
    tintColor.setAlphaF(TintOpacity);
    {
        QPainter painter(&result);
        painter.drawImage(0, 0, blurredUpscaled);
        painter.fillRect(result.rect(), tintColor);
    }
    addDitherNoise(result);

    return result;
}
