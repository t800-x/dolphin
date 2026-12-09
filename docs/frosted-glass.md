# Frosted-glass overlays in Qt Widgets

How to put a translucent, blurred "glass" background behind a floating bar (toolbar, header,
tab strip, HUD) while the content underneath keeps scrolling, and how to package it so other
Qt Widgets apps can reuse it.

Qt has no API for this. `KWindowEffects::enableBlurBehind()` only blurs what is *behind the
window*, not content inside it, and `QGraphicsBlurEffect` only works on graphics items. The
effect is therefore built from three cooperating pieces:

| Piece | Responsibility | Dolphin implementation |
| --- | --- | --- |
| Glass image | blur + tint + dither a snapshot | `src/kitemviews/private/kfrostedglass.{h,cpp}` |
| Backdrop widget | keep a snapshot of the content in sync with an overlay widget | `src/frostedbackdrop.{h,cpp}` |
| Overlay geometry + content inset | float the bar over the view and keep the first row visible | `src/dolphinmainwindow.cpp`, `src/kitemviews/kitemlistview.cpp` |
| Frosted header (optional) | same effect for a fixed header inside a `QGraphicsView`-based view | `src/kitemviews/private/kitemlistheaderwidget.cpp` |

The whole thing is compositor-independent: it works on X11, Wayland, Windows, macOS and the
offscreen test platform, because it is plain `QPainter` work.

---

## 1. Rendering the glass image

`KFrostedGlass::render(content, tint, blurRadius)` takes an opaque snapshot of the content
behind the glass and returns an opaque image of the same size:

```cpp
#include "kitemviews/private/kfrostedglass.h"

QImage glass = KFrostedGlass::render(snapshot, palette().color(QPalette::Window), 10.0 * devicePixelRatioF());
```

The pipeline, and why each step exists:

1. **Blur at reduced resolution.** The snapshot is scaled down by 4, blurred, and scaled
   back up. A blur is a low-pass filter, so the lost high frequencies are irrelevant; the
   cost drops by 16x. With a 10 px logical radius, the effect only needs a 2.5 px radius on
   the quarter-size image.
2. **Blur with `QGraphicsBlurEffect`.** Qt has no blur for plain images, but it has one for
   graphics items, so the image takes a short trip through a `QGraphicsScene`:

   ```cpp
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
   // Important: the effect grows the scene bounding rect, so render an explicit
   // source and target rect. With scene.render(&painter) the image is shifted
   // by the blur radius and clipped.
   const QRectF imageRect(0, 0, image.width(), image.height());
   scene.render(&painter, imageRect, imageRect);
   ```
3. **Saturation boost (4x, HSV).** Blur averages colors and turns them grey. Exaggerating
   saturation *before* blurring keeps the glass looking like the content instead of grey
   mush. Do it on the downscaled image: it is 16x cheaper and the subsequent blur hides the
   quantization.
4. **Tint.** Window color at 75 % opacity is painted over the blur. This is what makes black
   text readable on top and matches other translucent surfaces in the app (Dolphin's places
   sidebar uses the same 75 %).
5. **Dither noise.** A blur produces very smooth gradients, which band badly at 8 bits per
   channel. Add ±2 levels of deterministic noise (`hash(x, y)`) to the final image. This is
   the difference between "frosted" and "visible rings".

DPI: keep every image in **device pixels** and scale the blur radius by the device pixel
ratio. If you work in logical pixels, convert once at the boundary.

Performance: the expensive full-resolution loops are the tint and the noise; the blur runs
on 1/16 of the pixels. A 1200x40 strip takes about a millisecond.

---

## 2. The backdrop widget

`FrostedBackdrop` is a `QWidget` that fills its parent, is lowered behind its siblings, and
paints the glass image of a source widget behind it.

```cpp
auto *backdrop = new FrostedBackdrop(sourceWidget, overlayWidget);
backdrop->setGeometry(overlayWidget->rect());
backdrop->lower();          // behind the overlay's other children, above its own background
backdrop->scheduleRefresh(); // after anything changed below
```

Design points worth copying:

