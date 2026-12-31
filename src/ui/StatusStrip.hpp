#pragma once

#include <QFont>
#include <QString>
#include <QWidget>

#include "core/Instrumentation.hpp"
#include "ui/StatusHealth.hpp"

class QLabel;
class QDoubleSpinBox;

namespace livim {

class StatusStrip : public QWidget {
    Q_OBJECT
public:
    explicit StatusStrip(QWidget* parent = nullptr);

    // A camera ignores targetFps. `advice` is shown when processing falls behind.
    void setStats(const StatsSnapshot& s, double targetFps, bool hasSource, bool cameraSource,
                  const QString& advice);

    // Emits nothing.
    void setPlaybackFps(double fps);

    // Stays until replaced. An empty text hides it.
    void setNotice(const QString& text);

signals:
    void playbackFpsChanged(double fps);

private:
    using Health = statushealth::Health;

    struct Cell {
        QWidget* root = nullptr;
        QLabel*  dot = nullptr;
        QLabel*  value = nullptr;
    };

    void        setCell(Cell& c, Health h, const QString& value);
    static void applyState(QWidget* w, Health h); // through the QSS property `state`

    QFont captionFont_;
    QFont valueFont_;

    Cell            speed_;
    QDoubleSpinBox* playbackSpin_ = nullptr; // files only
    QLabel*         reported_ = nullptr;     // cameras only
    QLabel*         slash_ = nullptr;

    QLabel* hint_ = nullptr;
    QLabel* notice_ = nullptr;
};

} // namespace livim
