#include "ui/DisplayWidget.hpp"

#include <algorithm>
#include <cmath>

#include <QColor>
#include <QLabel>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QPalette>
#include <QRubberBand>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

#include "core/GpuSupport.hpp"
#include "core/Instrumentation.hpp"
#include "core/Log.hpp"
#include "processing/wgpu/WgpuContext.hpp"
#include "processing/wgpu/WgpuOps.hpp"

namespace livim {
namespace {

constexpr double kRoiOutlineWidth = 2.0; // in device-independent pixels

// v is flipped, so row 0 of a cv::Mat is at the top.
constexpr float kQuad[] = {
    // x     y     u    v
    -1.f, -1.f, 0.f, 1.f,
     1.f, -1.f, 1.f, 1.f,
    -1.f,  1.f, 0.f, 0.f,
     1.f,  1.f, 1.f, 0.f,
};

constexpr char kVertexShader[] = R"(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aTex;
out vec2 vTex;
void main() {
    vTex = aTex;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// BGR bytes are uploaded as RGB and swizzled back here. Gray uses a single-channel texture.
constexpr char kFragmentShader[] = R"(#version 330 core
in vec2 vTex;
out vec4 FragColor;
uniform sampler2D uTex;
uniform int uGrayscale;
void main() {
    if (uGrayscale == 1) {
        float g = texture(uTex, vTex).r;
        FragColor = vec4(g, g, g, 1.0);
    } else {
        FragColor = vec4(texture(uTex, vTex).bgr, 1.0);
    }
}
)";

} // namespace

DisplayWidget::DisplayWidget(QWidget* parent) : QOpenGLWidget(parent) {
    presentTimer_ = new QTimer(this);
    presentTimer_->setInterval(8); // limited further by vsync
    connect(presentTimer_, &QTimer::timeout, this, [this] {
        const DisplayFrameRef latest = mailbox_ ? mailbox_->latest() : nullptr;
        if (latest && latest != shown_) update();
    });

    for (QLabel*& lbl : paneLabel_) {
        lbl = new QLabel(this);
        lbl->setAttribute(Qt::WA_TransparentForMouseEvents);
        lbl->setStyleSheet("color: white; background-color: rgba(0,0,0,150);"
                           " padding: 2px 6px; border-radius: 3px; font-weight: bold;");
        lbl->hide();
    }

    hint_ = new QLabel(QStringLiteral("No video loaded or camera opened"), this);
    hint_->setAttribute(Qt::WA_TransparentForMouseEvents);
    hint_->setAlignment(Qt::AlignCenter);
    hint_->setObjectName("emptyViewHint");
    auto* hintLayout = new QVBoxLayout(this);
    hintLayout->addWidget(hint_, 0, Qt::AlignCenter);
}

DisplayWidget::~DisplayWidget() {
    // Without a context, the driver has already freed the resources.
    if (context()) {
        makeCurrent();
        for (Tex* t : {&texProc_, &texOrig_}) {
            if (t->id != 0) {
                glDeleteTextures(1, &t->id);
                t->id = 0;
            }
        }
        vbo_.destroy();
        vao_.destroy();
        delete program_;
        program_ = nullptr;
        doneCurrent();
    }
}

void DisplayWidget::initializeGL() {
    const auto glString = [this](GLenum name) {
        const auto* s = reinterpret_cast<const char*>(context()->functions()->glGetString(name));
        return s ? s : "unknown";
    };
    LIVIM_LOG_INFO("OpenGL " << glString(GL_VERSION) << ", " << glString(GL_RENDERER) << ", "
                             << glString(GL_VENDOR));
    glReady_ = initializeOpenGLFunctions();
    if (!glReady_) return;

    program_ = new QOpenGLShaderProgram(this);
    program_->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader);
    program_->addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader);
    program_->link();

    vao_.create();
    vao_.bind();

    vbo_.create();
    vbo_.bind();
    vbo_.allocate(kQuad, sizeof(kQuad));

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<void*>(2 * sizeof(float)));

    vbo_.release();
    vao_.release();

    for (Tex* t : {&texProc_, &texOrig_}) {
        glGenTextures(1, &t->id);
        glBindTexture(GL_TEXTURE_2D, t->id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    presentTimer_->start();
}

void DisplayWidget::resizeGL(int /*w*/, int /*h*/) {
    // The viewports depend on the frame and are set in paintGL().
}

MemSpace DisplayWidget::preferredInputSpace() const {
    return hasUsableWebGpu() ? MemSpace::Gpu : MemSpace::Cpu;
}

void DisplayWidget::uploadFrame(const Frame& f, Tex& tex) {
    const cv::Mat* src = &f.cpu;
    if (f.space == MemSpace::Gpu) {
        WgpuContext* ctx = WgpuContext::instance();
        if (!ctx || ctx->broken() || !f.wgpu || f.wgpu->empty() || !wgpuDownload(*ctx, *f.wgpu, tex.scratch))
            return;
        src = &tex.scratch;
    }

    const int channels = src->channels();
    const GLint internalFormat = (channels == 1) ? GL_R8 : GL_RGB8;
    const GLenum pixelFormat = (channels == 1) ? GL_RED : GL_RGB;

    glBindTexture(GL_TEXTURE_2D, tex.id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, static_cast<GLint>(src->step / src->elemSize()));

    if (f.width != tex.w || f.height != tex.h || channels != tex.channels) {
        glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, f.width, f.height, 0, pixelFormat,
                     GL_UNSIGNED_BYTE, src->data);
        tex.w = f.width;
        tex.h = f.height;
        tex.channels = channels;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, f.width, f.height, pixelFormat, GL_UNSIGNED_BYTE,
                        src->data);
    }

    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

