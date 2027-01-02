#include "Platform.h"

#include <QFileDialog>

#ifdef Q_OS_WASM
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QTimer>
#include <emscripten.h>
#endif

namespace platform {

#ifdef Q_OS_WASM

void chooseFileToOpen(QWidget*, const QString&, const QString& filter,
                      std::function<void(const QString&)> open)
{
    QFileDialog::getOpenFileContent(filter, [open](const QString& name, const QByteArray& content) {
        if (name.isEmpty()) return;
        // Leave the browser's callback first: @p open may show a dialog and wait for it.
        QTimer::singleShot(0, qApp, [open, name, content] {
            const QString path = downloadPath(name);
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) {
                QMessageBox::warning(nullptr, "Cannot open file", file.errorString());
                return;
            }
            file.close();
            open(path);
        });
    });
}

QString downloadPath(const QString& fileName)
{
    QDir().mkpath("/tmp/rfdude");
    return "/tmp/rfdude/" + QFileInfo(fileName).fileName();
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"  // EM_ASM arguments
void setUnsavedChanges(bool unsaved)
{
    EM_ASM({ window.onbeforeunload = $0 ? (event) => event.preventDefault() : null; }, unsaved ? 1 : 0);
}
#pragma clang diagnostic pop

void finishSave(const QString& path)
{
    QFile file(path);
    if (file.open(QIODevice::ReadOnly))
        QFileDialog::saveFileContent(file.readAll(), QFileInfo(path).fileName());
}

#else

void chooseFileToOpen(QWidget* parent, const QString& title, const QString& filter,
                      std::function<void(const QString&)> open)
{
    const QString path = QFileDialog::getOpenFileName(parent, title, {}, filter);
    if (!path.isEmpty()) open(path);
}

void finishSave(const QString&) {}

#endif

}
