#include "app/Diagnostics.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QScreen>
#include <QStandardPaths>
#include <QStringList>
#include <QSysInfo>

#include <opencv2/core/utility.hpp>
#include <opencv2/core/version.hpp>

#include "build_info.hpp"
#include "core/Log.hpp"

namespace livim {
namespace {

constexpr int kKeptLogs = 10;
constexpr qint64 kMaxLogBytes = 20 * 1024 * 1024;

QString g_logFile;

bool stderrIsTerminal() {
#ifdef _WIN32
    return _isatty(_fileno(stderr)) != 0;
#else
    return isatty(fileno(stderr)) != 0;
#endif
}

// freopen, because a Windows GUI process starts without usable file descriptors for dup2.
bool redirect(FILE* stream, const QString& path) {
#ifdef _WIN32
    // Not _wfreopen_s as MSVC suggests: it locks the file, but both streams share it.
    FILE* f = _wfreopen(reinterpret_cast<const wchar_t*>(path.utf16()), L"a", stream);
#else
    FILE* f = std::freopen(QFile::encodeName(path).constData(), "a", stream);
#endif
    if (!f) return false;
    std::setvbuf(stream, nullptr, _IONBF, 0); // a crash would lose buffered lines
    return true;
}

// MSVC's default handler prints nothing.
[[noreturn]] void logUncaughtException() {
    try {
        if (const std::exception_ptr e = std::current_exception()) std::rethrow_exception(e);
        LIVIM_LOG_ERROR("terminated");
    } catch (const std::exception& e) {
        LIVIM_LOG_ERROR("uncaught exception: " << e.what());
    } catch (...) {
        LIVIM_LOG_ERROR("uncaught exception of unknown type");
    }
    std::abort();
}

void removeOldLogs(const QDir& dir) {
    const QStringList logs = dir.entryList({"livim_*.log"}, QDir::Files, QDir::Name | QDir::Reversed);
    for (const QString& name : logs.mid(kKeptLogs - 1)) QFile::remove(dir.filePath(name));
}

} // namespace

void startLog() {
    setLogLevels(cv::utils::logging::LOG_LEVEL_INFO);
    std::set_terminate(logUncaughtException);
    if (qEnvironmentVariableIsEmpty("OPENCV_FFMPEG_LOGLEVEL"))
        qputenv("OPENCV_FFMPEG_LOGLEVEL", "24"); // AV_LOG_WARNING
    if (stderrIsTerminal()) return;

    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/livim/logs");
    dir.mkpath(".");
    removeOldLogs(dir);
    const QString path = dir.filePath(
        QStringLiteral("livim_%1_%2.log")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss")))
            .arg(QCoreApplication::applicationPid()));

    // freopen closes the stream even if it fails, so test the path first.
    if (!QFile(path).open(QIODevice::WriteOnly)) return;
    if (!redirect(stderr, path) || !redirect(stdout, path)) return;
    g_logFile = path;

    qputenv("QT_FORCE_STDERR_LOGGING", "1"); // Windows and macOS default to the system log
    qSetMessagePattern(QStringLiteral("[Qt %{type}@%{time process}] %{category} %{message}"));
}

QString logFilePath() { return g_logFile; }

void logSystemInfo() {
    LIVIM_LOG_INFO("LiViM " << build::kVersion << " (" << build::kCommit << "), "
                            << QDateTime::currentDateTime().toString(Qt::ISODate).toStdString());
    LIVIM_LOG_INFO(QSysInfo::prettyProductName().toStdString()
                   << ", " << QSysInfo::kernelType().toStdString() << ' '
                   << QSysInfo::kernelVersion().toStdString() << ", "
                   << QSysInfo::currentCpuArchitecture().toStdString() << ", " << cv::getNumberOfCPUs()
                   << " threads, " << cv::getCPUFeaturesLine());
    LIVIM_LOG_INFO("Qt " << qVersion() << ", OpenCV " << CV_VERSION);
    if (!qGuiApp) return;
    LIVIM_LOG_INFO("display platform " << QGuiApplication::platformName().toStdString());
    for (const QScreen* s : QGuiApplication::screens())
        LIVIM_LOG_INFO("screen " << s->name().toStdString() << ": " << s->size().width() << 'x'
                                 << s->size().height() << ", scale " << s->devicePixelRatio() << ", "
                                 << s->refreshRate() << " Hz");
}

void limitLogSize() {
    static bool full = false;
    if (full || g_logFile.isEmpty() || QFileInfo(g_logFile).size() < kMaxLogBytes) return;
    full = true;
    LIVIM_LOG_WARNING("the log is full, logging stops here");
    redirect(stderr, QProcess::nullDevice());
    redirect(stdout, QProcess::nullDevice());
}

} // namespace livim
