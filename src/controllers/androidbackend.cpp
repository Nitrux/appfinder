// SPDX-License-Identifier: BSD-3-Clause
#include "androidbackend.h"
#include "../helpers/android.h"

#include <QCoreApplication>
#include <QDebug>
#include <QHash>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

AndroidBackend::AndroidBackend(QObject *parent) : QObject(parent)
{
}

AndroidBackend::~AndroidBackend()
{
    if (m_worker) {
        m_worker->requestInterruption();
        m_worker->wait();
    }
}

bool AndroidBackend::inventoryReset() const
{
    return m_lastSync > 0 && !Android::Worker::hasData();
}

bool AndroidBackend::needsSetup() const
{
    return !Android::Worker().initialized();
}

QString AndroidBackend::operationLabel() const
{
    if (m_stage.startsWith(u"init:"_s))
        return QCoreApplication::translate("AndroidBackend", "Downloading… %1%").arg(m_stage.mid(5));
    if (m_stage == u"init"_s || m_stage == u"setup-start"_s)
        return QCoreApplication::translate("AndroidBackend", "Setting up Waydroid…");
    if (m_operationAction == u"android-install"_s)
        return QCoreApplication::translate("AppHubBackend", "Installing");
    if (m_operationAction == u"android-update"_s)
        return QCoreApplication::translate("AppHubBackend", "Updating");
    if (m_operationAction == u"android-remove"_s)
        return QCoreApplication::translate("AppHubBackend", "Removing");
    return {};
}

void AndroidBackend::request(const QString &action, bool izzy, const QVariantMap &app)
{
    const bool installed = action == u"installed"_s;
    const bool browse = action == u"browse"_s || installed;
    if (browse && m_izzy != izzy) {
        m_izzy = izzy;
        m_pendingBrowse.clear();
        m_rows.clear();
        m_categories.clear();
        m_featured.clear();
        m_sections.clear();
        m_lastSync = 0;
        m_error.clear();
        emit catalogChanged();
    }
    if (busy()) {
        if (browse && (installed || m_rows.isEmpty() || inventoryReset()))
            m_pendingBrowse = action;
        return;
    }
    const bool reuse = browse && !m_rows.isEmpty() && !inventoryReset();
    if (reuse && m_error.isEmpty() && (installed ? m_launchers == Android::Worker::exportedLaunchers()
                                                : Android::Worker::cacheFresh(izzy)))
        return;
    m_error.clear();
    m_catalogRequest = browse || action == u"refresh"_s;
    m_stage = action;
    if (action == u"install"_s || action == u"update"_s || action == u"remove"_s) {
        m_operationAction = u"android-"_s + action;
        m_operationIdentifier = app.value(u"identifier"_s).toString();
    }
    const auto publish = [this, action, izzy, name = app.value(u"name"_s).toString()](Android::Result result) {
        QMetaObject::invokeMethod(this, [this, action, izzy, name, result = std::move(result)]() mutable {
            // A switch can happen while a catalog or Waydroid operation is running.
            if (izzy != m_izzy && result.catalog)
                return;
            m_error = result.error;
            if (!m_error.isEmpty()) {
                qWarning().noquote() << "AppFinder Android:" << action << name << m_error;
                const bool unconfirmed = !m_operationAction.isEmpty() && m_stage == u"versions"_s && !result.catalog;
                const bool catalogError = result.catalog && action != u"launch"_s;
                emit operationError(catalogError ? u"browse"_s : action,
                                    catalogError ? (izzy ? u"IzzyOnDroid"_s : u"F-Droid"_s) : name, unconfirmed);
            }
            m_stage = action;
            if (result.catalog && !(!m_rows.isEmpty() && !m_error.isEmpty()
                                    && (action == u"browse"_s || action == u"refresh"_s))) {
                m_rows = std::move(result.rows);
                m_lastSync = result.lastSync;
                m_launchers = std::move(result.launchers);
                QHash<QString, QVariantList> groups;
                m_featured.clear();
                m_sections.clear();
                for (const auto &row : std::as_const(m_rows)) {
                    const auto app = row.toMap();
                    const auto categories = app.value(u"categories"_s).toStringList();
                    for (const auto &category : categories)
                        groups[category].append(row);
                    if (!app.value(u"screenshots"_s).toStringList().isEmpty()
                        && !app.value(u"summary"_s).toString().isEmpty() && !app.value(u"iconUrl"_s).toString().isEmpty())
                        m_featured.append(row);
                }
                const auto newest = [](const QVariant &a, const QVariant &b) {
                    return a.toMap().value(u"lastUpdated"_s).toLongLong() > b.toMap().value(u"lastUpdated"_s).toLongLong();
                };
                std::stable_sort(m_featured.begin(), m_featured.end(), newest);
                m_featured = m_featured.mid(0, 5);
                m_categories = groups.keys();
                std::sort(m_categories.begin(), m_categories.end(), [](const QString &a, const QString &b) {
                    return a.localeAwareCompare(b) < 0;
                });
                auto popular = m_categories;
                std::stable_sort(popular.begin(), popular.end(), [&groups](const QString &a, const QString &b) {
                    return groups.value(a).size() > groups.value(b).size();
                });
                for (const auto &category : popular.mid(0, 6)) {
                    auto &apps = groups[category];
                    std::stable_sort(apps.begin(), apps.end(), newest);
                    m_sections.append(QVariantMap{{u"title"_s, category}, {u"apps"_s, apps.mid(0, 12)},
                                                 {u"hasMore"_s, apps.size() > 12}});
                }
                emit catalogChanged();
            }
        }, Qt::QueuedConnection);
    };
    m_worker = QThread::create([this, action, izzy, app, publish, browse, reuse] {
        Android::Worker worker;
        if (browse && !reuse && !Android::Worker::cacheFresh(izzy)) {
            auto cached = worker.cachedCatalog(izzy);
            if (!cached.rows.isEmpty()) {
                cached.error.clear();
                publish(std::move(cached));
            }
        }
        auto result = worker.execute(action, izzy, app, [this](const QString &stage) {
            QMetaObject::invokeMethod(this, [this, stage] {
                if (stage == u"setup-ready"_s)
                    emit setupCompleted();
                else if (stage == u"launch-unconfirmed"_s)
                    emit launchUnconfirmed();
                m_stage = stage;
                emit changed();
            }, Qt::QueuedConnection);
        });
        publish(std::move(result));
    });
    m_worker->setParent(this);
    connect(m_worker, &QThread::finished, this, [this] {
        m_worker->deleteLater();
        m_worker = nullptr;
        const bool updated = m_operationAction == u"android-update"_s;
        m_operationAction.clear();
        m_operationIdentifier.clear();
        // Let Update All drain its original queue before reading the new catalog.
        if (updated)
            emit changed();
        if (busy())
            return;
        if (!m_pendingBrowse.isEmpty()) {
            const auto pending = std::exchange(m_pendingBrowse, QString());
            request(pending, m_izzy, {});
        }
        if (!updated && !busy())
            emit changed();
    });
    m_worker->start();
    emit changed();
}

