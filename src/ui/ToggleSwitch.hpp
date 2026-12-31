#pragma once

#include <QAbstractButton>
#include <QSize>

class QPropertyAnimation;

namespace livim {

class ToggleSwitch : public QAbstractButton {
    Q_OBJECT
    // Animated knob position from 0 (off) to 1 (on).
    Q_PROPERTY(qreal position READ position WRITE setPosition)

public:
    explicit ToggleSwitch(QWidget* parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

    qreal position() const { return pos_; }
    void  setPosition(qreal p);

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    void animateTo(bool on);

    qreal              pos_ = 0.0;
    bool               hovered_ = false;
    QPropertyAnimation* anim_ = nullptr;
};

} // namespace livim