- **It is a child of the overlay, not a sibling.** The overlay paints its own background
  first, then children; a lowered child covers that background, and the overlay's buttons,
  labels and other children paint on top of it. No stylesheet surgery is needed.
- **`WA_TransparentForMouseEvents`** so the overlay stays clickable through the glass.
- **Coalesced refresh.** `scheduleRefresh()` starts a 16 ms single-shot timer. Hundreds of
  scroll signals per second collapse into at most one snapshot per frame.
- **Grab the source, never an ancestor.** `source->grab(rect)` renders the source widget and
  its children directly into a pixmap. If the source were an ancestor of the overlay, it
  would include the overlay, which would recursively grab itself.
- **Map coordinates through the global system.** `QWidget::mapTo()` only works towards
  ancestors:

  ```cpp
  const QRect sourceRect = QRect(source->mapFromGlobal(mapToGlobal(QPoint(0, 0))), size()).intersected(source->rect());
  ```
- **Handle an empty intersection**: clear the image and paint the fallback color.

### Triggering refreshes

A tempting approach is an application event filter on `QEvent::UpdateRequest`. Don't rely on
it: **in Qt 6, `UpdateRequest` is delivered to the top-level window, not to the child widget
that called `update()`**. A filter that checks "is this widget a descendant of the source?"
never matches, and the glass only refreshes when something else happens to move the overlay.

Connect to the actual content signals instead:

| Content | Signals |
| --- | --- |
| Custom item view | scroll offset changed, vertical/horizontal scrollbar `valueChanged`, model `itemsInserted/Removed/Moved/Changed`, selection changed |
| `QAbstractItemView` | `verticalScrollBar()->valueChanged`, the model's signals, `QItemSelectionModel::selectionChanged` |
| `QTextEdit` / `QPlainTextEdit` | `verticalScrollBar()->valueChanged`, `textChanged` |
| `QGraphicsView` | `horizontalScrollBar()/verticalScrollBar()` `valueChanged`, `scene()->changed` |
| Tabs / stacking | `currentChanged`, `currentChanged` of `QStackedWidget` |
| Any overlay | its own resize/move/show events |

In Dolphin, `DolphinView::contentChanged()` aggregates all of these for the main view and for
every column pane, and `DolphinMainWindow` connects it to the backdrop:

```cpp
connect(view, &DolphinView::contentChanged, backdrop, &FrostedBackdrop::scheduleRefresh, Qt::UniqueConnection);
```

If you truly need repaint-level reactivity, watch `UpdateRequest` on the **window** and
suppress the update your own repaint causes; but content signals are simpler and cheaper.

---

## 3. Floating the bar and letting content scroll under it

### 3.1 Take the bar out of the layout

A toolbar in a `QMainWindow` toolbar area gets its own row; nothing can scroll under it.
Remove it and reparent it as an unmanaged child of the central widget:

```cpp
const bool wasHidden = toolbar->isHidden();
removeToolBar(toolbar);
toolbar->setParent(centralWidget);
toolbar->setMovable(false);       // it is positioned manually now
toolbar->setVisible(!wasHidden);
toolbar->raise();                // above the content widget
```

If the central widget is the content itself, wrap it in a plain container first:

```cpp
QWidget *central = new QWidget(window);
auto *layout = new QVBoxLayout(central);
layout->setContentsMargins(0, 0, 0, 0);
layout->addWidget(content);
window->setCentralWidget(central);
```

### 3.2 Position it at the top of the viewport(s)

Compute the top of the visible viewport in central-widget coordinates and put the bar there:

```cpp
int viewportTop = INT_MIN;
for (View *view : activeViews()) {
    viewportTop = qMax(viewportTop, view->mapTo(central, QPoint(0, 0)).y());
}
toolbar->resize(central->width(), toolbar->sizeHint().height());
toolbar->move(0, viewportTop);
```

Taking the **maximum** means the bar starts below the tab bar and below every message,
search or selection bar of all views, so none of them is covered. If a split view has views
at different heights, the shorter one simply has more of its content covered (see 3.4).

### 3.3 Re-evaluate geometry

Layouts change constantly (resize, tab switch, bars showing/hiding, split view animation).
Never update synchronously from inside an event filter; coalesce:

