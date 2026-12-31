#include "ui/MainWindow.hpp"

#include <deque>
#include <memory>
#include <utility>

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QEvent>
#include <QFileDialog>
#include <QFont>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QPointer>
#include <QPushButton>
#include <QSizePolicy>
#include <QSplitter>
#include <QStackedWidget>
#include <QString>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include "app/Diagnostics.hpp"
#include "core/GpuSupport.hpp"
#include "export/BufferExportFrameSource.hpp"
#include "export/FileExportFrameSource.hpp"
#include "export/RecordingBuffer.hpp"
#include "ui/CameraControlsView.hpp"
#include "ui/CameraSelectDialog.hpp"
#include "ui/DisplayWidget.hpp"
#include "ui/ExportProgressDialog.hpp"
#include "ui/ExportSettingsDialog.hpp"
#include "ui/FileControlsView.hpp"
#include "ui/Icons.hpp"
#include "ui/ProcessingPanel.hpp"
#include "ui/StatusStrip.hpp"
#include "ui/Theme.hpp"
#include "ui/TimelineView.hpp"
#include "ui/ToggleSwitch.hpp"

#include <QColor>
#include <QPalette>

namespace livim {
namespace {
// Recordings are kept in RAM.
constexpr std::size_t kRecordingCapBytes = 8ULL * 1024 * 1024 * 1024;

constexpr int kStatsPerLogLine = 40; // one line every 10 s

void showFailure(QWidget* parent, const QString& title, const QString& text) {
    QMessageBox box(QMessageBox::Warning, title, text, QMessageBox::Ok, parent);
    QPushButton* openLogs = nullptr;
    if (!logFilePath().isEmpty()) openLogs = box.addButton("Open log folder", QMessageBox::ActionRole);
    box.exec();
    if (openLogs && box.clickedButton() == openLogs)
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(logFilePath()).path()));
}
} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("LiViM");

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* tb = new QToolBar("Main", this);
    tb->setObjectName("mainToolBar");
    tb->setMovable(false);
    tb->setFloatable(false);
    addToolBar(Qt::TopToolBarArea, tb);
    topBar_ = tb;

    openFileBtn_ = new QPushButton("Open File", tb);
    openCamBtn_ = new QPushButton("Open Camera", tb);
    exportButton_ = new QPushButton("Export…", tb);
    exportButton_->setEnabled(false);
    exportButton_->setProperty("accent", true);
    exportButton_->setToolTip("Render the magnified video to a file with the chosen settings.");

    QFont toolbarCapFont = tb->font();
    toolbarCapFont.setPointSizeF(toolbarCapFont.pointSizeF() * 0.80);
    toolbarCapFont.setCapitalization(QFont::AllUppercase);
    toolbarCapFont.setLetterSpacing(QFont::PercentageSpacing, 106.0);
    toolbarCapFont.setWeight(QFont::DemiBold);

    auto* displayCaption = new QLabel("Display", tb);
    displayCaption->setObjectName("toolbarCaption");
    displayCaption->setFont(toolbarCapFont);

    auto* viewModeCombo = new QComboBox(tb);
    viewModeCombo->setFont(toolbarCapFont);
    // Must match DisplayWidget::ViewMode.
    viewModeCombo->addItem("Processed");
    viewModeCombo->addItem("Original");
    viewModeCombo->addItem("Side-by-Side");
    viewModeCombo->addItem("Top-and-Bottom");
    viewModeCombo->setToolTip(
        "Choose what the video area shows. Side-by-side / top-and-bottom show the original and the "
        "processed frame together, synced; ROI selection works in either pane.");

    inspectorToggleBtn_ = new QPushButton("Settings", tb);
    inspectorToggleBtn_->setCheckable(true);
    inspectorToggleBtn_->setChecked(true);
    inspectorToggleBtn_->setToolTip("Show or hide the settings panel.");

    fullscreenBtn_ = new QPushButton("Fullscreen", tb);
    fullscreenBtn_->setToolTip("Show the video fullscreen. Press Esc or F11 to exit.");

    themeToggleBtn_ = new QPushButton(tb);

    for (QPushButton* b :
         {openFileBtn_, openCamBtn_, exportButton_, inspectorToggleBtn_, fullscreenBtn_, themeToggleBtn_})
        b->setIconSize(QSize(16, 16));

    // Shrinking the buttons instead would clip their text.
    viewModeCombo->setFixedHeight(openFileBtn_->sizeHint().height());

    loopControls_ = new QWidget(central);
    auto* loopLayout = new QHBoxLayout(loopControls_);
    loopLayout->setContentsMargins(0, 0, 0, 0);
    loopLayout->setSpacing(6);
    loopSwitch_ = new ToggleSwitch(loopControls_);
    loopSwitch_->setToolTip("Loop playback");
    loopLayout->addWidget(new QLabel("Loop", loopControls_));
    loopLayout->addWidget(loopSwitch_);
    loopControls_->setVisible(false);

    tb->addWidget(openFileBtn_);
    tb->addWidget(openCamBtn_);
    tb->addWidget(exportButton_);
    tb->addSeparator();
    tb->addWidget(displayCaption);
    tb->addWidget(viewModeCombo);
    tb->addWidget(fullscreenBtn_);
    auto* tbSpacer = new QWidget(tb);
    tbSpacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(tbSpacer);
    tb->addWidget(inspectorToggleBtn_);
    tb->addWidget(themeToggleBtn_);

    display_ = new DisplayWidget(central);
    display_->setMinimumSize(640, 360);
    // Esc and F11 bubble up from here to keyPressEvent(). In fullscreen this is the visible widget.
    display_->setFocusPolicy(Qt::StrongFocus);

    processingPanel_ = new ProcessingPanel(central);

    fileControls_ = new FileControlsView(central);
    cameraControls_ = new CameraControlsView(central);

    controlsStack_ = new QStackedWidget(central);
    controlsStack_->addWidget(new QWidget(central)); // empty until a source is open
    controlsStack_->addWidget(fileControls_);
    controlsStack_->addWidget(cameraControls_);
    controlsStack_->setCurrentIndex(0);
    // Keeps Play/Pause in place whichever page is shown.
    controlsStack_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);

    timeline_ = new TimelineView(central);
    timeline_->setVisible(false);

    // Keeps the controls on the left when a camera hides the timeline.
    auto* timelineContainer = new QWidget(central);
    auto* timelineContainerLayout = new QHBoxLayout(timelineContainer);
    timelineContainerLayout->setContentsMargins(0, 0, 0, 0);
    timelineContainerLayout->addWidget(timeline_, 1);

    transportBar_ = new QWidget(central);
    auto* transportBar = transportBar_;
    auto* transportLayout = new QHBoxLayout(transportBar);
    transportLayout->setContentsMargins(6, 4, 6, 4);
    transportLayout->setSpacing(8);
    transportLayout->addWidget(controlsStack_);
    transportLayout->addWidget(timelineContainer, 1);
    transportLayout->addWidget(loopControls_);

    statusStrip_ = new StatusStrip(central);

    auto* splitter = new QSplitter(Qt::Horizontal, central);
    splitter->setObjectName("mainSplitter");
    splitter->addWidget(display_);
    splitter->addWidget(processingPanel_);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    splitter->setCollapsible(0, false);
    splitter->setCollapsible(1, true);
    splitter->setHandleWidth(1);
    splitter->setSizes({1000, 300});

    layout->addWidget(splitter, 1);
    layout->addWidget(transportBar_);
    layout->addWidget(statusStrip_);
    setCentralWidget(central);

    controller_.bindRenderer(display_);
    display_->setInstrumentation(controller_.instrumentation());

    connect(openFileBtn_, &QPushButton::clicked, this, &MainWindow::onOpenFile);
    connect(openCamBtn_, &QPushButton::clicked, this, &MainWindow::onOpenCamera);
    connect(exportButton_, &QPushButton::clicked, this, &MainWindow::onExport);
    connect(viewModeCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
        const auto mode = static_cast<DisplayWidget::ViewMode>(index);
        display_->setViewMode(mode);
        controller_.setMagnificationActive(mode != DisplayWidget::ViewMode::Original);
    });
    connect(fullscreenBtn_, &QPushButton::clicked, this, [this] { setFullscreen(!isFullScreen()); });
    connect(inspectorToggleBtn_, &QPushButton::toggled, this,
            [this](bool on) { processingPanel_->setVisible(on); });
    connect(themeToggleBtn_, &QPushButton::clicked, this, [] {
        const auto next = theme::appliedScheme() == ColorScheme::Dark ? ColorScheme::Light
                                                                      : ColorScheme::Dark;
        // The icons follow through changeEvent().
        theme::overrideScheme(*static_cast<QApplication*>(QApplication::instance()), next);
    });

    refreshToolbarIcons();

    connect(statusStrip_, &StatusStrip::playbackFpsChanged, this, [this](double v) {
        controller_.setPlaybackFps(v);
        timeline_->setFps(v);
    });

    connect(loopSwitch_, &ToggleSwitch::toggled, this, [this](bool on) { controller_.setLoop(on); });

    for (SourceControlsView* v : {static_cast<SourceControlsView*>(fileControls_),
                                  static_cast<SourceControlsView*>(cameraControls_)}) {
        connect(v, &SourceControlsView::playPauseRequested, this, &MainWindow::onPlayPause);
        connect(v, &SourceControlsView::stopRequested, this, &MainWindow::onStop);
    }

    connect(processingPanel_, &ProcessingPanel::pipelineModeChanged, this,
            [this](PipelineMode mode) { controller_.setPipelineMode(mode); });
    connect(processingPanel_, &ProcessingPanel::grayscaleToggled, this,
            [this](bool on) { controller_.setGrayscale(on); });
    connect(processingPanel_, &ProcessingPanel::magnificationChanged, this,
            [this](MagnificationParams p) { controller_.setMagnification(p); });

    connect(processingPanel_, &ProcessingPanel::downscaleChanged, this,
            [this](int divisor) { controller_.setDownscale(divisor); });
    connect(processingPanel_, &ProcessingPanel::roiToolChanged, this, [this](RoiMode tool) {
        display_->setRoiDrawingEnabled(tool != RoiMode::None);
        if (tool != RoiMode::None) controller_.setRoiMode(tool);
    });
    connect(processingPanel_, &ProcessingPanel::roiResetRequested, this, [this] { resetRoi(); });

    // The tool stays armed, so the user can zoom into a crop or redraw the region.
    connect(display_, &DisplayWidget::roiSelected, this,
            [this](float x, float y, float w, float h) {
                controller_.setRoi(processingPanel_->roiTool(), x, y, w, h);
                processingPanel_->setRoiActive(true);
            });

    connect(timeline_, &TimelineView::seekRequested, this,
            [this](std::int64_t frame) { controller_.seekFrame(frame); });
    connect(timeline_, &TimelineView::inOutChanged, this,
            [this](std::int64_t in, std::int64_t out) { controller_.setInOut(in, out); });

    connect(timeline_, &TimelineView::scrubStarted, this, [this] {
        scrubActive_ = true;
        scrubResume_ = controller_.isPlaying(); // before pausing
        controller_.pause();
        updatePlayPauseButton();
    });
    connect(timeline_, &TimelineView::scrubFinished, this, [this] {
        scrubActive_ = false;
        if (scrubResume_) play();
        scrubResume_ = false;
        updatePlayPauseButton();
    });

    statsTimer_ = new QTimer(this);
    statsTimer_->setInterval(250);
    connect(statsTimer_, &QTimer::timeout, this, &MainWindow::refreshStats);
    statsTimer_->start();

    timelineTimer_ = new QTimer(this);
    timelineTimer_->setInterval(60);
    connect(timelineTimer_, &QTimer::timeout, this, [this] {
        if (!timeline_->isVisible()) return;
        timeline_->setFrameCount(controller_.frameCount());
        if (controller_.isPlaying())
            timeline_->setPlayheadFrame(controller_.currentFrame());
        else if (controller_.atEnd())
            timeline_->setPlayheadFrame(controller_.currentFrame());
    });
    timelineTimer_->start();

    exportTimer_ = new QTimer(this);
    exportTimer_->setInterval(100);
    connect(exportTimer_, &QTimer::timeout, this, &MainWindow::pollExport);
}

