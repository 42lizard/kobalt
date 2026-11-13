#pragma once
#include <QString>
#include <functional>

namespace kobalt {
// An on-demand network lease. start completes on the calling Qt thread with
// an empty error when requests may begin. stop releases power protection and
// suppresses completion; both stop and destruction must remain nonblocking.
class NetworkAccess
{
public:
    using Ready = std::function<void(QString error)>;
    virtual ~NetworkAccess() = default;
    virtual void start(Ready ready) = 0;
    virtual void stop() = 0;
};
} // namespace kobalt
