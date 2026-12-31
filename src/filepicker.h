// Opens and saves files through xdg-desktop-portal, the way a Wayland app should.
#pragma once

#include <QObject>
#include <QUrl>
#include <QVariant>

// The chooser's "filters" option, in the exact D-Bus type the portal demands.
QVariant chooserFilters();

class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr);

    Q_INVOKABLE void open(const QString &title = {});
    // Asks where to put a file; `name` is what it is called unless the user says otherwise.
    Q_INVOKABLE void save(const QString &title, const QString &name);

signals:
    void picked(const QUrl &url);
    void placed(const QUrl &url); // where save() may write
    void failed(const QString &message);

private slots:
    void onResponse(uint response, const QVariantMap &results);

private:
    void ask(const char *method, const QString &title, QVariantMap options);

    bool m_saving = false;
    QString m_requestPath;
};
