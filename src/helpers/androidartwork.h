// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QCache>
#include <QNetworkAccessManager>
#include <QQuickAsyncImageProvider>
#include <QThreadPool>
#include <functional>

class AndroidArtwork final : public QQuickAsyncImageProvider
{
    Q_OBJECT
    Q_PROPERTY(QString accent READ accent NOTIFY accentChanged)

public:
    explicit AndroidArtwork(std::function<QString(const QImage &)> extract);
    ~AndroidArtwork() override;
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &size) override;
    Q_INVOKABLE void prepare(const QVariantMap &current, const QVariantMap &next, bool screenshots);
    QString accent() const { return m_accent; }

signals:
    void accentChanged();

private:
    class Response;
    enum Priority { Next, Visible, Featured };
    struct Job {
        QString id;
        QString path;
        QUrl url;
        QByteArray hash;
        qint64 size;
        Priority priority;
        QList<Response *> consumers;
    };
    struct Image {
        QImage pixels;
        QString accent;
    };
    void enqueue(const QString &id, Priority priority, Response *response = nullptr);
    void decode(const Job &job, QByteArray bytes = {});
    void pump();
    void complete(const QString &id, const Image &image);
    void setAccent(const QString &color);

    std::function<QString(const QImage &)> m_extract;
    QNetworkAccessManager m_network;
    QThreadPool m_pool;
    QCache<QString, Image> m_images{48 * 1024};
    QHash<QString, Job> m_jobs;
    QStringList m_waiting;
    QString m_current;
    QString m_accent;
    QString m_directory;
    qint64 m_downloaded = 0;
    int m_active = 0;
    int m_preloading = 0;
};
