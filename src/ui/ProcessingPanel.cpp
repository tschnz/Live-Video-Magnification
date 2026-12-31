#include "ui/ProcessingPanel.hpp"

#include <algorithm>

#include <QColor>
#include <QEvent>
#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "core/GpuSupport.hpp"
#include "ui/Icons.hpp"
#include "ui/MagnificationControls.hpp"
#include "ui/SegmentedControl.hpp"
#include "ui/Theme.hpp"
#include "ui/ToggleSwitch.hpp"

namespace livim {
namespace {

QLabel* fieldLabel(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setObjectName("fieldLabel");
    return l;
}

} // namespace

ProcessingPanel::ProcessingPanel(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(284); // fits the ROI buttons
    setMaximumWidth(440);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(metrics::space4, metrics::space4, metrics::space4, metrics::space4);
    layout->setSpacing(metrics::space3);

    auto* title = new QLabel("Processing", this);
    QFont titleFont = title->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() + 1.0);
    title->setFont(titleFont);
    layout->addWidget(title);

    layout->addWidget(fieldLabel("Engine", this));
    pipelineSeg_ = new SegmentedControl(this);
    pipelineSeg_->addSegment("CPU");
    pipelineSeg_->addSegment("GPU");
    if (const char* why = gpuUnavailableReason()) {
        setGpuUnavailable(why);
    } else {
        pipelineSeg_->setCurrentIndex(1);
        pipelineSeg_->setToolTip("Run the magnification on the CPU or the GPU.");
    }
    layout->addWidget(pipelineSeg_);

    layout->addWidget(fieldLabel("Resolution", this));
    resolutionSeg_ = new SegmentedControl(this);
    // Must match kDivisors.
    resolutionSeg_->addSegment("1/1");
    resolutionSeg_->addSegment("1/2");
    resolutionSeg_->addSegment("1/4");
    resolutionSeg_->addSegment("1/8");
    resolutionSeg_->setToolTip(
        "Process at a fraction of the source resolution. Lower means far less work, so the "
        "magnification can keep up with the source frame rate. The view is shown at the processed "
        "resolution.");
    layout->addWidget(resolutionSeg_);

    cropRoiButton_ = new QPushButton("Crop ROI", this);
    cropRoiButton_->setToolTip("Drag a rectangle on the video to show and magnify only that region. "
                               "Drag again to zoom in further.");
    processRoiButton_ = new QPushButton("Process ROI", this);
    processRoiButton_->setToolTip("Drag a rectangle on the video to magnify only that region. The rest of "
                                  "the picture stays unprocessed.");
    roiResetButton_ = new QPushButton(this);
    roiResetButton_->setToolTip("Reset ROI");
    roiResetButton_->setAccessibleName("Reset ROI");
    roiResetButton_->setEnabled(false);
    auto* roiRow = new QWidget(this);
    auto* roiRowLayout = new QHBoxLayout(roiRow);
    roiRowLayout->setContentsMargins(0, 0, 0, 0);
    roiRowLayout->setSpacing(metrics::space2);
    for (QPushButton* button : {cropRoiButton_, processRoiButton_, roiResetButton_}) {
        button->setProperty("compact", true);
        button->setIconSize(QSize(16, 16));
        button->setCheckable(button != roiResetButton_);
        roiRowLayout->addWidget(button, button != roiResetButton_ ? 1 : 0);
    }
    layout->addWidget(roiRow);

    auto* grayRow = new QWidget(this);
    auto* grayLayout = new QHBoxLayout(grayRow);
    grayLayout->setContentsMargins(0, 0, 0, 0);
    grayLayout->addWidget(new QLabel("Grayscale", grayRow));
    grayLayout->addStretch(1);
    grayscaleSwitch_ = new ToggleSwitch(grayRow);
    grayscaleSwitch_->setToolTip("Convert the incoming image to a single-channel grayscale texture.");
    grayLayout->addWidget(grayscaleSwitch_);
    layout->addWidget(grayRow);

