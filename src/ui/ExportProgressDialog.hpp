#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;

namespace livim {

// Closing the window counts as an abort.
class ExportProgressDialog : public QDialog {
    Q_OBJECT
public:
    explicit ExportProgressDialog(bool isCamera, QWidget* parent = nullptr);

    void showRecordingPhase();
    void setRecordingStats(qint64 elapsedMs, qint64 frames, qint64 bytes);
    void showProcessingPhase();
    void setProgress(int framesDone, int framesTotal); // framesTotal < 0 = unknown

    // After this, closing the window no longer emits aborted().
    void markFinished() { finished_ = true; }

signals:
    void stopRecordingRequested();
    void aborted();

protected:
    void closeEvent(QCloseEvent* e) override;
    void reject() override;

private:
    QStackedWidget* stack_ = nullptr;

    QLabel*      recLabel_ = nullptr;
    QLabel*      recStats_ = nullptr;
    QTimer*      blinkTimer_ = nullptr;
    bool         blinkOn_ = true;

    QProgressBar* progressBar_ = nullptr;
    QLabel*       progressLabel_ = nullptr;

    bool aborted_ = false;
    bool finished_ = false;
};

} // namespace livim
