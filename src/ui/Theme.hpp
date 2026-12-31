#pragma once

#include <QColor>
#include <QString>

class QApplication;

namespace livim {

enum class ColorScheme { Dark, Light };

// Every color in the UI comes from here.
struct ThemePalette {
    QColor bg;        // window
    QColor surface;   // toolbar and panels
    QColor surface2;  // transport bar, sunken rows
    QColor raised;    // default buttons
    QColor line;      // borders and separators
    QColor text;
    QColor dim;       // secondary text
    QColor faint;     // tertiary and disabled text
    QColor field;     // text input background
    QColor accent;
    QColor accent2;   // gradients only
    QColor accentInk; // text and icons on accent
    QColor ok;
    QColor danger;
};

namespace metrics {
inline constexpr int space1 = 4;
inline constexpr int space2 = 8;
inline constexpr int space3 = 12;
inline constexpr int space4 = 16;
inline constexpr int space5 = 24;
inline constexpr int radius = 8;
inline constexpr int radiusSmall = 6;
} // namespace metrics

namespace theme {

// t=0 -> a, t=1 -> b.
inline QColor mix(const QColor& a, const QColor& b, qreal t) {
    t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    const qreal u = 1.0 - t;
    return QColor(static_cast<int>(a.red() * u + b.red() * t),
                  static_cast<int>(a.green() * u + b.green() * t),
                  static_cast<int>(a.blue() * u + b.blue() * t),
                  static_cast<int>(a.alpha() * u + b.alpha() * t));
}

ThemePalette palette(ColorScheme scheme);

QString styleSheet(const ThemePalette& p);

void apply(QApplication& app, ColorScheme scheme);

// Light if the OS reports no preference.
ColorScheme systemScheme();

// The app follows the OS until overrideScheme() is called. Nothing is saved.
ColorScheme appliedScheme();
bool followingSystem();
void overrideScheme(QApplication& app, ColorScheme scheme);

} // namespace theme
} // namespace livim