QRect DisplayWidget::drawTexture(const Tex& tex, int vx, int vy, int vw, int vh) {
    if (tex.w <= 0 || tex.h <= 0 || vw <= 0 || vh <= 0) return {};

    const float frameAR = static_cast<float>(tex.w) / static_cast<float>(tex.h);
    const float regionAR = static_cast<float>(vw) / static_cast<float>(vh);
    int w = vw, h = vh;
    if (regionAR > frameAR) {
        h = vh;
        w = static_cast<int>(static_cast<float>(vh) * frameAR);
    } else {
        w = vw;
        h = static_cast<int>(static_cast<float>(vw) / frameAR);
    }
    const QRect picture(vx + (vw - w) / 2, vy + (vh - h) / 2, w, h);
    glViewport(picture.x(), picture.y(), w, h);

    program_->bind();
    vao_.bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex.id);
    program_->setUniformValue("uTex", 0);
    program_->setUniformValue("uGrayscale", tex.channels == 1 ? 1 : 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    vao_.release();
    program_->release();
    return picture;
}

void DisplayWidget::drawRoiOutline(const cv::Rect& roi, const Tex& tex, const QRect& picture) {
    const double sx = static_cast<double>(picture.width()) / tex.w;
    const double sy = static_cast<double>(picture.height()) / tex.h;
    const int left = picture.x() + static_cast<int>(std::lround(roi.x * sx));
    const int right = picture.x() + static_cast<int>(std::lround((roi.x + roi.width) * sx));
    const int bottom = picture.y() + static_cast<int>(std::lround((tex.h - roi.y - roi.height) * sy));
    const int top = picture.y() + static_cast<int>(std::lround((tex.h - roi.y) * sy));

    // Outside the region, unless it touches the edge of the picture.
    const int line = std::max(1, static_cast<int>(std::lround(kRoiOutlineWidth * devicePixelRatioF())));
    const QRect outer = QRect(left - line, bottom - line, right - left + 2 * line, top - bottom + 2 * line)
                            .intersected(picture);

    const QColor color = palette().color(QPalette::Highlight);
    glClearColor(color.redF(), color.greenF(), color.blueF(), 1.f);
    glEnable(GL_SCISSOR_TEST);
    const auto fill = [this](int x, int y, int w, int h) {
        glScissor(x, y, w, h);
        glClear(GL_COLOR_BUFFER_BIT);
    };
    fill(outer.x(), outer.y(), outer.width(), line);
    fill(outer.x(), outer.y() + outer.height() - line, outer.width(), line);
    fill(outer.x(), outer.y(), line, outer.height());
    fill(outer.x() + outer.width() - line, outer.y(), line, outer.height());
    glDisable(GL_SCISSOR_TEST);
}

int DisplayWidget::layoutPanes(Pane panes[2]) const {
    const double W = width();
    const double H = height();
    switch (viewMode_) {
    case ViewMode::Processed:
        panes[0] = {QRectF(0, 0, W, H), false};
        return 1;
    case ViewMode::Original:
        panes[0] = {QRectF(0, 0, W, H), true};
        return 1;
    case ViewMode::SideBySide: {
        const double half = W * 0.5;
        panes[0] = {QRectF(0, 0, half, H), true};
        panes[1] = {QRectF(half, 0, W - half, H), false};
        return 2;
    }
    case ViewMode::Stacked: {
        const double half = H * 0.5;
        panes[0] = {QRectF(0, 0, W, half), true};
        panes[1] = {QRectF(0, half, W, H - half), false};
        return 2;
    }
    }
    return 0;
}

