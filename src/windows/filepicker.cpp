// Opens and saves files through Windows' own dialog.
#include "filepicker.h"

#include "com.h"

#include <QGuiApplication>
#include <QWindow>

#include <shobjidl.h>

QVariant chooserFilters() { return {}; }

FilePicker::FilePicker(QObject *parent) : QObject(parent) {}

void FilePicker::open(const QString &title) {
    const ComScope com;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        emit failed(tr("The file chooser did not open. Drag the file into the window instead."));
        return;
    }
    const std::wstring heading = (title.isEmpty() ? tr("Import REW filters") : title).toStdWString();
    const std::wstring texts = tr("Filters and calibrations").toStdWString(), all = tr("All files").toStdWString();
    const COMDLG_FILTERSPEC kinds[] = {{texts.c_str(), L"*.txt;*.json;*.csv;*.cal;*.omn;*.omm;*.frd"}, {all.c_str(), L"*.*"}};
    dialog->SetTitle(heading.c_str());
    dialog->SetFileTypes(2, kinds);

    const QWindow *window = QGuiApplication::focusWindow();
    const HRESULT shown = dialog->Show(window ? reinterpret_cast<HWND>(window->winId()) : nullptr);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return;
    ComPtr<IShellItem> item;
    PWSTR path = nullptr;
    if (FAILED(shown) || FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        emit failed(tr("No file was chosen."));
        return;
    }
    const QUrl url = QUrl::fromLocalFile(QString::fromWCharArray(path));
    CoTaskMemFree(path);
    emit picked(url);
}

void FilePicker::save(const QString &title, const QString &name) {
    const ComScope com;
    ComPtr<IFileSaveDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        emit failed(tr("The file chooser did not open."));
        return;
    }
    const std::wstring heading = title.toStdWString(), called = name.toStdWString();
    const std::wstring ending = name.section('.', -1).toStdWString(), pattern = L"*." + ending;
    const COMDLG_FILTERSPEC kinds[] = {{pattern.c_str(), pattern.c_str()}};
    dialog->SetTitle(heading.c_str());
    dialog->SetFileTypes(1, kinds);
    dialog->SetDefaultExtension(ending.c_str());
    dialog->SetFileName(called.c_str());

    const QWindow *window = QGuiApplication::focusWindow();
    const HRESULT shown = dialog->Show(window ? reinterpret_cast<HWND>(window->winId()) : nullptr);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return;
    ComPtr<IShellItem> item;
    PWSTR path = nullptr;
    if (FAILED(shown) || FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        emit failed(tr("No file was chosen."));
        return;
    }
    const QUrl url = QUrl::fromLocalFile(QString::fromWCharArray(path));
    CoTaskMemFree(path);
    emit placed(url);
}

void FilePicker::ask(const char *, const QString &, QVariantMap) {}
void FilePicker::onResponse(uint, const QVariantMap &) {}
