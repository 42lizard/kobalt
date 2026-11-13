#pragma once
#include "platform/api/network_access.h"
#include "platform/api/sync_network.h"
#include <istream>
#include <memory>

namespace kobalt::pocketbook {
// Firmware calls have process lifetime: workers must never capture a reader
// or session. InkView exposes one callback slot without userdata or cancellation.
struct NetworkFunctions
{
    std::function<int()> wake;
    std::function<int(int (*)(int))> connect;
    std::function<bool()> ready;
    std::function<void()> ping;
    std::function<void(bool)> keepAwake;
};

struct NetworkTiming
{
    int timeout = 60000, keepalive = 30000, poll = 200;
};

std::unique_ptr<NetworkAccess> makeNetworkAccess(NetworkFunctions functions,
                                                 NetworkTiming timing = {});
std::unique_ptr<SyncNetwork> makeSyncNetwork(NetworkFunctions functions, NetworkTiming timing = {});
bool hasDefaultRoute(std::istream &routes);
} // namespace kobalt::pocketbook