```cpp
void MainWindow::scheduleOverlayUpdate()
{
    if (!m_timer) {
        m_timer = new QTimer(this);
        m_timer->setSingleShot(true);
        m_timer->setInterval(0);
        connect(m_timer, &QTimer::timeout, this, &MainWindow::updateOverlay);
    }
    if (!m_timer->isActive()) {
        m_timer->start();
    }
}
```

Trigger it from an application event filter for `Resize`, `Move`, `Show`, `Hide` and
`LayoutRequest` of widgets inside the central widget, and after toolbar configuration
changes. Guard the toolbar's visibility: when it is hidden, reset all insets to 0.

An alternative to manual geometry is a `QGridLayout` with both widgets in the same cell:

```cpp
auto *layout = new QGridLayout(central);
layout->setContentsMargins(0, 0, 0, 0);
layout->addWidget(content, 0, 0);
layout->addWidget(toolbar, 0, 0, Qt::AlignTop);
```

That handles resizing automatically, but you still need the manual inset (3.4) and the
bar-height computation.

### 3.4 Insetting the content so the first row stays visible

The viewport now extends under the bar, so row 0 would be hidden by it. The fix is to add
headroom inside the scrollable content, *not* to shrink the viewport:

- `QAbstractScrollArea::setViewportMargins(0, H, 0, 0)` is the wrong tool: it moves the
  viewport down, so the content no longer goes under the overlay.
- In Dolphin, `KItemListView::setTopOverlayInset(H)` adds the inset to the layouter's header
  height. Items start at `H`, but the scroll range also grows by `H`, so items can still be
  scrolled under the bar and the last item stays reachable. The details header is moved down
  by the same amount.
- For a stock `QAbstractItemView`, the equivalent options are a proxy model or delegate that
  reserves space at the start of the content, or a small subclass that offsets item
  rectangles and the scroll range. Document the inset as part of the view's API so other
  widgets can query it.

Watch out for the places that assume the header starts at y = 0: hit testing, page-step
size, `scrollToItem`, and "is the item on screen" checks all need the inset added.

---

## 4. Frosting a header inside a graphics-view based item view

The details-view column header ("Name / Size / Modified") is a `QGraphicsWidget` with a high
z-value inside the view's scene: it stays fixed while rows scroll underneath it. Extending
the toolbar's backdrop over it does **not** work, because the backdrop is a sibling of the
whole view above it in widget stacking order; the header text would be painted below the
glass and disappear.

The reliable approach is to make the header paint its own glass:

1. Keep a cached `QImage m_backdrop` in the header item.
2. Regenerate it on a 16 ms coalesced timer from the content strip *below* the header:
   `view->viewport()->grab(rect)` mapped through `QGraphicsView::mapFromScene()`. Do **not**
   call `QGraphicsScene::render()` from inside an item's `paint()`: item widgets can assume
   a non-null viewport widget (Dolphin's `KItemListWidget::paint()` calls `widget->hasFocus()` and
   crashes on `nullptr`), and re-entering the scene from its own paint is fragile.
3. In `paint()`, draw the cached image first, then draw the normal header chrome with
   `painter->setOpacity(0.75)` so the glass shows through. Text, separators, sort indicators
   and hover/pressed states are preserved.

Note that a style's `CE_Header` drawing ignores a transparent palette (Fusion fills an opaque
gradient no matter what `QPalette::Button` is), which is why the opacity trick is used
instead of trying to make the header background transparent.

Enable this only when the header is actually overlaid (inset > 0), so embedded views keep
their standard header.

---

## 5. Checklist and pitfalls

- [ ] **No recursion.** Never grab an ancestor of the overlay. Grab only the content widget.
- [ ] **Qt 6 update requests go to the top-level window.** Do not build invalidation on
      `UpdateRequest` of child widgets.
