// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QThread>
#include <QVariantMap>

class AndroidBackend final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool catalogBusy READ catalogBusy NOTIFY changed)
    Q_PROPERTY(QString operationAction READ operationAction NOTIFY changed)
    Q_PROPERTY(QString operationIdentifier READ operationIdentifier NOTIFY changed)
    Q_PROPERTY(QString operationLabel READ operationLabel NOTIFY changed)
    Q_PROPERTY(QString stage READ stage NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantList sections READ sections NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList featured READ featured NOTIFY catalogChanged)
    Q_PROPERTY(QStringList categories READ categories NOTIFY catalogChanged)
    Q_PROPERTY(qint64 lastSync READ lastSync NOTIFY catalogChanged)

public:
    explicit AndroidBackend(QObject *parent = nullptr);
    ~AndroidBackend() override;
    bool busy() const { return m_worker != nullptr; }
    bool catalogBusy() const { return busy() && m_catalogRequest; }
    QString operationAction() const { return m_operationAction; }
    QString operationIdentifier() const { return m_operationIdentifier; }
    QString operationLabel() const;
    QString stage() const { return m_stage; }
    QString error() const { return m_error; }
    QVariantList sections() const { return m_sections; }
    QVariantList featured() const { return m_featured; }
    QStringList categories() const { return m_categories; }
    qint64 lastSync() const { return m_lastSync; }
    Q_INVOKABLE bool inventoryReset() const;
    Q_INVOKABLE bool needsSetup() const;
    Q_INVOKABLE void request(const QString &action, bool izzy, const QVariantMap &app);
    Q_INVOKABLE QVariantList filter(const QString &query, const QString &category, int mode) const;
    Q_INVOKABLE QVariantMap details(const QString &identifier) const;

signals:
    void changed();
    void catalogChanged();
    void setupCompleted();
    void launchUnconfirmed();
    void operationError(const QString &action, const QString &name, bool unconfirmed);

private:
    bool m_izzy = false;
    QString m_pendingBrowse;
    bool m_catalogRequest = false;
    QString m_operationAction;
    QString m_operationIdentifier;
    QString m_stage;
    QString m_error;
    QStringList m_launchers;
    QStringList m_categories;
    QVariantList m_sections;
    QVariantList m_featured;
    QVariantList m_rows;
    qint64 m_lastSync = 0;
    QThread *m_worker = nullptr;
};