void DisplayWidget::showEvent(QShowEvent* e) {
    QOpenGLWidget::showEvent(e);
    // Qt has called initializeGL() by now, unless it could not create a context.
    if (glReady_) return;
    LIVIM_LOG_ERROR("OpenGL 3.3 is not available");
    hint_->setText(QStringLiteral("Cannot show video: OpenGL 3.3 is not available.\nUpdate the graphics driver."));
    hint_->show();
}

void DisplayWidget::paintGL() {
    // Black around a video, the window color while there is none.
    const bool empty = !hint_->isHidden();
    const QColor background = empty ? palette().color(QPalette::Window) : QColor(Qt::black);
    QOpenGLFunctions* gl = context()->functions(); // works without OpenGL 3.3
    gl->glClearColor(background.redF(), background.greenF(), background.blueF(), 1.f);
    gl->glClear(GL_COLOR_BUFFER_BIT);
    if (!glReady_) return;

    const qreal dpr = devicePixelRatioF();
    const int fbW = static_cast<int>(width() * dpr);
    const int fbH = static_cast<int>(height() * dpr);

    glViewport(0, 0, fbW, fbH);

    const auto presentable = [](const FrameRef& f) {
        return f && ((f->space == MemSpace::Cpu && !f->cpu.empty()) ||
                     (f->space == MemSpace::Gpu && f->wgpu && !f->wgpu->empty()));
    };

    const DisplayFrameRef df = mailbox_ ? mailbox_->latest() : nullptr;
    if (df && df != shown_ && presentable(df->processed)) {
        const Frame& proc = *df->processed;
        const bool needProc = (viewMode_ != ViewMode::Original);
        const bool needOrig = (viewMode_ != ViewMode::Processed);
        if (needProc) uploadFrame(proc, texProc_);
        if (needOrig && presentable(df->original)) uploadFrame(*df->original, texOrig_);
        if (instr_) {
            if (shown_ && proc.seq > shown_->processed->seq + 1)
                instr_->addDisplaySkipped(proc.seq - shown_->processed->seq - 1);
            instr_->onDisplayed();
        }
        shown_ = df;
    }

    Pane panes[2];
    const int n = empty ? 0 : layoutPanes(panes); // the textures still hold the last video
    for (int i = 0; i < n; ++i) {
        const Tex& t = panes[i].showsOriginal ? texOrig_ : texProc_;
        if (t.w <= 0) continue;
        const QRectF& r = panes[i].region;
        const int vx = static_cast<int>(std::lround(r.x() * dpr));
        const int vw = static_cast<int>(std::lround(r.width() * dpr));
        const int vh = static_cast<int>(std::lround(r.height() * dpr));
        const int vy = static_cast<int>(std::lround(fbH - (r.y() + r.height()) * dpr)); // GL's y axis points up
        const QRect picture = drawTexture(t, vx, vy, vw, vh);
        if (!panes[i].showsOriginal && shown_ && !shown_->processRoi.empty() && !picture.isEmpty())
            drawRoiOutline(shown_->processRoi, t, picture);
    }

    // Moving the labels on every frame would be slow.
    const int texW = texProc_.w > 0 ? texProc_.w : texOrig_.w;
    const int texH = texProc_.h > 0 ? texProc_.h : texOrig_.h;
    if (width() != labelLayoutW_ || height() != labelLayoutH_ || texW != labelLayoutTexW_ ||
        texH != labelLayoutTexH_ || static_cast<int>(viewMode_) != labelLayoutMode_) {
        updateLabels();
        labelLayoutW_ = width();
        labelLayoutH_ = height();
        labelLayoutTexW_ = texW;
        labelLayoutTexH_ = texH;
        labelLayoutMode_ = static_cast<int>(viewMode_);
    }
}

void DisplayWidget::updateLabels() {
    Pane panes[2];
    const int n = layoutPanes(panes);
    for (int i = 0; i < 2; ++i) {
        QLabel* lbl = paneLabel_[i];
        if (!lbl) continue;
        const bool shown = (i < n) && ((panes[i].showsOriginal ? texOrig_.w : texProc_.w) > 0);
        if (!shown) {
            lbl->hide();
            continue;
        }
        const QString text = panes[i].showsOriginal ? QStringLiteral("Original")
                                               : QStringLiteral("Processed");
        if (lbl->text() != text) lbl->setText(text);
        lbl->adjustSize();
        const QRectF img = letterboxRect(panes[i].region);
        lbl->move(static_cast<int>(img.left()) + 6, static_cast<int>(img.top()) + 6);
        lbl->show();
        lbl->raise();
    }
}

