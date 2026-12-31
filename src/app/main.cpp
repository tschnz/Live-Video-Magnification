#include <functional>

#include <QApplication>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPixmap>
#include <QString>
#include <QStyleHints>
#include <QSurfaceFormat>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include "app/HeadlessExport.hpp"
#include "core/GpuSupport.hpp"
#include "core/Instrumentation.hpp"
#include "processing/MagnificationParamsUi.hpp"
#include "ui/ExportSettingsDialog.hpp"
#include "ui/FileControlsView.hpp"
#include "ui/MagnificationControls.hpp"
#include "ui/MainWindow.hpp"
#include "ui/StatusStrip.hpp"
#include "ui/Theme.hpp"
#include "ui/TimelineView.hpp"

namespace {

QString argValue(int argc, char** argv, const char* flag) {
    for (int i = 1; i + 1 < argc; ++i)
        if (QString::fromLocal8Bit(argv[i]) == QString::fromLatin1(flag))
            return QString::fromLocal8Bit(argv[i + 1]);
    return {};
}

bool hasArg(int argc, char** argv, const char* flag) {
    for (int i = 1; i < argc; ++i)
        if (QString::fromLocal8Bit(argv[i]) == QString::fromLatin1(flag)) return true;
    return false;
}

// Developer flags (--ui-screenshot, --shot-*): render a window or widget to a BMP and quit.
int runScreenshot(QApplication& app, int argc, char** argv, const char* flag,
                  const char* defaultName, int settleMs, const std::function<QWidget*()>& build) {
    const QString out = argValue(argc, argv, flag);
    livim::theme::apply(app, argValue(argc, argv, "--theme") == QLatin1String("light")
                               ? livim::ColorScheme::Light
                               : livim::ColorScheme::Dark);
    QWidget* w = build();
    w->show();
    QTimer::singleShot(settleMs, &app, [&app, w, out, defaultName] {
        w->grab().save(out.isEmpty() ? QString::fromLatin1(defaultName) : out, "BMP");
        app.quit();
    });
    return app.exec();
}

livim::MagnificationMode modeArg(int argc, char** argv) {
    const QString s = argValue(argc, argv, "--mode");
    if (s == QLatin1String("phase")) return livim::MagnificationMode::Phase;
    if (s == QLatin1String("color")) return livim::MagnificationMode::Color;
    return livim::MagnificationMode::Laplace;
}

template <class Layout>
QWidget* makeShotHost(int l, int t, int r, int b, Layout*& lay) {
    auto* host = new QWidget();
    host->setAutoFillBackground(true);
    lay = new Layout(host);
    lay->setContentsMargins(l, t, r, b);
    return host;
}

} // namespace

