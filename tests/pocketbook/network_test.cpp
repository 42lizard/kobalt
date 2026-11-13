#include "platforms/pocketbook/network.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <atomic>
#include <sstream>

using namespace kobalt;
using namespace kobalt::pocketbook;

namespace {
void require(bool value, const char *message)
{
    if (!value)
        qFatal("%s", message);
}

template <class Condition>
void await(Condition condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition() && timer.elapsed() < 2000) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    require(condition(), "network test deadline");
}

struct Firmware
{
    std::atomic<int> wakes{ 0 }, pings{ 0 };
    std::atomic<bool> blockWake{ false }, blockPing{ false }, pingExited{ false };
    bool route = false;
    int holds = 0, connections = 0;
    int wakeResult = 0, connectResult = 0;
    int (*callback)(int) = nullptr;
};

NetworkFunctions functions(const std::shared_ptr<Firmware> &state)
{
    return { [state] {
                ++state->wakes;
                require(QThread::currentThread() != QCoreApplication::instance()->thread(),
                        "radio wake must run off UI thread");
                while (state->blockWake)
                    QThread::msleep(1);
                return state->wakeResult;
            },
             [state](int (*callback)(int)) {
                 require(QThread::currentThread() == QCoreApplication::instance()->thread(),
                         "connect uses UI thread");
                 require(state->wakes == 1, "radio wake precedes connection");
                 ++state->connections;
                 state->callback = callback;
                 return state->connectResult;
             },
             [state] { return state->route; },
             [state] {
                 require(QThread::currentThread() != QCoreApplication::instance()->thread(),
                         "keepalive must run off UI thread");
                 ++state->pings;
                 while (state->blockPing)
                     QThread::msleep(1);
                 state->pingExited = true;
             },
             [state](bool active) {
                 state->holds += active ? 1 : -1;
                 require(state->holds >= 0, "balanced power holds");
             } };
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const NetworkTiming timing{ 5000, 10, 1 };
    const NetworkTiming timeoutTiming{ 80, 10, 1 };
    {
        std::istringstream absent("Iface Destination Gateway Flags RefCnt Use Metric Mask\n"
                                  "lo 00000000 00000000 0001 0 0 0 00000000\n"
                                  "wlan0 00000000 00000000 0201 0 0 0 00000000\n"
                                  "wlan0 00000000 00000000 0000 0 0 0 00000000\n"
                                  "wlan0 00000000 00000000 0001 0 0 0 00FFFFFF\n");
        require(!hasDefaultRoute(absent),
                "loopback, rejected, down and subnet routes are not ready");
        std::istringstream ready("wlan0 00000000 0101A8C0 0003 0 0 600 00000000\n");
        require(hasDefaultRoute(ready), "active default route is ready");
    }
    {
        auto state = std::make_shared<Firmware>();
        auto network = makeSyncNetwork(functions(state), timing);
        require(!network->connected(), "sync starts offline");
        bool completed = false;
        network->prepare(true, [&](bool ready) {
            require(ready, "sync connection ready");
            completed = true;
        });
        await([&] { return state->callback; });
        state->callback(0);
        require(!completed, "sync waits for a route");
        state->route = true;
        await([&] { return completed; });
        require(network->connected() && state->holds == 1,
                "sync retains network while requesting progress");
        network->release();
        require(state->holds == 0, "sync completion releases power hold");
    }
    {
        auto state = std::make_shared<Firmware>();
        auto network = makeSyncNetwork(functions(state), timing);
        network->prepare(false, [&](bool) { require(false, "cancelled sync must not complete"); });
        network->cancel();
        require(state->holds == 0, "sync cancellation releases power hold");
        await([&] { return state->callback; });
        state->callback(-1);
    }
    {
        auto state = std::make_shared<Firmware>();
        auto access = makeNetworkAccess(functions(state), timing);
        bool completed = false;
        access->start([&](QString error) {
            require(error.isEmpty(), "wake succeeds");
            completed = true;
        });
        require(state->holds == 1, "standby hold starts before asynchronous radio wake");
        await([&] { return state->callback; });
        state->callback(0);
        QCoreApplication::processEvents();
        require(!completed, "successful callback alone cannot start HTTP before DHCP route");
        state->route = true;
        await([&] { return completed; });
        await([&] { return state->pings >= 2; });
        require(state->holds == 1, "keepalive and standby hold remain during HTTP");
        access->stop();
        require(state->holds == 0, "stop releases standby protection");
    }
    {
        auto state = std::make_shared<Firmware>();
        state->blockWake = true;
        auto access = makeNetworkAccess(functions(state), timeoutTiming);
        int completions = 0;
        access->start([&](QString error) {
            require(error.contains("timed out"), "blocked firmware times out");
            ++completions;
        });
        await([&] { return state->wakes == 1; });
        await([&] { return completions == 1; });
        require(state->holds == 0, "timeout releases protection while wake is blocked");
        access->start([&](QString error) {
            require(error.isEmpty(), "successor connects");
            ++completions;
        });
        access->stop();
        access.reset();
        require(state->holds == 0 && state->wakes == 1,
                "cancel and destruction do not block or duplicate the attempt");
        state->blockWake = false;
        await([&] { return state->callback; });
        state->callback(0); // Late firmware callback after the reader is gone.
        QCoreApplication::processEvents();
        require(completions == 1, "late callback cannot revive cancelled work");
    }
    {
        auto state = std::make_shared<Firmware>();
        auto access = makeNetworkAccess(functions(state), timing);
        bool completed = false;
        access->start([&](QString error) {
            require(error.isEmpty(), "ready route is sufficient without callback");
            completed = true;
        });
        await([&] { return state->callback; });
        state->route = true;
        await([&] { return completed; });
        state->callback(0);
        access.reset();
        require(state->holds == 0, "destruction after success releases protection");
    }
    {
        auto state = std::make_shared<Firmware>();
        state->wakeResult = -7;
        auto access = makeNetworkAccess(functions(state), timing);
        bool completed = false;
        access->start([&](QString error) {
            require(error.contains("-7"), "wake failure preserves status");
            completed = true;
        });
        await([&] { return completed; });
        require(state->connections == 0 && state->holds == 0,
                "failed wake starts no connection and releases power");
    }
    for (const bool immediate : { false, true }) {
        auto state = std::make_shared<Firmware>();
        if (immediate)
            state->connectResult = -9;
        auto access = makeNetworkAccess(functions(state), timing);
        bool completed = false;
        access->start([&](QString error) {
            require(error.contains("-9"), "connection return/callback failure preserves status");
            completed = true;
        });
        await([&] { return state->callback; });
        if (!immediate)
            state->callback(-9);
        await([&] { return completed; });
        require(state->holds == 0, "connection errors release standby");
    }
    {
        auto state = std::make_shared<Firmware>();
        auto access = makeNetworkAccess(functions(state), timeoutTiming);
        bool completed = false;
        access->start([&](QString error) {
            require(error.contains("timed out"), "callback success without route still times out");
            completed = true;
        });
        await([&] { return state->callback; });
        state->callback(0);
        await([&] { return completed; });
        require(state->holds == 0, "route timeout releases standby");
    }
    {
        auto state = std::make_shared<Firmware>();
        state->route = true;
        state->blockPing = true;
        auto access = makeNetworkAccess(functions(state), timing);
        bool completed = false;
        access->start([&](QString error) {
            require(error.isEmpty(), "already-online network proceeds");
            completed = true;
        });
        await([&] { return completed && state->pings == 1; });
        QElapsedTimer timer;
        timer.start();
        await([&] { return timer.elapsed() > timing.keepalive * 3; });
        require(state->pings == 1 && state->wakes == 0 && state->connections == 0,
                "already online skips wake, and blocked keepalive cannot accumulate workers");
        access->stop();
        require(state->holds == 0, "blocked ping cannot prevent cancellation");
        state->blockPing = false;
        await([&] { return state->pingExited.load(); });
    }
}