    magGroup_ = new QGroupBox("Magnification", this);
    auto* magLayout = new QVBoxLayout(magGroup_);
    magLayout->setContentsMargins(metrics::space2, metrics::space2, metrics::space2, metrics::space2);
    magLayout->setSpacing(metrics::space2);
    magControls_ = new MagnificationControls(magGroup_);
    magLayout->addWidget(magControls_);
    layout->addWidget(magGroup_);

    layout->addStretch(1);

    refreshIcons();

    connect(pipelineSeg_, &SegmentedControl::currentIndexChanged, this, [this](int index) {
        emit pipelineModeChanged(index == 1 ? PipelineMode::Gpu : PipelineMode::Cpu);
    });
    connect(grayscaleSwitch_, &ToggleSwitch::toggled, this, &ProcessingPanel::grayscaleToggled);
    connect(grayscaleSwitch_, &ToggleSwitch::toggled, magControls_, &MagnificationControls::setGrayscale);
    connect(resolutionSeg_, &SegmentedControl::currentIndexChanged, this, [this](int index) {
        static constexpr int kDivisors[] = {1, 2, 4, 8};
        emit downscaleChanged(kDivisors[std::clamp(index, 0, 3)]);
    });
    connect(cropRoiButton_, &QPushButton::toggled, this,
            [this](bool on) { onRoiToolToggled(processRoiButton_, on); });
    connect(processRoiButton_, &QPushButton::toggled, this,
            [this](bool on) { onRoiToolToggled(cropRoiButton_, on); });
    connect(roiResetButton_, &QPushButton::clicked, this, &ProcessingPanel::roiResetRequested);

    connect(magControls_, &MagnificationControls::magnificationChanged, this,
            &ProcessingPanel::magnificationChanged);
}

void ProcessingPanel::refreshIcons() {
    const QColor c = palette().color(QPalette::ButtonText);
    const QColor checked = palette().color(QPalette::HighlightedText);
    const auto toggleIcon = [&](QIcon (*draw)(const QColor&, int)) {
        QIcon icon = draw(c, 16);
        icon.addPixmap(draw(checked, 16).pixmap(16), QIcon::Normal, QIcon::On);
        return icon;
    };
    cropRoiButton_->setIcon(toggleIcon(icons::cropRoi));
    processRoiButton_->setIcon(toggleIcon(icons::processRoi));
    roiResetButton_->setIcon(icons::reset(c, 16));
}

void ProcessingPanel::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) refreshIcons();
}

void ProcessingPanel::setGpuUnavailable(const QString& reason) {
    const QSignalBlocker block(*pipelineSeg_);
    pipelineSeg_->setCurrentIndex(0);
    pipelineSeg_->setEnabled(false);
    pipelineSeg_->setToolTip(QString("GPU unavailable: %1.").arg(reason));
}

void ProcessingPanel::setGrayscaleAvailable(bool available) {
    if (grayscaleSwitch_->isEnabled() == available) return;
    grayscaleSwitch_->setEnabled(available);
    grayscaleSwitch_->setToolTip(
        available ? "Convert the incoming image to a single-channel grayscale texture."
                  : "The source already delivers a single channel — nothing to convert.");
}

void ProcessingPanel::setRoiActive(bool active) {
    roiResetButton_->setEnabled(active);
}

RoiMode ProcessingPanel::roiTool() const {
    if (cropRoiButton_->isChecked()) return RoiMode::Crop;
    if (processRoiButton_->isChecked()) return RoiMode::Process;
    return RoiMode::None;
}

void ProcessingPanel::clearRoiTool() {
    for (QPushButton* button : {cropRoiButton_, processRoiButton_}) {
        const QSignalBlocker block(*button);
        button->setChecked(false);
    }
}

void ProcessingPanel::onRoiToolToggled(QPushButton* other, bool on) {
    if (on) {
        const QSignalBlocker block(*other);
        other->setChecked(false);
    }
    emit roiToolChanged(roiTool());
}

void ProcessingPanel::setMaxLevels(int maxLevels) {
    magControls_->setMaxLevels(maxLevels);
}

void ProcessingPanel::setCaptureFps(double fps) {
    magControls_->setCaptureFps(fps);
}

} // namespace livim