void MainWindow::showControls(SourceControlsView* view) {
    activeControls_ = view;
    controlsStack_->setCurrentWidget(view ? static_cast<QWidget*>(view)
                                          : controlsStack_->widget(0));
    const bool isFile = (view == static_cast<SourceControlsView*>(fileControls_));
    timeline_->setVisible(isFile);
    if (timeline_->isVisible()) {
        timeline_->setFps(controller_.playbackFps());
        timeline_->setFrameCount(controller_.frameCount());
        timeline_->setInOut(0, -1); // the whole clip
        timeline_->setPlayheadFrame(controller_.currentFrame());
    }
    loopControls_->setVisible(isFile);
    if (isFile) syncFpsControls();

    processingPanel_->setGrayscaleAvailable(controller_.sourceChannels() != 1);

    // Also limits the frequencies to Nyquist.
    processingPanel_->setCaptureFps(controller_.reportedFps());
    processingPanel_->setMaxLevels(controller_.maxPyramidLevels());

    updatePlayPauseButton();
}

void MainWindow::closeSourceUi() {
    sourceOpen_ = false;
    display_->setNoSourceHintVisible(true);
    currentFilePath_.clear();
    activeControls_ = nullptr;
    controlsStack_->setCurrentIndex(0);
    timeline_->setVisible(false);
    loopControls_->setVisible(false);
    exportButton_->setEnabled(false);
    resetRoi();
}

