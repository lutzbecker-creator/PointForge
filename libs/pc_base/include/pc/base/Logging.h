#pragma once
#include <string>

namespace pc::base {

enum class LogLevel { Info, Warning, Error };

// Schreibt eine Zeile nach stderr. Spaeter austauschbar gegen ein Logging-Backend.
void log(LogLevel level, const std::string& message);

inline void logInfo(const std::string& m)    { log(LogLevel::Info, m); }
inline void logWarning(const std::string& m) { log(LogLevel::Warning, m); }
inline void logError(const std::string& m)   { log(LogLevel::Error, m); }

}  // namespace pc::base
