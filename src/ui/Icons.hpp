#pragma once

// Drawn with QPainter to avoid a dependency on QtSvg.

#include <QColor>
#include <QIcon>

namespace livim::icons {

QIcon openFile(const QColor& color, int px = 18);
QIcon camera(const QColor& color, int px = 18);
QIcon exportArrow(const QColor& color, int px = 18);
QIcon play(const QColor& color, int px = 18);
QIcon pause(const QColor& color, int px = 18);
QIcon stop(const QColor& color, int px = 18);
QIcon loop(const QColor& color, int px = 18);
QIcon cropRoi(const QColor& color, int px = 18);
QIcon processRoi(const QColor& color, int px = 18);
QIcon reset(const QColor& color, int px = 18);
QIcon fullscreen(const QColor& color, int px = 18);
QIcon sliders(const QColor& color, int px = 18);
QIcon sun(const QColor& color, int px = 18);
QIcon moon(const QColor& color, int px = 18);

} // namespace livim::icons