void MainWindow::play() {
    QString notice;
    if (!controller_.play())
        notice = sourceKind_ == SourceKind::Camera
                     ? QStringLiteral("Camera not found. Reconnect it and press Play.")
                     : QStringLiteral("File not found. Open it again.");
    statusStrip_->setNotice(notice);
    cameraLostShown_ = false;
    updatePlayPauseButton();
}

void MainWindow::checkDevices() {
    if (controller_.pipelineMode() == PipelineMode::Gpu) {
        if (const char* why = gpuUnavailableReason()) {
            controller_.setPipelineMode(PipelineMode::Cpu);
            processingPanel_->setGpuUnavailable(why);
            statusStrip_->setNotice("The GPU stopped working. Running on the CPU.");
        }
    }
    const bool lost = controller_.cameraLost();
    if (lost != cameraLostShown_)
        statusStrip_->setNotice(lost ? "The camera stopped sending frames. Press Play to reconnect."
                                     : QString());
    cameraLostShown_ = lost;
}

void MainWindow::syncFpsControls() {
    const double reported = controller_.reportedFps();
    if (reported > 0.0) {
        statusStrip_->setPlaybackFps(reported);
    } else {
        // statusStrip_->setPlaybackFps() emits nothing, so pass the value on explicitly.
        constexpr double kDefaultPlaybackFps = 30.0;
        statusStrip_->setPlaybackFps(kDefaultPlaybackFps);
        controller_.setPlaybackFps(kDefaultPlaybackFps);
        timeline_->setFps(kDefaultPlaybackFps);
    }
}

