/*
 * SPDX-FileCopyrightText: 2026 KDE Contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef FROSTEDBACKDROP_H
#define FROSTEDBACKDROP_H

#include <QImage>
#include <QPointer>
#include <QTimer>
#include <QWidget>

/**
 * Fills its parent with a blurred and tinted snapshot of the widget behind it.
 *
 * The parent is expected to float above \a source; this widget is lowered behind
 * its siblings and paints what \a source shows underneath, blurred like frosted
 * glass. It is transparent for mouse events, so the parent stays interactive.
 *
 * The snapshot is only regenerated when scheduleRefresh() is called, coalesced to
 * at most one update per frame. Connect whatever signals announce a change of the
 * content below, for example a scroll offset or a model change of an item view.
 */
class FrostedBackdrop : public QWidget
{
    Q_OBJECT

public:
    explicit FrostedBackdrop(QWidget *source, QWidget *parent);
    ~FrostedBackdrop() override;

    /**
     * Sets the widget whose content is shown blurred behind the overlay. It must
     * not be an ancestor of this widget, otherwise grabbing it recurses into the
     * overlay itself.
     */
    void setSourceWidget(QWidget *source);
    QWidget *sourceWidget() const;

    /** Requests a new snapshot, coalesced with other requests in the same frame. */
    void scheduleRefresh();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void refresh();

    QPointer<QWidget> m_source;
    QTimer m_refreshTimer;
    QImage m_backdrop;
};

#endif // FROSTEDBACKDROP_H
