#pragma once

#include <QString>
#include <QWidget>

class QLabel;
class QSlider;

namespace livim {

// A slider for double values. valueChanged() fires only on user input.
class SliderRow : public QWidget {
    Q_OBJECT
public:
    explicit SliderRow(QWidget* parent = nullptr);

    void   setRange(double min, double max);
    void   setSingleStep(double step);
    void   setDecimals(int decimals);
    void   setSuffix(const QString& suffix); // appended verbatim, e.g. " Hz"
    void   setValue(double v);          // emits nothing
    void   setValueUser(double v);      // emits valueChanged on a change
    double value() const { return value_; }

    void   setReadoutVisible(bool visible);
    QString text() const;               // with suffix

signals:
    void valueChanged(double v);
    void textChanged(const QString& text); // also fires on setValue()

private:
    void rebuildSlider();
    void onSliderMoved(int tick);
    void updateReadout();

    QSlider* slider_ = nullptr;
    QLabel*  readout_ = nullptr;

    double  min_ = 0.0;
    double  max_ = 100.0;
    double  step_ = 1.0;
    int     decimals_ = 0;
    QString suffix_;
    double  value_ = 0.0;
    bool    updating_ = false; // suppresses signals while setting the slider
};

} // namespace livim
