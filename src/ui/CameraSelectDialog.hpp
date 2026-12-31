#pragma once

#include <vector>

#include <QDialog>

#include "source/CameraEnumerator.hpp"

class QListWidget;
class QPushButton;

namespace livim {

class CameraSelectDialog : public QDialog {
    Q_OBJECT
public:
    explicit CameraSelectDialog(QWidget* parent = nullptr);

    // Only valid once the dialog was accepted.
    const CameraDevice& selectedDevice() const { return selected_; }

private slots:
    void refresh();
    void accept() override;

private:
    void updateOkEnabled();

    QListWidget* list_ = nullptr;
    QPushButton* okButton_ = nullptr;
    std::vector<CameraDevice> devices_;
    CameraDevice selected_;
};

} // namespace livim
