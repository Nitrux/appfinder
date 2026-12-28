// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QJsonObject>
#include <QVariantMap>
#include <functional>
#include <optional>

namespace Android
{
struct Result {
    QVariantList rows;
    QString error;
    qint64 lastSync = 0;
    bool catalog = false;
    QStringList launchers{};
};

using Progress = std::function<void(const QString &)>;
struct Source {
    QString name;
    QString url;
    QByteArray fingerprint;
};

class Worker
{
public:
    virtual ~Worker() = default;
    virtual QString imageType() const;
    virtual bool initialized();
    static bool hasData();
    static QStringList exportedLaunchers();
    static bool cacheFresh(bool izzy);
    Result cachedCatalog(bool izzy);
    Result execute(const QString &action, bool izzy, const QVariantMap &app, const Progress &progress);

protected:
    virtual QJsonObject repository(const Source &source, bool refresh);
    virtual void downloadFile(const Source &source, const QJsonObject &info, const QString &path);
    virtual QString run(QStringList arguments, bool privileged = false, int timeout = 90000,
                        const Progress &downloadProgress = {}, const Progress &onSystemInventory = {});
    virtual void startSession();
    virtual std::optional<bool> hasWindow(const QString &key);

private:
    bool m_cacheOnly = false;
    QJsonObject m_categoryNames;
    void ready(const Progress &progress);
    bool waitForLauncher(const QString &key);
    void manage(const QString &action, const Source &source, const QVariantMap &app,
                const QString &statePath, QJsonObject &state, const Progress &progress);
    Result catalog(bool izzy, bool refresh, const QJsonObject &state, const Progress &progress);
};

// Shared with the native repository and compatibility tests.
QJsonObject signedEntry(const QString &source, const QByteArray &jar);
QJsonObject release(const QJsonObject &package, int sdk, const QStringList &abis);
int imageDownloadPercent(const QByteArray &output);
QJsonObject versions(const QString &output);
}