void DisplayWidget::setViewMode(ViewMode mode) {
    if (viewMode_ == mode) return;
    viewMode_ = mode;
    // A paused view needs a new upload to switch.
    shown_.reset();
    update();
}

void DisplayWidget::setNoSourceHintVisible(bool visible) {
    hint_->setVisible(visible || !glReady_);
    update();
}

QRectF DisplayWidget::letterboxRect(const QRectF& region) const {
    // Both textures have the same geometry.
    const int tw = texProc_.w > 0 ? texProc_.w : texOrig_.w;
    const int th = texProc_.h > 0 ? texProc_.h : texOrig_.h;
    if (tw <= 0 || th <= 0 || region.width() <= 0.0 || region.height() <= 0.0) return region;
    const double frameAR = static_cast<double>(tw) / static_cast<double>(th);
    const double regionAR = region.width() / region.height();
    double cw = region.width(), ch = region.height();
    if (regionAR > frameAR) { ch = region.height(); cw = ch * frameAR; }
    else { cw = region.width(); ch = cw / frameAR; }
    return QRectF(region.x() + (region.width() - cw) * 0.5,
                  region.y() + (region.height() - ch) * 0.5, cw, ch);
}

QRectF DisplayWidget::paneImageRect(const QPointF& p) const {
    Pane panes[2];
    const int n = layoutPanes(panes);
    for (int i = 0; i < n; ++i)
        if (panes[i].region.contains(p)) return letterboxRect(panes[i].region);
    return n > 0 ? letterboxRect(panes[0].region) : QRectF(0, 0, width(), height());
}

void DisplayWidget::setRoiDrawingEnabled(bool enabled) {
    roiDrawing_ = enabled;
    setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor);
    if (!enabled && rubberBand_) rubberBand_->hide();
}

void DisplayWidget::mousePressEvent(QMouseEvent* e) {
    if (!roiDrawing_ || e->button() != Qt::LeftButton || (texProc_.w <= 0 && texOrig_.w <= 0)) {
        QOpenGLWidget::mousePressEvent(e);
        return;
    }
    // A drag stays in the pane where it started.
    roiDrawRect_ = paneImageRect(e->position());
    const QRectF c = roiDrawRect_;
    const QPointF p = e->position();
    roiOrigin_ = QPoint(static_cast<int>(std::clamp(p.x(), c.left(), c.right())),
                        static_cast<int>(std::clamp(p.y(), c.top(), c.bottom())));
    if (!rubberBand_) rubberBand_ = new QRubberBand(QRubberBand::Rectangle, this);
    rubberBand_->setGeometry(QRect(roiOrigin_, QSize()));
    rubberBand_->show();
}

void DisplayWidget::mouseMoveEvent(QMouseEvent* e) {
    if (!roiDrawing_ || !rubberBand_ || !rubberBand_->isVisible()) {
        QOpenGLWidget::mouseMoveEvent(e);
        return;
    }
    const QRectF c = roiDrawRect_;
    const QPointF p = e->position();
    const QPoint cur(static_cast<int>(std::clamp(p.x(), c.left(), c.right())),
                     static_cast<int>(std::clamp(p.y(), c.top(), c.bottom())));
    rubberBand_->setGeometry(QRect(roiOrigin_, cur).normalized());
}

void DisplayWidget::mouseReleaseEvent(QMouseEvent* e) {
    if (!roiDrawing_ || e->button() != Qt::LeftButton || !rubberBand_) {
        QOpenGLWidget::mouseReleaseEvent(e);
        return;
    }
    const QRect band = rubberBand_->geometry();
    rubberBand_->hide(); // drawing stays armed until the ROI button is off
    const QRectF c = roiDrawRect_;
    if (c.width() < 1.0 || c.height() < 1.0) return;
    if (band.width() < 6 || band.height() < 6) return; // ignore stray clicks

    float x = static_cast<float>((band.left() - c.left()) / c.width());
    float y = static_cast<float>((band.top() - c.top()) / c.height());
    float w = static_cast<float>(band.width() / c.width());
    float h = static_cast<float>(band.height() / c.height());
    x = std::clamp(x, 0.0f, 1.0f);
    y = std::clamp(y, 0.0f, 1.0f);
    w = std::clamp(w, 0.0f, 1.0f - x);
    h = std::clamp(h, 0.0f, 1.0f - y);
    if (w <= 0.0f || h <= 0.0f) return;
    emit roiSelected(x, y, w, h);
}

} // namespace livim
