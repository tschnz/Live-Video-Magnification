#pragma once

#include <QOpenGLBuffer>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <QPoint>
#include <QRect>
#include <QRectF>

#include "core/Frame.hpp"
#include "core/IVideoRenderer.hpp"
#include "core/LatestFrameMailbox.hpp"

class QTimer;
class QOpenGLShaderProgram;
class QRubberBand;
class QMouseEvent;
class QLabel;
class QShowEvent;

namespace livim {

class Instrumentation;

// Polls the mailbox on a timer and draws the latest frame.
class DisplayWidget : public QOpenGLWidget,
                      protected QOpenGLFunctions_3_3_Core,
                      public IVideoRenderer {
    Q_OBJECT
public:
    enum class ViewMode {
        Processed,
        Original,
        SideBySide,
        Stacked,
    };

    explicit DisplayWidget(QWidget* parent = nullptr);
    ~DisplayWidget() override;

    MemSpace preferredInputSpace() const override;
    void bindMailbox(LatestFrameMailbox* mailbox) override { mailbox_ = mailbox; }

    void setInstrumentation(Instrumentation* instr) { instr_ = instr; }

    void setViewMode(ViewMode mode);
    void setNoSourceHintVisible(bool visible);

    // While enabled, dragging a rectangle emits roiSelected.
    void setRoiDrawingEnabled(bool enabled);

signals:
    void roiSelected(float x, float y, float w, float h); // normalized [0,1], relative to the image

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void showEvent(QShowEvent* e) override;

    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    struct Tex {
        unsigned int id = 0;
        int w = 0;
        int h = 0;
        int channels = 0;
        cv::Mat scratch; // readback target for GPU frames
    };

    struct Pane {
        QRectF region;
        bool showsOriginal;
    };

    void uploadFrame(const Frame& f, Tex& tex);
    // The region is in framebuffer pixels. Returns the part the picture covers, with y pointing up.
    QRect drawTexture(const Tex& tex, int vx, int vy, int vw, int vh);
    void drawRoiOutline(const cv::Rect& roi, const Tex& tex, const QRect& picture);

    int layoutPanes(Pane panes[2]) const; // returns the number of panes
    QRectF letterboxRect(const QRectF& region) const;
    QRectF paneImageRect(const QPointF& p) const;
    void updateLabels();

    LatestFrameMailbox* mailbox_ = nullptr;
    Instrumentation* instr_ = nullptr;

    bool glReady_ = false;
    QTimer* presentTimer_ = nullptr;
    QOpenGLShaderProgram* program_ = nullptr;
    QOpenGLVertexArrayObject vao_;
    QOpenGLBuffer vbo_{QOpenGLBuffer::VertexBuffer};

    Tex texProc_;
    Tex texOrig_;

    DisplayFrameRef shown_; // what the textures hold; null forces an upload

    ViewMode viewMode_ = ViewMode::Processed;

    // Drawing text with QPainter would conflict with our GL state.
    QLabel* paneLabel_[2] = {nullptr, nullptr};
    QLabel* hint_ = nullptr; // no source, or no OpenGL

    // Layout the labels were last positioned for.
    int labelLayoutW_ = -1, labelLayoutH_ = -1, labelLayoutMode_ = -1;
    int labelLayoutTexW_ = -1, labelLayoutTexH_ = -1;

    bool roiDrawing_ = false;
    QRubberBand* rubberBand_ = nullptr;
    QPoint roiOrigin_;
    QRectF roiDrawRect_;
};

} // namespace livim