void MainWindow::showDemoFileChrome() {
    controlsStack_->setCurrentWidget(fileControls_);
    timeline_->setVisible(true);
    timeline_->setFps(30.0);
    timeline_->setFrameCount(300);
    timeline_->setInOut(0, -1);
    timeline_->setPlayheadFrame(90);
    loopControls_->setVisible(true);
    statusStrip_->setPlaybackFps(30.0);
    StatsSnapshot demo;
    demo.fps = 30.0;
    statusStrip_->setStats(demo, 30.0, true, false, QString());
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // The export thread still uses the controller.
    if (exportActive_) {
        QMessageBox::information(this, "Export in progress",
                                 "Please finish or abort the export before closing the window.");
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

// Only a request, which Wayland can refuse. changeEvent() updates the UI once it is granted.
void MainWindow::setFullscreen(bool on) {
    if (on) {
        if (exportActive_) return;
        if (isFullScreen()) return;
        wasMaximized_ = isMaximized();
        showFullScreen();
    } else {
        if (!isFullScreen()) return;
        if (wasMaximized_) showMaximized();
        else showNormal();
    }
}

void MainWindow::applyFullscreenUi(bool on) {
    if (fullscreen_ == on) return; // WindowStateChange can fire more than once
    fullscreen_ = on;

    if (on) {
        // The panel with the ROI buttons is about to be hidden. clearRoiTool() emits nothing.
        processingPanel_->clearRoiTool();
        display_->setRoiDrawingEnabled(false);
        display_->setFocus(); // receives Esc and F11
    }

    // A file stays scrubbable in fullscreen. Children hidden by showControls() stay hidden.
    const bool keepTransport = sourceOpen_ && sourceKind_ == SourceKind::File;
    topBar_->setVisible(!on);
    processingPanel_->setVisible(!on && inspectorToggleBtn_->isChecked());
    statusStrip_->setVisible(!on);
    transportBar_->setVisible(!on || keepTransport);
}

void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) applyFullscreenUi(isFullScreen());
    // The icons are tinted pixmaps.
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
        refreshToolbarIcons();
}

