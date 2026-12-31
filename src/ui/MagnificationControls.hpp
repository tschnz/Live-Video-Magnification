#pragma once

#include <QWidget>

#include "processing/IProcessor.hpp"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace livim {

class SliderRow;
class RangeSlider;

// Shared by the processing panel and the export dialog.
class MagnificationControls : public QWidget {
    Q_OBJECT
public:
    explicit MagnificationControls(QWidget* parent = nullptr);

    // Emits nothing.
    void setParams(const MagnificationParams& params);

    MagnificationParams collectParams() const;

    // Limits the levels to what the frame size supports. Emits.
    void setMaxLevels(int maxLevels);

    // Limits the frequencies to Nyquist. Emits.
    void setCaptureFps(double fps);

    // Hides the chroma attenuation, which has no effect on grayscale. Emits nothing.
    void setGrayscale(bool on);

signals:
    void magnificationChanged(MagnificationParams params);

private:
    void buildUi();
    void configureModeUi(MagnificationMode mode);
    void applyModeDefaults(MagnificationMode mode);
    void onSettingChanged();
    void refreshFreqReadouts();

    QComboBox*      magModeCombo_ = nullptr;
    SliderRow*      amplificationSlider_ = nullptr;
    SliderRow*      wavelengthSlider_ = nullptr;
    RangeSlider*    freqSlider_ = nullptr;
    QLineEdit*      lowFreqEdit_ = nullptr;
    QLineEdit*      highFreqEdit_ = nullptr;
    QLabel*         lowBpmLabel_ = nullptr;
    QLabel*         highBpmLabel_ = nullptr;
    SliderRow*      chromSlider_ = nullptr;
    SliderRow*      levelsSlider_ = nullptr;
    QDoubleSpinBox* captureFpsSpin_ = nullptr;
    QPushButton*    resetButton_ = nullptr;

    // One row per parameter, hidden in modes that don't use it.
    QWidget* ampRow_ = nullptr;
    QWidget* wavelengthRow_ = nullptr;
    QWidget* freqRow_ = nullptr;
    QWidget* chromRow_ = nullptr;
    QWidget* levelsRow_ = nullptr;

    bool updating_ = false;  // suppresses signals while setting widgets
    int  maxLevels_ = 0;     // 0 = unknown
    bool grayscale_ = false;
};

} // namespace livim
