/*
 * SPDX-FileCopyrightText: 2026 KDE Contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "frostedbackdrop.h"

#include "kitemviews/private/kfrostedglass.h"

#include <QImage>
#include <QPainter>
#include <QResizeEvent>

FrostedBackdrop::FrostedBackdrop(QWidget *source, QWidget *parent)
    : QWidget(parent)
    , m_source(source)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);

    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(16);
    connect(&m_refreshTimer, &QTimer::timeout, this, &FrostedBackdrop::refresh);
}

FrostedBackdrop::~FrostedBackdrop() = default;

void FrostedBackdrop::setSourceWidget(QWidget *source)
{
    if (m_source == source) {
        return;
    }
    m_source = source;
    m_backdrop = QImage();
    scheduleRefresh();
}

QWidget *FrostedBackdrop::sourceWidget() const
{
    return m_source;
}

void FrostedBackdrop::scheduleRefresh()
{
    if (!m_refreshTimer.isActive()) {
        m_refreshTimer.start();
    }
}

void FrostedBackdrop::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    scheduleRefresh();
}

void FrostedBackdrop::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    if (m_backdrop.isNull()) {
        painter.fillRect(event->rect(), palette().color(QPalette::Window));
        return;
    }
    painter.drawImage(rect(), m_backdrop);

    // A hairline so that the overlay keeps a crisp edge against the content.
    QColor line = palette().color(QPalette::WindowText);
    line.setAlphaF(0.12);
    painter.fillRect(QRect(0, height() - 1, width(), 1), line);
}

void FrostedBackdrop::refresh()
{
    if (!m_source || !isVisible() || !m_source->isVisible() || size().isEmpty()) {
        return;
    }

    // mapTo() only works towards ancestors, so map through the global coordinate
    // system to find this widget's rect inside the source widget.
    const QRect sourceRect = QRect(m_source->mapFromGlobal(mapToGlobal(QPoint(0, 0))), size()).intersected(m_source->rect());
    if (sourceRect.isEmpty()) {
        m_backdrop = QImage();
        update();
        return;
    }

    const qreal dpr = devicePixelRatioF();
    const QSize physicalSize(qRound(sourceRect.width() * dpr), qRound(sourceRect.height() * dpr));

    // Composite the snapshot onto the window colour so that the result is opaque,
    // regardless of what is translucent in the content below.
    QImage canvas(physicalSize, QImage::Format_RGB32);
    canvas.fill(palette().color(QPalette::Window));
    {
        QPainter painter(&canvas);
        painter.drawPixmap(QRect(QPoint(0, 0), physicalSize), m_source->grab(sourceRect));
    }

    m_backdrop = KFrostedGlass::render(canvas, palette().color(QPalette::Window), 10.0 * dpr);
    update();
}
