#pragma once

#include <QString>

#include <functional>

class QWidget;

/// @brief What differs between the desktop application and the web (WebAssembly) build.
/// @details A web page has no access to the user's files or programs. Files are uploaded into
/// the in-memory file system to be read, and written there to be offered as downloads, so the
/// rest of the application keeps working with paths.
namespace platform {

/// @brief Lets the user choose a file and calls @p open with its path.
/// @details Nothing is called if the user cancels. On the desktop @p open runs before this
/// returns; in the browser it runs later, so @p open must not rely on the caller's locals
/// unless it checks that they still exist.
void chooseFileToOpen(QWidget* parent, const QString& title, const QString& filter,
                      std::function<void(const QString& path)> open);

#ifdef Q_OS_WASM
/// @brief Path in the in-memory file system for a file the user is going to download.
QString downloadPath(const QString& fileName);
/// @brief Makes the browser ask before the page is left with unsaved changes.
void setUnsavedChanges(bool unsaved);
#endif

/// @brief Call after a file was written. In the browser it downloads the file.
void finishSave(const QString& path);

}