int main(int argc, char** argv) {
    if (livim::wantsHeadlessExport(argc, argv)) return livim::runHeadlessExport(argc, argv);

    // GL 3.3 core matches the DisplayWidget's #version 330 core shaders; swap interval 1 = vsync.
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setVersion(3, 3);
    fmt.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(fmt);

    // Prefer the desktop's native file picker (xdg-desktop-portal) when a session bus is present.
    // Only Linux desktops set DBUS_SESSION_BUS_ADDRESS, so this is a no-op elsewhere.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORMTHEME")
        && !qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
        qputenv("QT_QPA_PLATFORMTHEME", "xdgdesktopportal");
    }

    QApplication app(argc, argv);

    // Disable freedesktop icon-theme lookups: the desktop's theme icons render inconsistently
    // against our QSS palette, and a theme icon Qt cannot decode yields a null pixmap behind a
    // non-null QIcon, which crashes Qt's own file dialog. All app icons are drawn in ui/Icons.cpp.
    QIcon::setThemeSearchPaths({});
    QIcon::setFallbackSearchPaths({});
    QIcon::setThemeName(QString());
    QIcon::setFallbackThemeName(QString());

    if (hasArg(argc, argv, "--ui-screenshot")) {
        return runScreenshot(app, argc, argv, "--ui-screenshot", "livim-ui.bmp", 500, [&] {
            auto* window = new livim::MainWindow();
            window->resize(1280, 760);
            if (hasArg(argc, argv, "--demo-chrome")) window->showDemoFileChrome();
            return window;
        });
    }

    if (hasArg(argc, argv, "--shot-transport")) {
        return runScreenshot(app, argc, argv, "--shot-transport", "transport.bmp", 400, [] {
            QHBoxLayout* lay = nullptr;
            QWidget* host = makeShotHost(16, 12, 16, 12, lay);
            lay->addWidget(new livim::FileControlsView(host));
            host->resize(560, 70);
            return host;
        });
    }

    if (hasArg(argc, argv, "--shot-timeline")) {
        return runScreenshot(app, argc, argv, "--shot-timeline", "timeline.bmp", 400, [] {
            auto* tl = new livim::TimelineView();
            tl->setFps(30.0);
            tl->setFrameCount(300);
            tl->setInOut(40, 220);
            tl->setPlayheadFrame(120);
            QHBoxLayout* lay = nullptr;
            QWidget* host = makeShotHost(16, 12, 16, 12, lay);
            lay->addWidget(tl);
            host->resize(680, 70);
            return host;
        });
    }

    if (hasArg(argc, argv, "--shot-magnification")) {
        return runScreenshot(app, argc, argv, "--shot-magnification", "magnification.bmp", 400, [&] {
            QVBoxLayout* lay = nullptr;
            QWidget* host = makeShotHost(16, 16, 16, 16, lay);
            auto* group = new QGroupBox("Magnification", host);
            auto* gl = new QVBoxLayout(group);
            auto* ctrl = new livim::MagnificationControls(group);
            gl->addWidget(ctrl);
            lay->addWidget(group);
            lay->addStretch(1);
            auto seed = livim::toParams(livim::defaultsFor(modeArg(argc, argv)));
            seed.framerate = 30.0;
            ctrl->setMaxLevels(6);
            ctrl->setParams(seed);
            host->resize(380, 470);
            return host;
        });
    }

    if (hasArg(argc, argv, "--shot-status")) {
        return runScreenshot(app, argc, argv, "--shot-status", "status.bmp", 450, [] {
            QVBoxLayout* lay = nullptr;
            QWidget* host = makeShotHost(0, 12, 0, 12, lay);
            lay->setSpacing(10);

            const QString advice =
                QStringLiteral("Falling behind: switch the engine to GPU or shrink the ROI");
            auto addCase = [&](const QString& title, const livim::StatsSnapshot& s, double target,
                               bool camera) {
                auto* cap = new QLabel("   " + title, host);
                auto* strip = new livim::StatusStrip(host);
                strip->setStats(s, target, true, camera, advice);
                lay->addWidget(cap);
                lay->addWidget(strip);
            };

            livim::StatsSnapshot smooth;
            smooth.captured = 1800; smooth.processed = 1798; smooth.displayed = 1600;
            smooth.fps = 30.0; smooth.latencyMeanMs = 11.0; smooth.latencyP95Ms = 17.5;
            addCase("File · smooth — keeping up at 30 fps", smooth, 30.0, false);

            livim::StatsSnapshot strained;
            strained.captured = 1200; strained.processed = 1188; strained.displayed = 900;
            strained.fps = 18.5; strained.latencyMeanMs = 46.0; strained.latencyP95Ms = 205.0;
            addCase("File · strained — can't sustain 30 fps (CPU-bound)", strained, 30.0,
                    false);

            livim::StatsSnapshot night;
            night.captured = 900; night.processed = 899; night.displayed = 850;
            night.fps = 15.0; night.latencyMeanMs = 18.0; night.latencyP95Ms = 28.0;
            addCase("Camera · 15 fps in low light — fine, not a problem", night, 30.0, true);

            livim::StatsSnapshot dropping;
            dropping.captured = 1000; dropping.processed = 980; dropping.displayed = 720;
            dropping.sourceDrops = 37;
            dropping.fps = 21.0; dropping.latencyMeanMs = 55.0; dropping.latencyP95Ms = 160.0;
            addCase("Camera · dropping — shedding frames under load", dropping, 30.0, true);

            host->resize(1100, 360);
            return host;
        });
    }

    if (hasArg(argc, argv, "--shot-export")) {
        return runScreenshot(app, argc, argv, "--shot-export", "export.bmp", 450, [&] {
            livim::ExportSettingsDialog::Seed seed;
            seed.pipeline = livim::gpuUnavailableReason() ? livim::PipelineMode::Cpu
                                                        : livim::PipelineMode::Gpu;
            seed.magnification = livim::toParams(livim::defaultsFor(modeArg(argc, argv)));
            seed.magnification.framerate = 30.0;
            seed.maxLevels = 6;
            seed.fileFpsDefault = 30.0;
            seed.frameCount = 300;
            seed.inFrame = 40;
            seed.outFrame = 220;
            seed.suggestedBaseName = QStringLiteral("clip");
            return new livim::ExportSettingsDialog(seed);
        });
    }

    // Follow the OS light/dark appearance, live, until the user pins a theme via the toolbar toggle.
    livim::theme::apply(app, livim::theme::systemScheme());
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &app,
                     [&app](Qt::ColorScheme) {
                         if (livim::theme::followingSystem())
                             livim::theme::apply(app, livim::theme::systemScheme());
                     });

    livim::MainWindow window;
    window.resize(1280, 760);
    // Re-apply once with widgets present so QSS-driven size hints settle before the first show.
    livim::theme::apply(app, livim::theme::appliedScheme());
    window.show();

    return app.exec();
}