- [ ] **Map to non-ancestors through global coordinates.**
- [ ] **Device pixels everywhere**, radius scaled by DPR.
- [ ] **Coalesce** all refreshes and geometry updates with single-shot timers.
- [ ] **Hide the overlay cleanly**: reset content insets when the bar is hidden.
- [ ] **Re-overlay after KXmlGui (or any framework) re-adds the widget** to its layout.
- [ ] **Clamp** the bar position for tiny windows.
- [ ] **Mouse transparency** on the backdrop, or the overlay's background stops being clickable.
- [ ] **Translucent window backgrounds** (`WA_TranslucentBackground`) need an opaque base color
      under the glass; compose the snapshot over `QPalette::Window` first.
- [ ] **Avoid feedback loops**: a refresh that triggers another refresh. Cache, compare
      geometry before setting it, and only react to content signals.
- [ ] **Testing**: run offscreen (`QT_QPA_PLATFORM=offscreen`), grab the window to a PNG and
      inspect it; assert structural relations (first item top >= toolbar height, toolbar
      below the tab bar) rather than exact pixels, which depend on the style.

---

## 6. Lifting it into another app

Copy these two files and adjust their includes:

- `src/kitemviews/private/kfrostedglass.{h,cpp}`: pure Qt Widgets. Replace
  `DOLPHIN_EXPORT` with nothing (or your own export macro) and keep the `KFrostedGlass`
  namespace, or rename it.
- `src/frostedbackdrop.{h,cpp}`: depends only on `kfrostedglass.h`.

Then:

```cpp
// 1. An overlay widget that floats over the content.
auto *bar = new QToolBar(central);
bar->setMovable(false);

// 2. A glass backdrop filling it.
auto *backdrop = new FrostedBackdrop(contentWidget, bar);
backdrop->setGeometry(bar->rect());
backdrop->lower();

// 3. Refresh it whenever the content changes.
connect(contentWidget, &Content::contentChanged, backdrop, &FrostedBackdrop::scheduleRefresh);

// 4. Keep the bar over the viewport and inset the content.
connect(central, &QWidget::resize /* and friends */, scheduleOverlayUpdate);
```

A minimal self-contained example (one file, no Dolphin dependencies beyond the two copied
files):

```cpp
#include "frostedbackdrop.h"

#include <QApplication>
#include <QListWidget>
#include <QMainWindow>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    QMainWindow window;
    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);

    auto *list = new QListWidget;
    for (int i = 0; i < 500; ++i) {
        list->addItem(QStringLiteral("Item %1").arg(i));
    }
    layout->addWidget(list);
    window.setCentralWidget(central);

    auto *bar = new QToolBar;
    bar->addAction(QStringLiteral("Floating"));
    bar->setParent(central);
    bar->setMovable(false);

    auto *backdrop = new FrostedBackdrop(list, bar);
    backdrop->setGeometry(bar->rect());
    backdrop->lower();

    // Refresh on scrolling and on model changes.
    QObject::connect(list->verticalScrollBar(), &QScrollBar::valueChanged, backdrop, &FrostedBackdrop::scheduleRefresh);

    // Keep the bar on top of the list, and inset the list's content.
    auto reposition = [&] {
        bar->resize(central->width(), bar->sizeHint().height());
        bar->raise();
        backdrop->setGeometry(bar->rect());
        list->setViewportMargins(0, 0, 0, 0); // see section 3.4 for the real inset
    };
    QObject::connect(central, &QWidget::resize, reposition); // use a coalescing timer in real code
    reposition();

    window.resize(800, 600);
    window.show();
    return app.exec();
}
```

For a `QListWidget`, the inset in step 4 needs a delegate or model-level spacer (section
3.4); Dolphin's `KItemListView` already has `setTopOverlayInset()` for this.

---

## 7. Where things live in this repository

- `src/kitemviews/private/kfrostedglass.{h,cpp}`: glass rendering.
- `src/frostedbackdrop.{h,cpp}`: reusable backdrop widget.
- `src/dolphinmainwindow.cpp`: `overlayToolBar()`, `updateToolBarOverlay()`.
- `src/kitemviews/kitemlistview.cpp`: `setTopOverlayInset()` and the header offset.
- `src/kitemviews/private/kitemlistheaderwidget.cpp`: frosted column header.
- `src/views/dolphinview.cpp`: `contentChanged()` aggregation for the main view and column panes.