QVariantMap AndroidBackend::details(const QString &identifier) const
{
    QVariantMap app;
    for (const auto &row : m_rows) {
        if (row.toMap().value(u"identifier"_s) == identifier) {
            app = row.toMap();
            break;
        }
    }
    if (app.isEmpty())
        return {};

    const auto categories = app.value(u"categories"_s).toStringList();
    QList<std::pair<int, QVariantMap>> matches;
    for (const auto &row : m_rows) {
        const auto candidate = row.toMap();
        if (candidate.value(u"identifier"_s) == identifier)
            continue;
        const auto other = candidate.value(u"categories"_s).toStringList();
        const int shared = std::count_if(other.begin(), other.end(), [&categories](const QString &category) {
            return categories.contains(category);
        });
        if (shared > 0)
            matches.append({shared, candidate});
    }
    std::stable_sort(matches.begin(), matches.end(), [](const auto &a, const auto &b) {
        if (a.first != b.first)
            return a.first > b.first;
        return a.second.value(u"lastUpdated"_s).toLongLong() > b.second.value(u"lastUpdated"_s).toLongLong();
    });
    QVariantList similar;
    for (const auto &match : matches.mid(0, 8)) {
        auto item = match.second;
        item.insert(u"screenshot"_s, item.value(u"screenshots"_s).toStringList().value(0));
        similar.append(item);
    }
    app.insert(u"similarApps"_s, similar);
    return app;
}

QVariantList AndroidBackend::filter(const QString &query, const QString &category, int mode) const
{
    QVariantList matches;
    for (const auto &row : m_rows) {
        const auto app = row.toMap();
        if ((mode != 1 && app.value(u"installedOnly"_s).toBool())
            || (mode == 1 && !app.value(u"installed"_s).toBool())
            || (mode == 2 && !app.value(u"update"_s).toBool())
            || (!category.isEmpty() && !app.value(u"categories"_s).toStringList().contains(category)))
            continue;
        if (query.isEmpty() || app.value(u"name"_s).toString().contains(query, Qt::CaseInsensitive)
            || app.value(u"identifier"_s).toString().contains(query, Qt::CaseInsensitive)
            || app.value(u"summary"_s).toString().contains(query, Qt::CaseInsensitive))
            matches.append(row);
    }
    return matches;
}
