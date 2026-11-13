#pragma once
#include "app/reader_interface.h"
#include "platforms/standalone/reader.h"
#include "platforms/standalone/start_screen.h"
#include "library/library_store.h"

#include <QWidget>

class QStackedLayout;

namespace kobalt::standalone {
class WidgetCanvas;
}

namespace kobalt::pocketbook {
class Window final : public QWidget
{
    Q_OBJECT
public:
    Window(storage::Paths paths, EngineFontInputs fonts, QString placeholder,
           std::function<ReaderHostServices()> services = {});
    ~Window() override;
    void openBook(const QString &path);

    bool idle() const { return controller.idle(); }

signals:
    void bookOpened();
    void bookFailed(QString error);

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    std::function<ReaderHostServices()> hostServices;
    standalone::ReaderController controller;
    library::Store store;
    standalone::StartScreen *start;
    bool fromLibrary = false, openingFailed = false;
    QString openedKey;
    void openFromLibrary(const QString &path);
    void returnFromReader();
    void recordProgress();
    QStackedLayout *stack;
    std::unique_ptr<ReaderOpeningView> opening;
    QString bookPath;
    standalone::WidgetCanvas *canvas;
    bool closing = false;
    bool repairPending = false;
};
} // namespace kobalt::pocketbook
