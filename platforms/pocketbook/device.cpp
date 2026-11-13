#include "device.h"
#include "network.h"

#include "platform/api/kobo_refresh.h"
#include "platforms/desktop/services.h"

#include <QApplication>
#include <QFile>
#include <QInputMethod>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <cerrno>
#include <fstream>

#ifndef KOBALT_POCKETBOOK_HOST
#  include <inkview.h>
#endif

namespace kobalt::pocketbook {
namespace {
void holdAwake(bool network, bool active)
{
#ifndef KOBALT_POCKETBOOK_HOST
    static bool readerActive = false;
    static int networkHolds = 0;
    const bool before = readerActive || networkHolds > 0;
    if (network)
        networkHolds += active ? 1 : -1;
    else
        readerActive = active;
    const bool after = readerActive || networkHolds > 0;
    if (before != after) {
        if (!after)
            BanSleep(1);
        iv_sleepmode(after ? 0 : 1);
    }
#else
    Q_UNUSED(network);
    Q_UNUSED(active);
#endif
}
} // namespace

void bookReady(const QString &path, const QString &title)
{
#ifndef KOBALT_POCKETBOOK_HOST
    const auto file = QFile::encodeName(path);
    const auto caption = (title + " — Kobalt").toUtf8();
    SetSubtaskInfo(GetCurrentTask(), 0, caption.constData(), file.constData());
    BookReady(file.constData());
    AddLastOpen(file.constData());
#else
    Q_UNUSED(path);
    Q_UNUSED(title);
#endif
}

bool openNativeBook(const QString &path)
{
#ifndef KOBALT_POCKETBOOK_HOST
    const auto file = QFile::encodeName(path);
    const char *args[] = { "/ebrmain/bin/eink-reader.app", file.constData() };
    return OpenTask(args[0], 2, args, TASK_MAKEACTIVE) >= 0;
#else
    Q_UNUSED(path);
    return false;
#endif
}

QSize initialize()
{
#ifdef KOBALT_POCKETBOOK_HOST
    return { 1404, 1872 };
#else
    InitInkview(TASK_MAKEACTIVE);
    return { ScreenWidth(), ScreenHeight() - PanelHeight() };
#endif
}

void keepAwake(bool active)
{
    holdAwake(false, active);
}

QSize rotate(Qt::ScreenOrientation orientation)
{
#ifndef KOBALT_POCKETBOOK_HOST
    switch (orientation) {
    case Qt::PortraitOrientation:
        SetOrientation(ROTATE0);
        break;
    case Qt::LandscapeOrientation:
        SetOrientation(ROTATE90);
        break;
    case Qt::InvertedPortraitOrientation:
        SetOrientation(ROTATE180);
        break;
    case Qt::InvertedLandscapeOrientation:
        SetOrientation(ROTATE270);
        break;
    default:
        break;
    }
    return { ScreenWidth(), ScreenHeight() - PanelHeight() };
#else
    const bool landscape = orientation == Qt::LandscapeOrientation
            || orientation == Qt::InvertedLandscapeOrientation;
    return landscape ? QSize(1872, 1404) : QSize(1404, 1872);
#endif
}

namespace {
class Keyboard final : public KeyboardController
{
public:
    explicit Keyboard(QLineEdit *editor) : editor(editor) { }

    bool show() override
    {
        if (!editor) {
            return false;
        }
        editor->setFocus();
        QGuiApplication::inputMethod()->show();
        return true;
    }

    void hide() override { QGuiApplication::inputMethod()->hide(); }

    void place() override { }

private:
    QPointer<QLineEdit> editor;
};
} // namespace

ReaderHostServices readerServices()
{
    auto services = desktop::readerHostServices();
#ifndef KOBALT_POCKETBOOK_HOST
    const auto networkFunctions = NetworkFunctions{
        [] { return WiFiPower(1); }, [](int (*callback)(int)) { return NetConnectAsync(callback); },
        [] {
            std::ifstream routes("/proc/net/route");
            return (QueryNetwork() & NET_CONNECTED) && hasDefaultRoute(routes);
        },
        [] { NetMgrPing(); }, [](bool active) { holdAwake(true, active); }
    };
    services.networkAccess = [networkFunctions] { return makeNetworkAccess(networkFunctions); };
    services.syncNetwork = [networkFunctions] { return makeSyncNetwork(networkFunctions); };
#endif
    services.deviceName = QStringLiteral("PocketBook InkPad Color 3");
    services.rightClickAnnotations = false;
    services.desktopUi = false;
    services.downloadableDictionaries = true;
    services.browserAvailable = [] { return false; };
    services.openBrowser = [](const QUrl &, QWidget *) { return false; };
    services.buttonControls = [] {
        return pageButtons::Buttons{ { "page_upper", "buttons.upper", Qt::Key_PageUp, -1 },
                                     { "page_lower", "buttons.lower", Qt::Key_PageDown, 1 } };
    };
    services.pageButtons = [] { return true; };
    services.pageButtonDirection = [](QKeyEvent *event) {
        switch (event->key()) {
        case Qt::Key_PageDown:
            return 1;
        case Qt::Key_PageUp:
            return -1;
        default:
            return 0;
        }
    };
    services.keyboard = [](QWidget *, QLineEdit *editor) {
        return std::make_unique<Keyboard>(editor);
    };
#ifndef KOBALT_POCKETBOOK_HOST
    services.battery = [] { return BatteryStatus{ GetBatteryPower(), IsCharging() != 0 }; };
#endif
    return services;
}
} // namespace kobalt::pocketbook
