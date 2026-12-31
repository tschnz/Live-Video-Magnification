#pragma once

#include <QDialog>
#include <QString>

#include "export/ExportTypes.hpp"

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace livim {

class MagnificationControls;
class SegmentedControl;
class ToggleSwitch;

class ExportSettingsDialog : public QDialog {
    Q_OBJECT
public:
    struct Seed {
        MagnificationParams magnification;
        PipelineMode        pipeline = PipelineMode::Cpu;
        bool                grayscale = false;
        bool                grayscaleAvailable = true;
        PreprocessParams    preprocess;
        int                 maxLevels = 0;     // 0 = unknown
        double              fileFpsDefault = 30.0;
        bool                isCamera = false;
        int                 frameCount = 0;
        int                 inFrame = 0;
        int                 outFrame = -1;     // -1 = to the end
        QString             sourcePath;        // must not be overwritten; empty for a camera
        QString             suggestedBaseName; // without extension
    };

    explicit ExportSettingsDialog(const Seed& seed, QWidget* parent = nullptr);

    ExportRequest request() const { return request_; } // valid once exec() returned Accepted

private:
    void browse();
    void syncOverlayEnabled();
    void updateApplyEnabled();
    void accept() override;

    Seed          seed_;
    ExportRequest request_;

    MagnificationControls* magControls_ = nullptr;
    SegmentedControl* pipelineSeg_ = nullptr;
    ToggleSwitch*     grayscaleSwitch_ = nullptr;
    ToggleSwitch*     useRoiSwitch_ = nullptr;
    SegmentedControl* resolutionSeg_ = nullptr;
    QDoubleSpinBox*   fileFpsSpin_ = nullptr;
    QComboBox*        splitCombo_ = nullptr;
    ToggleSwitch*     overlaySwitch_ = nullptr;   // split modes only
    QComboBox*        formatCombo_ = nullptr;
    QSpinBox*         startSpin_ = nullptr; // files only
    QSpinBox*         endSpin_ = nullptr;
    QLineEdit*        pathEdit_ = nullptr;
    QPushButton*      applyButton_ = nullptr;
};

} // namespace livim
