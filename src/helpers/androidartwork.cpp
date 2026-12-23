// SPDX-License-Identifier: BSD-3-Clause
#include "androidartwork.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <atomic>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
// Only prune files owned by this cache. Keep the newest artwork across catalog updates.
void trimArtwork(const QString &directory)
{
    const auto files = QDir(directory).entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::Time);
    static const QRegularExpression artworkFile(u"^[0-9a-f]{64}$"_s);
    qint64 total = 0;
    for (const auto &file : files) {
        if (!artworkFile.match(file.fileName()).hasMatch())
            continue;
        total += file.size();
        if (total > 256 * 1024 * 1024 && QFile::remove(file.filePath()))
            QFile::remove(file.filePath() + u".accent"_s);
    }
}

void save(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size())
        file.commit();
}
}

class AndroidArtwork::Response final : public QQuickImageResponse
{
public:
    QImage pixels;
    bool screenshot = false;
    std::atomic_bool cancelled{false};

    void cancel() override { cancelled = true; }
    QQuickTextureFactory *textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(pixels);
    }
    QString errorString() const override
    {
        return pixels.isNull() && !cancelled ? u"Android artwork unavailable"_s : QString();
    }
    void finish(const QImage &image)
    {
        pixels = image;
        // A transparent pixel marks a missing optional screenshot for QML.
        // Keep it out of the verified artwork cache so a later request can retry.
        if (screenshot && pixels.isNull() && !cancelled) {
            pixels = QImage(1, 1, QImage::Format_ARGB32);
            pixels.fill(Qt::transparent);
        }
        emit finished();
    }
};

AndroidArtwork::AndroidArtwork(std::function<QString(const QImage &)> extract)
    : m_extract(std::move(extract))
{
    m_directory = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/appfinder/android/artwork/"_s;
    QDir().mkpath(m_directory);
    m_pool.setMaxThreadCount(3);
    m_pool.start([directory = m_directory] { trimArtwork(directory); }, -1);
}

AndroidArtwork::~AndroidArtwork()
{
    m_pool.waitForDone();
    for (const auto &job : std::as_const(m_jobs)) {
        for (auto *response : job.consumers)
            response->finish({});
    }
}

QQuickImageResponse *AndroidArtwork::requestImageResponse(const QString &id, const QSize &)
{
    auto *response = new Response;
    response->screenshot = id.startsWith(u"shot/"_s);
    QMetaObject::invokeMethod(this, [this, id, response] {
        enqueue(id, Visible, response);
    }, Qt::QueuedConnection);
    return response;
}

void AndroidArtwork::setAccent(const QString &color)
{
    if (m_accent != color) {
        m_accent = color;
        emit accentChanged();
    }
}

void AndroidArtwork::prepare(const QVariantMap &current, const QVariantMap &next, bool screenshots)
{
    const auto id = [](const QString &url) { return url.mid(u"image://android/"_s.size()); };
    if (current.value(u"iconUrl"_s).toString().isEmpty())
        return;
    m_current = id(current.value(u"iconUrl"_s).toString());
    const auto *cached = m_images.object(m_current);
    setAccent(cached ? cached->accent : QString());
    const auto preload = [&](const QVariantMap &app, Priority priority) {
        const auto icon = app.value(u"iconUrl"_s).toString();
        if (!icon.isEmpty())
            enqueue(id(icon), priority);
        if (screenshots) {
            for (const auto &url : app.value(u"screenshots"_s).toStringList().mid(0, 3))
                enqueue(id(url), priority);
        }
    };
    preload(current, Featured);
    preload(next, Next);
}

void AndroidArtwork::enqueue(const QString &id, Priority priority, Response *response)
{
    if (const auto *image = m_images.object(id)) {
        if (response)
            response->finish(image->pixels);
        return;
    }
    auto existing = m_jobs.find(id);
    if (existing != m_jobs.end()) {
        existing->priority = std::max(priority, existing->priority);
        if (response)
            existing->consumers.append(response);
        pump();
        return;
    }

    const auto parts = id.split(u'/');
    static const QRegularExpression digest(u"^[0-9a-f]{64}$"_s);
    const auto size = parts.value(2).toLongLong();
    const auto url = QUrl::fromEncoded(QByteArray::fromBase64(parts.value(3).toLatin1(), QByteArray::Base64UrlEncoding));
    if (parts.size() != 4 || !digest.match(parts.value(1)).hasMatch() || size <= 0 || size > 32 * 1024 * 1024
        || (!url.toString().startsWith(u"https://f-droid.org/repo/"_s)
            && !url.toString().startsWith(u"https://apt.izzysoft.de/fdroid/repo/"_s))) {
        if (response)
            response->finish({});
        return;
    }

    Job job{id, m_directory + parts[1], url, parts[1].toLatin1(), size, priority, {}};
    if (response)
        job.consumers.append(response);
    m_jobs.insert(id, job);
    decode(job);
}

