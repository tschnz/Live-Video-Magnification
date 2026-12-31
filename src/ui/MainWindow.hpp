#pragma once

#include <memory>

#include <QElapsedTimer>
#include <QMainWindow>
#include <QString>

#include "export/Exporter.hpp"
#include "pipeline/PlaybackController.hpp"
#include "source/ISource.hpp"

class QEvent;
class QKeyEvent;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTimer;

namespace livim {

class DisplayWidget;
class ToggleSwitch;
class SourceControlsView;
class FileControlsView;
class CameraControlsView;
class TimelineView;
class ProcessingPanel;
class StatusStrip;
class ExportProgressDialog;
class RecordingBuffer;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);

    void showDemoFileChrome();

protected:
    void closeEvent(QCloseEvent* event) override;
    void changeEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private slots:
    void onOpenFile();
    void onOpenCamera();
    void onPlayPause();
    void onStop();
    void refreshStats();
    void onExport();

private:
    void showControls(SourceControlsView* view);
    void selectCamera(); // needs camera permission
    void closeSourceUi();
    void play();
    void checkDevices(); // reports a lost camera or GPU
    void resetRoi();
    void updatePlayPauseButton();
    void syncFpsControls();
    void refreshToolbarIcons();

    void setFullscreen(bool on);      // only requests it, see applyFullscreenUi()
    void applyFullscreenUi(bool on);  // matches the UI to the granted state

    void setExportUiActive(bool active); // locks the rest of the window
    void startFileProcessing();
    void onStopRecording();
    void onExportAborted();
    void pollExport();
    void finishExport();

    PlaybackController controller_;
    DisplayWidget* display_ = nullptr;
    TimelineView* timeline_ = nullptr;
    ProcessingPanel* processingPanel_ = nullptr;

    QStackedWidget* controlsStack_ = nullptr;
    FileControlsView* fileControls_ = nullptr;
    CameraControlsView* cameraControls_ = nullptr;
    SourceControlsView* activeControls_ = nullptr;

    QWidget*      loopControls_ = nullptr; // files only
    ToggleSwitch* loopSwitch_ = nullptr;

    StatusStrip* statusStrip_ = nullptr;
    QTimer* statsTimer_ = nullptr;
    QTimer* timelineTimer_ = nullptr;

    bool scrubActive_ = false;
    bool scrubResume_ = false;  // was playing when the scrub began

    bool fullscreen_ = false;
    bool wasMaximized_ = false; // before fullscreen

    QWidget*     topBar_ = nullptr;
    QWidget*     transportBar_ = nullptr;

    QPushButton* openFileBtn_ = nullptr;
    QPushButton* openCamBtn_ = nullptr;
    QPushButton* fullscreenBtn_ = nullptr;
    QPushButton* themeToggleBtn_ = nullptr;
    QPushButton* inspectorToggleBtn_ = nullptr;
    QPushButton* exportButton_ = nullptr;
    bool         sourceOpen_ = false;
    bool         cameraLostShown_ = false;
    int          statsSinceLog_ = 0;
    SourceKind   sourceKind_ = SourceKind::File;
    QString      currentFilePath_;

    Exporter                         exporter_;
    std::shared_ptr<RecordingBuffer> recBuf_;
    ExportProgressDialog*            exportProgress_ = nullptr;
    QTimer*                          exportTimer_ = nullptr;
    QElapsedTimer                    recElapsed_;
    ExportRequest                    exportRequest_;
    bool                             exportActive_ = false;
    bool                             exportResume_ = false;   // was playing when the export began
    bool                             recordingPhase_ = false;
};

} // namespace livim
