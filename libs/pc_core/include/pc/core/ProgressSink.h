#pragma once

namespace pc::core {

// Wird von jeder langen Operation (Import, Registrierung, KI) uebergeben.
class ProgressSink {
public:
    virtual ~ProgressSink() = default;
    virtual void report(int percent) = 0;          // 0..100
    virtual bool isCancelled() const = 0;
};

}  // namespace pc::core