void AndroidArtwork::decode(const Job &job, QByteArray bytes)
{
    // Disk hits never queue behind downloads. Only verified bytes reach the decoder.
    m_pool.start([this, job, bytes = std::move(bytes)]() mutable {
        const bool downloaded = !bytes.isEmpty();
        if (!downloaded) {
            QFile file(job.path);
            if (file.open(QIODevice::ReadOnly) && file.size() == job.size)
                bytes = file.read(job.size);
        }
        Image image;
        if (bytes.size() == job.size && QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() == job.hash)
            image.pixels = QImage::fromData(bytes);
        if (!image.pixels.isNull()) {
            if (downloaded)
                save(job.path, bytes);
            if (job.id.startsWith(u"icon/"_s)) {
                QFile color(job.path + u".accent"_s);
                if (color.open(QIODevice::ReadOnly)) {
                    image.accent = QString::fromLatin1(color.read(7));
                } else {
                    image.accent = m_extract(image.pixels);
                    save(color.fileName(), image.accent.toLatin1());
                }
            }
        }
        QMetaObject::invokeMethod(this, [this, id = job.id, image, downloaded] {
            if (!downloaded && image.pixels.isNull()) {
                m_waiting.append(id);
                pump();
            } else {
                complete(id, image);
            }
        }, Qt::QueuedConnection);
    }, job.priority);
}

void AndroidArtwork::pump()
{
    while (m_active < 6 && !m_waiting.isEmpty()) {
        // Give the next slide one slot even when the visible grids have a long queue.
        const auto rank = [this](const QString &id) {
            const auto priority = m_jobs[id].priority;
            if (priority == Featured)
                return 3;
            if (priority == Next && !m_preloading)
                return 2;
            return priority == Visible ? 1 : 0;
        };
        const auto highest = std::max_element(m_waiting.begin(), m_waiting.end(), [&rank](const auto &a, const auto &b) {
            return rank(a) < rank(b);
        });
        const auto job = m_jobs.value(*highest);
        // Leave capacity for visible items during speculative preloading.
        if (job.priority == Next && m_preloading >= 2)
            return;
        m_waiting.erase(highest);
        if (job.priority == Visible && std::all_of(job.consumers.begin(), job.consumers.end(),
                                                  [](Response *r) { return r->cancelled.load(); })) {
            complete(job.id, {});
            continue;
        }
        ++m_active;
        if (job.priority == Next)
            ++m_preloading;
        QNetworkRequest request(job.url);
        request.setTransferTimeout(20000);
        request.setPriority(job.priority == Featured ? QNetworkRequest::HighPriority
                            : job.priority == Next ? QNetworkRequest::LowPriority : QNetworkRequest::NormalPriority);
        auto *reply = m_network.get(request);
        connect(reply, &QNetworkReply::readyRead, this, [reply, size = job.size] {
            if (reply->bytesAvailable() > size)
                reply->abort();
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, job] {
            reply->deleteLater();
            --m_active;
            if (job.priority == Next)
                --m_preloading;
            if (reply->error() == QNetworkReply::NoError && reply->bytesAvailable() == job.size) {
                decode(job, reply->readAll());
                m_downloaded += job.size;
                if (m_downloaded >= 32 * 1024 * 1024) {
                    m_downloaded = 0;
                    m_pool.start([directory = m_directory] { trimArtwork(directory); }, -1);
                }
            } else
                complete(job.id, {});
            pump();
        });
    }
}

void AndroidArtwork::complete(const QString &id, const Image &image)
{
    const auto job = m_jobs.take(id);
    if (!image.pixels.isNull())
        m_images.insert(id, new Image(image), std::max<qsizetype>(1, image.pixels.sizeInBytes() / 1024));
    if (id == m_current)
        setAccent(image.accent);
    auto pixels = image.pixels;
    if (pixels.isNull() && !job.consumers.isEmpty() && id.startsWith(u"icon/"_s)) {
        const auto icon = QIcon::fromTheme(u"application-vnd.android.package-archive"_s);
        const auto sizes = icon.availableSizes();
        if (!sizes.isEmpty())
            pixels = icon.pixmap(sizes.constLast()).toImage();
    }
    for (auto *response : job.consumers)
        response->finish(pixels);
}