void MainWindow::refreshToolbarIcons() {
    if (!themeToggleBtn_) return; // a PaletteChange can arrive before the toolbar exists
    const QColor txt = palette().color(QPalette::ButtonText);
    const QColor ink = palette().color(QPalette::HighlightedText);
    openFileBtn_->setIcon(icons::openFile(txt, 16));
    openCamBtn_->setIcon(icons::camera(txt, 16));
    inspectorToggleBtn_->setIcon(icons::sliders(txt, 16));
    fullscreenBtn_->setIcon(icons::fullscreen(txt, 16));
    exportButton_->setIcon(icons::exportArrow(ink, 16));

    // Shows the scheme it switches to.
    const bool dark = theme::appliedScheme() == ColorScheme::Dark;
    themeToggleBtn_->setIcon(dark ? icons::sun(txt, 16) : icons::moon(txt, 16));
    themeToggleBtn_->setToolTip(dark ? "Switch to light appearance" : "Switch to dark appearance");
}

void MainWindow::keyPressEvent(QKeyEvent* event) {
    // A QShortcut would take Esc away from dialogs and spin boxes.
    if (!exportActive_) {
        if (event->key() == Qt::Key_F11) {
            setFullscreen(!isFullScreen());
            return;
        }
        if (event->key() == Qt::Key_Escape && isFullScreen()) {
            setFullscreen(false);
            return;
        }
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::resetRoi() {
    controller_.clearRoi();
    processingPanel_->setRoiActive(false);
    processingPanel_->clearRoiTool();
    display_->setRoiDrawingEnabled(false);
}

void MainWindow::onOpenFile() {
    if (exportActive_) return;
    const QString path = QFileDialog::getOpenFileName(
        this, "Open video file", QString(),
        "Video files (*.mp4 *.mov *.avi *.mkv *.webm);;All files (*.*)");
    if (path.isEmpty()) return;

    if (!controller_.openFile(path.toStdString())) {
        showFailure(this, "Open failed",
                    QString("Could not decode \"%1\". Convert it to H.264 and try again.")
                        .arg(QFileInfo(path).fileName()));
        return;
    }
    currentFilePath_ = path;
    sourceKind_ = SourceKind::File;
    sourceOpen_ = true;
    display_->setNoSourceHintVisible(false);
    resetRoi(); // the new source has another geometry
    exportButton_->setEnabled(true);
    play();
    showControls(fileControls_);
}

void MainWindow::onOpenCamera() {
    if (exportActive_) return;
    openCamBtn_->setEnabled(false); // until the user has answered the permission prompt
    requestCameraAccess([window = QPointer<MainWindow>(this)](bool granted) {
        if (!window) return;
        // Queued, because a dialog opened inside a main queue block would hold up that queue on macOS.
        QMetaObject::invokeMethod(window, [window, granted] {
            window->openCamBtn_->setEnabled(true);
            if (granted) {
                window->selectCamera();
                return;
            }
            QMessageBox::warning(window, "Camera access denied",
                                 "Allow LiViM under System Settings > Privacy & Security > Camera.");
        }, Qt::QueuedConnection);
    });
}

void MainWindow::selectCamera() {
    // The user may have started something else while the permission prompt was open.
    if (exportActive_ || QApplication::activeModalWidget()) return;
    CameraSelectDialog dlg(this);
    if (dlg.exec() != QDialog::Accepted) return;

    const CameraDevice& camera = dlg.selectedDevice();
    if (!controller_.openCamera(camera)) {
        showFailure(this, "Open failed",
                    QString("Could not open camera \"%1\".").arg(QString::fromStdString(camera.name)));
        if (!controller_.hasSource()) closeSourceUi();
        return;
    }
    currentFilePath_.clear();
    sourceKind_ = SourceKind::Camera;
    sourceOpen_ = true;
    display_->setNoSourceHintVisible(false);
    resetRoi(); // the new source has another geometry
    exportButton_->setEnabled(true);
    play();
    showControls(cameraControls_);
}

void MainWindow::onPlayPause() {
    if (controller_.isPlaying()) controller_.pause();
    else play();
    updatePlayPauseButton();
}

void MainWindow::onStop() {
    controller_.stop();
    timeline_->resetToStart();
    updatePlayPauseButton();
}

void MainWindow::updatePlayPauseButton() {
    if (!activeControls_) return;
    // Shows the state after the scrub, so the button does not flicker.
    activeControls_->setPlaying(scrubActive_ ? scrubResume_ : controller_.isPlaying());
}

void MainWindow::refreshStats() {
    const StatsSnapshot s = controller_.stats();
    const double targetFps = controller_.playbackFps();
    const bool gpuWouldHelp =
        controller_.pipelineMode() == PipelineMode::Cpu && !gpuUnavailableReason();
    const QString advice =
        gpuWouldHelp ? QStringLiteral("Falling behind: switch the engine to GPU or shrink the ROI")
                     : QStringLiteral("Falling behind: shrink the ROI or lower the resolution");
    const bool cameraSource = sourceKind_ == SourceKind::Camera;
    statusStrip_->setStats(s, targetFps, sourceOpen_, cameraSource, advice);

    if (++statsSinceLog_ >= kStatsPerLogLine) {
        statsSinceLog_ = 0;
        if (controller_.isPlaying()) controller_.logPlayback(s);
        limitLogSize();
    }

    // Playback can end without a click.
    updatePlayPauseButton();
    checkDevices();
}

void MainWindow::onExport() {
    if (exportActive_ || !sourceOpen_) return;

    const bool isCamera = sourceKind_ == SourceKind::Camera;
    ExportSettingsDialog::Seed seed;
    seed.magnification = controller_.magnification();
    seed.pipeline = controller_.pipelineMode();
    seed.grayscale = controller_.grayscaleEnabled();
    seed.grayscaleAvailable = controller_.sourceChannels() != 1;
    seed.preprocess = controller_.preprocess();
    seed.maxLevels = controller_.maxPyramidLevels();
    seed.fileFpsDefault = controller_.playbackFps() > 0.0 ? controller_.playbackFps() : 30.0;
    seed.isCamera = isCamera;
    seed.frameCount = static_cast<int>(controller_.frameCount());
    seed.inFrame = static_cast<int>(timeline_->inFrame());
    seed.outFrame = static_cast<int>(timeline_->outFrame());
    seed.sourcePath = currentFilePath_;
    seed.suggestedBaseName = isCamera ? QStringLiteral("camera")
                                      : QFileInfo(currentFilePath_).completeBaseName();

    ExportSettingsDialog dlg(seed, this);
    if (dlg.exec() != QDialog::Accepted) return;
    exportRequest_ = dlg.request();

    setExportUiActive(true);
    if (isCamera) {
        recBuf_ = std::make_shared<RecordingBuffer>(kRecordingCapBytes);
        if (!controller_.beginCameraRecording(recBuf_)) {
            recBuf_.reset();
            setExportUiActive(false);
            showFailure(this, "Export failed", "Camera not found. Reconnect it and try again.");
            return;
        }
    }
    exportActive_ = true;

    exportProgress_ = new ExportProgressDialog(isCamera, this);
    connect(exportProgress_, &ExportProgressDialog::aborted, this, &MainWindow::onExportAborted);
    connect(exportProgress_, &ExportProgressDialog::stopRecordingRequested, this,
            &MainWindow::onStopRecording);

    if (isCamera) {
        recordingPhase_ = true;
        recElapsed_.start();
    } else {
        // The exporter opens the file itself.
        recordingPhase_ = false;
        controller_.pause();
        startFileProcessing();
    }
    exportProgress_->show();
    if (isCamera) {
        // Near the bottom, so the live image stays visible.
        const QRect g = geometry();
        exportProgress_->move(g.center().x() - exportProgress_->width() / 2,
                              g.bottom() - exportProgress_->height() - 48);
    }
    exportTimer_->start();
}

void MainWindow::setExportUiActive(bool active) {
    if (active) exportResume_ = controller_.isPlaying();
    topBar_->setEnabled(!active);
    transportBar_->setEnabled(!active);
    processingPanel_->setEnabled(!active);
    if (!active && exportResume_) {
        controller_.play();
        exportResume_ = false;
    } else if (!active) {
        controller_.refresh(); // the view still shows the last exported frame
    }
    updatePlayPauseButton();
}

void MainWindow::startFileProcessing() {
    // The paused source does not write to the mailbox, so the export can show its preview there.
    exporter_.start(std::make_unique<FileExportFrameSource>(currentFilePath_.toStdString(),
                                                            exportRequest_.startFrame,
                                                            exportRequest_.endFrame),
                    exportRequest_, controller_.mailbox());
}

void MainWindow::onStopRecording() {
    if (!recordingPhase_) return;
    recordingPhase_ = false;
    controller_.endCameraRecording(); // pause the camera before taking the frames

    std::deque<cv::Mat> frames = recBuf_->takeFrames();
    if (frames.empty()) {
        finishExport();
        showFailure(this, "Export failed", "The camera sent no frames.");
        return;
    }
    if (exportProgress_) exportProgress_->showProcessingPhase();
    exporter_.start(std::make_unique<BufferExportFrameSource>(std::move(frames)), exportRequest_,
                    controller_.mailbox());
}

void MainWindow::onExportAborted() {
    if (!exportActive_) return;
    exporter_.abort();
    if (recordingPhase_) controller_.endCameraRecording();
    exporter_.join(); // waits for at most one frame
    finishExport();
}

void MainWindow::pollExport() {
    if (!exportActive_) return;

    if (recordingPhase_) {
        if (exportProgress_ && recBuf_)
            exportProgress_->setRecordingStats(recElapsed_.elapsed(),
                                               static_cast<qint64>(recBuf_->frameCount()),
                                               static_cast<qint64>(recBuf_->byteCount()));
        if (recBuf_ && recBuf_->limitReached()) {
            const double capGb =
                static_cast<double>(recBuf_->capacityBytes()) / (1024.0 * 1024.0 * 1024.0);
            onStopRecording();
            QMessageBox::information(
                this, "Recording limit reached",
                QString("Recording stopped at the %1 GB memory limit. Processing the frames captured "
                        "so far.").arg(capGb, 0, 'f', 1));
        } else if (controller_.cameraLost()) {
            onStopRecording();
        }
        return;
    }

    const ExportProgress p = exporter_.progress();
    switch (p.phase) {
    case ExportPhase::Processing:
    case ExportPhase::Finalizing:
        if (exportProgress_) exportProgress_->setProgress(p.framesDone, p.framesTotal);
        break;
    case ExportPhase::Done: {
        exporter_.join();
        const int frames = p.framesDone;
        const QString path = QString::fromStdString(p.outputPath.empty() ? exportRequest_.outputPath
                                                                          : p.outputPath);
        finishExport();
        QMessageBox::information(this, "Export complete",
                                 QString("Wrote %1 frames to\n%2").arg(frames).arg(path));
        break;
    }
    case ExportPhase::Error: {
        exporter_.join();
        const QString msg = QString::fromStdString(p.error);
        finishExport();
        showFailure(this, "Export failed", msg);
        break;
    }
    case ExportPhase::Aborted:
        exporter_.join();
        finishExport();
        break;
    case ExportPhase::Idle:
        break;
    }
}

void MainWindow::finishExport() {
    exportTimer_->stop();
    if (exportProgress_) {
        exportProgress_->markFinished(); // close() would count as an abort
        exportProgress_->close();
        exportProgress_->deleteLater();
        exportProgress_ = nullptr;
    }
    recBuf_.reset();
    recordingPhase_ = false;
    exportActive_ = false;
    setExportUiActive(false);
}

} // namespace livim
