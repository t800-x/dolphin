/*
 * SPDX-FileCopyrightText: 2026 KDE Contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef KFROSTEDGLASS_H
#define KFROSTEDGLASS_H

#include "dolphin_export.h"

#include <QColor>
#include <QImage>

namespace KFrostedGlass
{
/**
 * Turns a snapshot of the content behind a translucent surface into frosted glass:
 * the content is blurred, its colours are exaggerated, and the result is tinted and
 * dithered so that the blurred gradient does not band.
 *
 * @p content is expected to be opaque and in device pixels.
 * @p tint is the colour of the surface, usually the window background colour.
 * @p blurRadius is the blur radius in device pixels.
 */
DOLPHIN_EXPORT QImage render(const QImage &content, const QColor &tint, qreal blurRadius);
} // namespace KFrostedGlass

#endif // KFROSTEDGLASS_H
