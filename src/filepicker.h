// Opens files through xdg-desktop-portal, the way a Wayland app should.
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

signals:
    void picked(const QUrl &url);
    void failed(const QString &message);

private slots:
    void onResponse(uint response, const QVariantMap &results);

private:
    QString m_requestPath;
};
