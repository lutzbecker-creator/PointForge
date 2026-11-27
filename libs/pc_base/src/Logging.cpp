#include <pc/base/Logging.h>
#include <iostream>

namespace pc::base {

void log(LogLevel level, const std::string& message)
{
    const char* tag = "INFO";
    if (level == LogLevel::Warning) tag = "WARN";
    if (level == LogLevel::Error)   tag = "ERROR";
    std::cerr << "[" << tag << "] " << message << std::endl;
}

}  // namespace pc::base
