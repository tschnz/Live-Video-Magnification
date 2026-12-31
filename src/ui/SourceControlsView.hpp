#pragma once

#include <QWidget>

class QEvent;
class QPushButton;

namespace livim {

class SourceControlsView : public QWidget {
    Q_OBJECT
public:
    explicit SourceControlsView(QWidget* parent = nullptr) : QWidget(parent) {}
    ~SourceControlsView() override = default;

    virtual void setPlaying(bool playing) = 0;

protected:
    static constexpr int kTransportButtonW = 34;
    static constexpr int kTransportButtonH = 34;

    QPushButton* makeTransportButton();

    // Called on construction and on theme changes.
    virtual void refreshIcons() {}

    void changeEvent(QEvent* event) override;

signals:
    void playPauseRequested();
    void stopRequested();
    void loopToggled(bool enabled);
};

} // namespace livim
