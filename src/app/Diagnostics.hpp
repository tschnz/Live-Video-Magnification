#pragma once

#include <QString>

namespace livim {

// Sends stdout and stderr to a new log file, unless stderr is a terminal. Call it before QApplication, so
// that a failed Qt start is logged too.
void startLog();

// Empty when nothing is logged to a file.
QString logFilePath();

void logSystemInfo();

// Stops logging once the file is too large. Call it from time to time.
void limitLogSize();

} // namespace livim
