#include "network.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTimer>
#include <atomic>
#include <mutex>
#include <sstream>
#include <thread>

namespace kobalt::pocketbook {
namespace {
struct Attempt
{
    std::atomic<bool> done{ false };
    std::atomic<int> result{ 0 };
};

std::mutex attemptMutex;
std::shared_ptr<Attempt> pending;
std::atomic<bool> pingRunning{ false };

int connectionResult(int result)
{
    std::lock_guard<std::mutex> lock(attemptMutex);
    if (pending) {
        pending->result = result;
        pending->done = true;
        pending.reset();
    }
    return 0;
}

std::shared_ptr<Attempt> connectNetwork(const NetworkFunctions &functions)
{
    std::lock_guard<std::mutex> lock(attemptMutex);
    if (pending)
        return pending; // Reuse the firmware attempt across cancellation/reopening.
    auto attempt = std::make_shared<Attempt>();
    pending = attempt;
    try {
        std::thread([functions] {
            int result = -1;
            try {
                result = functions.wake();
            } catch (...) {
            }
            if (result != 0) {
                connectionResult(result);
                return;
            }
            // NetConnectAsync belongs to the GUI thread; WiFiPower can block
            // waiting for netagent and must finish on the worker first.
            QMetaObject::invokeMethod(
                    QCoreApplication::instance(),
                    [functions] {
                        int result = -1;
                        try {
                            result = functions.connect(connectionResult);
                        } catch (...) {
                        }
                        if (result != 0)
                            connectionResult(result);
                    },
                    Qt::QueuedConnection);
        }).detach();
    } catch (...) {
        attempt->result = -1;
        attempt->done = true;
        pending.reset();
    }
    return attempt;
}

void pingNetwork(const std::function<void()> &ping)
{
    if (pingRunning.exchange(true))
        return;
    try {
        std::thread([ping] {
            try {
                ping();
            } catch (...) {
            }
            pingRunning = false;
        }).detach();
    } catch (...) {
        pingRunning = false;
    }
}

class Access final : public NetworkAccess
{
    NetworkFunctions functions;
    NetworkTiming timing;
    QTimer timer;
    QElapsedTimer elapsed;
    qint64 nextPing = 0;
    Ready completion;
    std::shared_ptr<Attempt> attempt;
    bool active = false;

    void finish(QString error)
    {
        auto callback = std::move(completion);
        completion = {};
        if (!error.isEmpty())
            stop();
        callback(std::move(error));
    }

    void poll()
    {
        if (completion) {
            // A callback may precede DHCP, or never arrive despite a usable
            // connection. Only the firmware status AND a route permit HTTP.
            if (functions.ready()) {
                pingNetwork(functions.ping);
                nextPing = elapsed.elapsed() + timing.keepalive;
                finish({});
                return;
            }
            if (elapsed.elapsed() >= timing.timeout) {
                finish("Wi-Fi connection timed out. Check PocketBook Wi-Fi settings and retry.");
                return;
            }
            if (attempt && attempt->done && attempt->result != 0) {
                finish("Wi-Fi connection failed (network " + QString::number(attempt->result)
                       + "). Try again.");
                return;
            }
        } else if (active && elapsed.elapsed() >= nextPing) {
            pingNetwork(functions.ping);
            nextPing = elapsed.elapsed() + timing.keepalive;
        }
    }

public:
    Access(NetworkFunctions functions, NetworkTiming timing)
        : functions(std::move(functions)), timing(timing)
    {
        QObject::connect(&timer, &QTimer::timeout, &timer, [this] { poll(); });
    }

    ~Access() override { stop(); }

    void start(Ready ready) override
    {
        stop();
        completion = std::move(ready);
        active = true;
        functions.keepAwake(true);
        elapsed.start();
        if (!functions.ready())
            attempt = connectNetwork(functions);
        timer.start(timing.poll);
        poll();
    }

    void stop() override
    {
        timer.stop();
        completion = {};
        attempt.reset();
        if (active) {
            active = false;
            functions.keepAwake(false);
        }
    }
};
} // namespace

std::unique_ptr<NetworkAccess> makeNetworkAccess(NetworkFunctions functions, NetworkTiming timing)
{
    return std::make_unique<Access>(std::move(functions), timing);
}

namespace {
class SyncConnection final : public SyncNetwork
{
    NetworkFunctions functions;
    std::unique_ptr<NetworkAccess> access;

public:
    SyncConnection(NetworkFunctions functions, NetworkTiming timing)
        : functions(std::move(functions)), access(makeNetworkAccess(this->functions, timing))
    {
    }

    bool connected() const override { return functions.ready(); }

    void prepare(bool, std::function<void(bool)> finished) override
    {
        access->start(
                [finished = std::move(finished)](QString error) { finished(error.isEmpty()); });
    }

    void cancel() override { access->stop(); }

    void release() override { access->stop(); }
};
} // namespace

std::unique_ptr<SyncNetwork> makeSyncNetwork(NetworkFunctions functions, NetworkTiming timing)
{
    return std::make_unique<SyncConnection>(std::move(functions), timing);
}

bool hasDefaultRoute(std::istream &routes)
{
    std::string line;
    while (std::getline(routes, line)) {
        std::istringstream row(line);
        std::string interface, destination, gateway, mask;
        unsigned flags = 0, refs = 0, uses = 0, metric = 0;
        if (row >> interface >> destination >> gateway >> std::hex >> flags >> std::dec >> refs
            >> uses >> metric >> mask)
            if (interface != "lo" && destination == "00000000" && mask == "00000000" && (flags & 1)
                && !(flags & 0x200))
                return true;
    }
    return false;
}
} // namespace kobalt::pocketbook
