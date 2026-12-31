#pragma once

#include <QString>
#include <QWidget>

#include "processing/IProcessor.hpp"

class QEvent;
class QGroupBox;
class QPushButton;

namespace livim {

class MagnificationControls;
class SegmentedControl;
class ToggleSwitch;

class ProcessingPanel : public QWidget {
    Q_OBJECT
public:
    explicit ProcessingPanel(QWidget* parent = nullptr);

    // Switches to the CPU engine. Emits nothing.
    void setGpuUnavailable(const QString& reason);
    void setGrayscaleAvailable(bool available);

    // Limits the levels to what the frame size supports.
    void setMaxLevels(int maxLevels);

    // Limits the frequencies to Nyquist.
    void setCaptureFps(double fps);

    void setRoiActive(bool active);

    // What a drag on the video does. None if neither ROI button is on.
    RoiMode roiTool() const;

    // Turns both ROI buttons off. Emits nothing.
    void clearRoiTool();

signals:
    void pipelineModeChanged(PipelineMode mode);
    void grayscaleToggled(bool enabled);
    void magnificationChanged(MagnificationParams params);
    void downscaleChanged(int divisor); // 1 / 2 / 4 / 8
    void roiToolChanged(RoiMode tool);
    void roiResetRequested();

protected:
    void changeEvent(QEvent* event) override;

private:
    void refreshIcons();
    void onRoiToolToggled(QPushButton* other, bool on);

    SegmentedControl* pipelineSeg_ = nullptr;
    ToggleSwitch*     grayscaleSwitch_ = nullptr;
    SegmentedControl* resolutionSeg_ = nullptr;
    QPushButton*      cropRoiButton_ = nullptr;
    QPushButton*      processRoiButton_ = nullptr;
    QPushButton*      roiResetButton_ = nullptr;

    QGroupBox*             magGroup_ = nullptr;
    MagnificationControls* magControls_ = nullptr;
};

} // namespace livim
