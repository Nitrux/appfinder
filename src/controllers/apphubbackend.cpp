/*
 * SPDX-License-Identifier: BSD-3-Clause
 * Copyright 2025-2026 Nitrux Latinoamericana S.C.
 */

#include "apphubbackend.h"

#include <QColor>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFile>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLocale>
#include <QImage>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSaveFile>
#include <QProcessEnvironment>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QThread>
#include <QUrl>
#include <QXmlStreamReader>

#include <glib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <functional>

namespace {

constexpr qsizetype MaxProcessOutputBytes = 8 * 1024 * 1024;
constexpr qsizetype MaxOperationLogBytes = 64 * 1024;
constexpr qint64 MaxMetadataBytes = 2 * 1024 * 1024;
constexpr qsizetype MaxQueryLength = 256;
constexpr int MaxCatalogItems = 10000;
constexpr int MaxFeaturedItems = 8;
constexpr int FlathubCollectionPageSize = 12;
constexpr qsizetype MaxFeaturedResponseBytes = 8 * 1024 * 1024;
constexpr qsizetype MaxFeaturedIconBytes = 2 * 1024 * 1024;
constexpr int MaxNetworkRetries = 3;
constexpr int NetworkRetryBaseDelayMs = 1000;
constexpr int NetworkRequestTimeoutMs = 15000;

bool isFlatpakCommit(const QString &commit)
{
    static const QRegularExpression pattern(QStringLiteral("^[0-9a-f]{64}$"));
    return pattern.match(commit).hasMatch();
}

int networkRetryDelay(int attempt)
{
    return NetworkRetryBaseDelayMs * (1 << attempt);
}

QString shellQuote(const QString &value)
{
    QString quoted = value;
    quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QStringLiteral("'") + quoted + QLatin1Char('\'');
}

QString pseudoTerminalCommand(const QString &program, const QStringList &arguments)
{
    QStringList command {shellQuote(program)};
    for (const QString &argument : arguments)
        command.append(shellQuote(argument));
    return command.join(QLatin1Char(' '));
}

bool isRetryableNetworkError(QNetworkReply::NetworkError error)
{
    switch (error) {
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::TimeoutError:
    case QNetworkReply::SslHandshakeFailedError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::UnknownNetworkError:
    case QNetworkReply::ProtocolUnknownError:
    case QNetworkReply::ProtocolFailure:
    case QNetworkReply::ProxyConnectionRefusedError:
    case QNetworkReply::ProxyConnectionClosedError:
    case QNetworkReply::ProxyNotFoundError:
    case QNetworkReply::ProxyTimeoutError:
        return true;
    default:
        return false;
    }
}

using RetryActivePredicate = std::function<bool()>;
using RetryCompletion = std::function<void(const QByteArray &, bool)>;
using RetryReplyObserver = std::function<void(QNetworkReply *, bool)>;

void getWithRetry(QNetworkAccessManager *network,
                  QObject *context,
                  const QNetworkRequest &request,
                  int attempt,
                  const RetryActivePredicate &active,
                  const RetryCompletion &completion,
                  const RetryReplyObserver &observe = {})
{
    QNetworkRequest retryRequest = request;
    if (attempt > 0)
        retryRequest.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);

    QNetworkReply *reply = network->get(retryRequest);
    if (observe)
        observe(reply, true);

    QTimer::singleShot(NetworkRequestTimeoutMs, reply, [reply] {
        if (!reply->isFinished())
            reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, context, [=] {
        const QNetworkReply::NetworkError error = reply->error();
        const QByteArray response = reply->readAll();
        const bool valid = error == QNetworkReply::NoError;
        if (observe)
            observe(reply, false);
        reply->deleteLater();

        if (!active())
            return;

        if (!valid && isRetryableNetworkError(error) && attempt < MaxNetworkRetries) {
            QTimer::singleShot(networkRetryDelay(attempt), context, [=] {
                if (active())
                    getWithRetry(network, context, request, attempt + 1, active, completion, observe);
            });
            return;
        }

        completion(response, valid);
    });
}

bool isSafeIdentifier(const QString &value)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._+-]{0,127}$"));
    return pattern.match(value).hasMatch();
}

bool isSafeContainerImageIdentifier(const QString &value)
{
    static const QRegularExpression pattern(QStringLiteral("^(?:[A-Fa-f0-9]{12,64}|sha256:[A-Fa-f0-9]{12,64})$"));
    return pattern.match(value).hasMatch();
}

void removeDistroboxLauncher(const QString &name)
{
    if (!isSafeIdentifier(name))
        return;

    const QString dataLocation = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (dataLocation.isEmpty())
        return;

    QFile::remove(QDir(dataLocation).filePath(QStringLiteral("applications/%1.desktop").arg(name)));
}

struct FlatpakExtensionPoint
{
    QString identifier;
    QStringList branches;
    bool subdirectories = false;
};

QList<FlatpakExtensionPoint> flatpakExtensionPoints(const QByteArray &metadata, const QString &defaultBranch)
{
    QList<FlatpakExtensionPoint> points;
    int currentPoint = -1;

    for (const QByteArray &rawLine : metadata.split(10)) {
        const QString line = QString::fromUtf8(rawLine).trimmed();
        if (line.startsWith(QLatin1String("[Extension ")) && line.endsWith(QLatin1String("]"))) {
            QString identifier = line.mid(11, line.size() - 12).trimmed();
            const qsizetype tagSeparator = identifier.indexOf(QLatin1String("@"));
            if (tagSeparator > 0)
                identifier.truncate(tagSeparator);

            FlatpakExtensionPoint point;
            point.identifier = identifier;
            points.append(point);
            currentPoint = points.size() - 1;
            continue;
        }

        if (line.startsWith(QLatin1String("["))) {
            currentPoint = -1;
            continue;
        }

        if (currentPoint < 0 || line.isEmpty() || line.startsWith(QLatin1String("#")))
            continue;

        const qsizetype separator = line.indexOf(QLatin1String("="));
        if (separator <= 0)
            continue;

        const QString key = line.left(separator).trimmed();
        const QString value = line.mid(separator + 1).trimmed();
        FlatpakExtensionPoint &point = points[currentPoint];
        if (key == QLatin1String("version")) {
            if (!value.isEmpty())
                point.branches.append(value);
        } else if (key == QLatin1String("versions")) {
            point.branches.append(value.split(QLatin1String(";"), Qt::SkipEmptyParts));
        } else if (key == QLatin1String("subdirectories")) {
            point.subdirectories = value.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0;
        }
    }

    QList<FlatpakExtensionPoint> result;
    for (FlatpakExtensionPoint &point : points) {
        if (!isSafeIdentifier(point.identifier))
            continue;
        if (point.branches.isEmpty() && !defaultBranch.isEmpty())
            point.branches.append(defaultBranch);
        point.branches.removeDuplicates();
        result.append(point);
    }
    return result;
}

bool splitFlatpakRuntimeRef(const QString &ref, QString *identifier = nullptr, QString *architecture = nullptr, QString *branch = nullptr)
{
    const QStringList parts = ref.split(QLatin1String("/"));
    if (parts.size() != 4 || parts.at(0) != QLatin1String("runtime")
        || !isSafeIdentifier(parts.at(1)) || !isSafeIdentifier(parts.at(2)) || !isSafeIdentifier(parts.at(3)))
        return false;

    if (identifier)
        *identifier = parts.at(1);
    if (architecture)
        *architecture = parts.at(2);
    if (branch)
        *branch = parts.at(3);
    return true;
}

QString appHubDisplayName(const QString &identifier)
{
    QStringList words = identifier.split(QRegularExpression(QStringLiteral("[-_]+")), Qt::SkipEmptyParts);
    for (QString &word : words) {
        if (word.size() <= 2)
            word = word.toUpper();
        else
            word[0] = word.at(0).toUpper();
    }
    return words.join(QChar(u' '));
}

double flatpakSizeBytes(QString size)
{
    size.remove(QRegularExpression(QStringLiteral("[\\s\\x{00A0}]+")));
    static const QRegularExpression pattern(
        QStringLiteral("^([0-9]+(?:\\.[0-9]+)?)([KMGTPE]?)(?:I?B|BYTES?)$"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = pattern.match(size);
    if (!match.hasMatch())
        return -1.0;

    bool ok = false;
    const double value = match.captured(1).toDouble(&ok);
    if (!ok)
        return -1.0;

    const QString prefix = match.captured(2).toUpper();
    const int exponent = prefix.isEmpty() ? 0 : QStringLiteral("KMGTPE").indexOf(prefix) + 1;
    return exponent > 0 ? value * std::pow(1000.0, exponent) : value;
}

QByteArray readBoundedFile(const QString &path, qint64 maximumBytes)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymbolicLink() || info.size() < 0 || info.size() > maximumBytes)
        return {};

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};

    const QByteArray content = file.read(maximumBytes + 1);
    return content.size() <= maximumBytes ? content : QByteArray();
}

QColor clampAccentColor(const QColor &color)
{
    const QColor hslColor = color.toHsl();
    qreal hue = hslColor.hslHueF();
    if (hue < 0.0)
        hue = 0.55;

    const qreal saturation = std::clamp<qreal>(hslColor.hslSaturationF(), 0.35, 0.95);
    const qreal lightness = std::clamp<qreal>(hslColor.lightnessF(), 0.35, 0.62);

    QColor result;
    result.setHslF(hue, saturation, lightness, 1.0);
    return result;
}

QColor accentFromArtwork(const QImage &sourceImage)
{
    if (sourceImage.isNull())
        return {};

    const QImage image = sourceImage.convertToFormat(QImage::Format_ARGB32)
                             .scaled(96, 96, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (image.isNull())
        return {};

    struct Bucket
    {
        double weight = 0.0;
        double red = 0.0;
        double green = 0.0;
        double blue = 0.0;
        double saturation = 0.0;
        double lightness = 0.0;
    };

    constexpr int HueBuckets = 24;
    constexpr int SaturationBuckets = 6;
    constexpr int LightnessBuckets = 6;
    std::array<Bucket, HueBuckets * SaturationBuckets * LightnessBuckets> buckets;

    const auto bucketIndexFor = [=](const QColor &color) {
        const int hue = qMax(0, color.hslHue());
        const int hueIndex = std::clamp(hue / 15, 0, HueBuckets - 1);
        const int saturationIndex = std::clamp(static_cast<int>(color.hslSaturationF() * SaturationBuckets), 0, SaturationBuckets - 1);
        const int lightnessIndex = std::clamp(static_cast<int>(color.lightnessF() * LightnessBuckets), 0, LightnessBuckets - 1);
        return hueIndex + saturationIndex * HueBuckets + lightnessIndex * HueBuckets * SaturationBuckets;
    };

    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor color = image.pixelColor(x, y).toHsl();
            if (color.alpha() < 24)
                continue;

            const double saturation = color.hslSaturationF();
            const double lightness = color.lightnessF();
            if (lightness <= 0.02 || lightness >= 0.98)
                continue;
            if (saturation < 0.06 && (lightness <= 0.18 || lightness >= 0.82))
                continue;

            const double vividness = std::clamp((saturation - 0.08) / 0.92, 0.0, 1.0);
            const double midtoneBalance = 1.0 - std::min(1.0, std::abs(lightness - 0.52) / 0.52);
            const double weight = 0.12 + vividness * vividness * 0.7 + midtoneBalance * 0.18;

            auto &bucket = buckets[bucketIndexFor(color)];
            bucket.weight += weight;
            bucket.red += color.redF() * weight;
            bucket.green += color.greenF() * weight;
            bucket.blue += color.blueF() * weight;
            bucket.saturation += saturation * weight;
            bucket.lightness += lightness * weight;
        }
    }

    double bestScore = 0.0;
    QColor bestColor;
    for (const auto &bucket : buckets) {
        if (bucket.weight <= 0.0)
            continue;

        const double averageSaturation = bucket.saturation / bucket.weight;
        const double averageLightness = bucket.lightness / bucket.weight;
        if (averageSaturation < 0.12)
            continue;

        const double score = bucket.weight * (0.4 + averageSaturation * 0.9)
            * (1.0 - std::min(0.85, std::abs(averageLightness - 0.5)));
        if (score <= bestScore)
            continue;

        bestScore = score;
        bestColor.setRgbF(bucket.red / bucket.weight,
                          bucket.green / bucket.weight,
                          bucket.blue / bucket.weight,
                          1.0);
    }

    return bestColor.isValid() ? clampAccentColor(bestColor) : QColor();
}

QString cleanValue(QString value)
{
    value = value.trimmed();
    if (value.startsWith('"') && value.endsWith('"') && value.size() > 1)
        value = value.mid(1, value.size() - 2);
    if (value.startsWith('\'') && value.endsWith('\'') && value.size() > 1)
        value = value.mid(1, value.size() - 2);
    return value.trimmed();
}

QString displayCategory(QString category)
{
    category = category.trimmed();
    QString key = category.toCaseFolded();
    key.remove(QStringLiteral(" "));
    key.remove(QStringLiteral("-"));
    key.remove(QStringLiteral("_"));
    key.remove(QStringLiteral("/"));

    static const QHash<QString, QString> labels = {
        {QStringLiteral("audiovideo"), QStringLiteral("Audio/Video")},
        {QStringLiteral("audioandvideo"), QStringLiteral("Audio/Video")},
        {QStringLiteral("development"), QStringLiteral("Development")},
        {QStringLiteral("education"), QStringLiteral("Education")},
        {QStringLiteral("game"), QStringLiteral("Games")},
        {QStringLiteral("games"), QStringLiteral("Games")},
        {QStringLiteral("graphics"), QStringLiteral("Graphics")},
        {QStringLiteral("network"), QStringLiteral("Network")},
        {QStringLiteral("office"), QStringLiteral("Office")},
        {QStringLiteral("science"), QStringLiteral("Science")},
        {QStringLiteral("settings"), QStringLiteral("Settings")},
        {QStringLiteral("system"), QStringLiteral("System")},
        {QStringLiteral("utilities"), QStringLiteral("Utilities")},
        {QStringLiteral("utility"), QStringLiteral("Utilities")},
    };

    const auto label = labels.constFind(key);
    if (label != labels.cend())
        return label.value();

    if (!category.isEmpty())
        category[0] = category.at(0).toUpper();
    return category;
}

bool isFlathubRemote(const QString value)
{
    const auto remotes = value.split(QStringLiteral(","), Qt::SkipEmptyParts);
    for (const auto &remote : remotes) {
        if (remote.trimmed().compare(QStringLiteral("flathub"), Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

QString flathubCollectionSlug(int collection)
{
    switch (collection) {
    case AppHubBackend::PopularCollection:
        return QStringLiteral("popular");
    case AppHubBackend::RecentlyAddedCollection:
        return QStringLiteral("recently-added");
    case AppHubBackend::RecentlyUpdatedCollection:
        return QStringLiteral("recently-updated");
    case AppHubBackend::TrendingCollection:
    default:
        return QStringLiteral("trending");
    }
}

const QStringList &flathubCategorySlugs()
{
    static const QStringList categories = {
        QStringLiteral("office"),
        QStringLiteral("graphics"),
        QStringLiteral("audiovideo"),
        QStringLiteral("mobile"),
        QStringLiteral("education"),
        QStringLiteral("network"),
        QStringLiteral("game-only"),
        QStringLiteral("emulators"),
        QStringLiteral("launchers"),
        QStringLiteral("game-tools"),
        QStringLiteral("development"),
        QStringLiteral("science"),
        QStringLiteral("system"),
        QStringLiteral("utility"),
    };
    return categories;
}

QString flathubCategoryEndpoint(const QString &category)
{
    if (category == QLatin1String("mobile"))
        return QStringLiteral("mobile?sort_by=trending");
    if (category == QLatin1String("game-only"))
        return QStringLiteral("category/game?exclude_subcategories=emulator&exclude_subcategories=packageManager&exclude_subcategories=utility&exclude_subcategories=network&exclude_subcategories=gameTool&exclude_subcategories=launcherStore&sort_by=trending");
    if (category == QLatin1String("emulators"))
        return QStringLiteral("category/game/subcategories?subcategory=emulator&sort_by=trending");
    if (category == QLatin1String("launchers"))
        return QStringLiteral("category/game/subcategories?subcategory=packageManager&subcategory=launcherStore&sort_by=trending");
    if (category == QLatin1String("game-tools"))
        return QStringLiteral("category/game/subcategories?subcategory=utility&subcategory=network&subcategory=gameTool&sort_by=trending");
    return QStringLiteral("category/%1?sort_by=trending").arg(category);
}

const QStringList &flathubBrowseCategorySlugs()
{
    static const QStringList categories = {
        QStringLiteral("audiovideo"),
        QStringLiteral("development"),
        QStringLiteral("education"),
        QStringLiteral("game"),
        QStringLiteral("graphics"),
        QStringLiteral("network"),
        QStringLiteral("office"),
        QStringLiteral("science"),
        QStringLiteral("system"),
        QStringLiteral("utility"),
    };
    return categories;
}

QString flathubBrowseEndpoint(const QString &category, const QString &subcategory)
{
    if (subcategory.isEmpty())
        return QStringLiteral("category/%1?sort_by=trending").arg(category);

    return QStringLiteral("category/%1/subcategories?subcategory=%2&sort_by=trending").arg(category, subcategory);
}

QString flathubBrowseCacheKey(const QString &category, const QString &subcategory)
{
    return category + QLatin1Char(':') + subcategory;
}

QList<AppModel::Item> appendFlathubHits(QList<AppModel::Item> items, const QJsonArray &hits)
{
    QSet<QString> identifiers;
    for (const AppModel::Item &item : std::as_const(items))
        identifiers.insert(item.identifier);

    for (const QJsonValue &value : hits) {
        if (!value.isObject())
            continue;

        const QJsonObject object = value.toObject();
        const QString identifier = object.value(QStringLiteral("app_id")).toString().trimmed();
        if (!isSafeIdentifier(identifier) || identifiers.contains(identifier))
            continue;

        AppModel::Item item;
        item.name = object.value(QStringLiteral("name")).toString(identifier).trimmed();
        item.summary = object.value(QStringLiteral("summary")).toString().trimmed();
        item.identifier = identifier;
        item.icon = QStringLiteral("application-x-flatpak");
        item.iconUrl = object.value(QStringLiteral("icon")).toString().trimmed();
        items.append(item);
        identifiers.insert(identifier);
    }

    return items;
}

void populateFlathubAppstreamItem(const QJsonObject &object, AppModel::Item &item)
{
    item.name = object.value(QStringLiteral("name")).toString(item.identifier).trimmed();
    item.summary = object.value(QStringLiteral("summary")).toString().trimmed();
    item.description = object.value(QStringLiteral("description")).toString().trimmed();
    item.type = object.value(QStringLiteral("type")).toString().trimmed();
    item.iconUrl = object.value(QStringLiteral("icon")).toString().trimmed();
    item.developer = object.value(QStringLiteral("developer_name")).toString().trimmed();
    item.license = object.value(QStringLiteral("project_license")).toString().trimmed();
    item.homepage = object.value(QStringLiteral("urls")).toObject().value(QStringLiteral("homepage")).toString().trimmed();

    const QJsonObject bundle = object.value(QStringLiteral("bundle")).toObject();
    item.runtime = bundle.value(QStringLiteral("runtime")).toString().trimmed();
    const QStringList bundleParts = bundle.value(QStringLiteral("value")).toString().trimmed().split(QLatin1Char(47), Qt::SkipEmptyParts);
    if (item.architecture.isEmpty() && bundleParts.size() >= 3)
        item.architecture = bundleParts.at(2);

    const QJsonArray releases = object.value(QStringLiteral("releases")).toArray();
    item.releases.clear();
    for (const QJsonValue &releaseValue : releases) {
        if (!releaseValue.isObject())
            continue;

        const QJsonObject releaseObject = releaseValue.toObject();
        QVariantMap release;
        release.insert(QStringLiteral("version"), releaseObject.value(QStringLiteral("version")).toString().trimmed());
        release.insert(QStringLiteral("description"), releaseObject.value(QStringLiteral("description")).toString().trimmed());
        release.insert(QStringLiteral("timestamp"), releaseObject.value(QStringLiteral("timestamp")).toVariant());
        release.insert(QStringLiteral("url"), releaseObject.value(QStringLiteral("url")).toString().trimmed());
        if (!release.value(QStringLiteral("version")).toString().isEmpty())
            item.releases.append(release);
    }
    if (item.version.isEmpty() && !item.releases.isEmpty())
        item.version = item.releases.first().toMap().value(QStringLiteral("version")).toString();

    const QJsonArray categories = object.value(QStringLiteral("categories")).toArray();
    for (const QJsonValue &category : categories) {
        const QString value = category.toString().trimmed();
        if (!value.isEmpty()) {
            item.category = displayCategory(value);
            break;
        }
    }
    if (item.category.isEmpty())
        item.category = QStringLiteral("Application");

    QString screenshotUrl;
    QString screenshotCaption;
    QStringList screenshotUrls;
    qint64 largestArea = -1;
    const QJsonArray screenshots = object.value(QStringLiteral("screenshots")).toArray();
    for (const QJsonValue &screenshotValue : screenshots) {
        if (!screenshotValue.isObject())
            continue;

        const QJsonObject screenshot = screenshotValue.toObject();
        const QString caption = screenshot.value(QStringLiteral("caption")).toString().trimmed();
        const QJsonArray sizes = screenshot.value(QStringLiteral("sizes")).toArray();
        QString bestSource;
        qint64 bestArea = -1;
        for (const QJsonValue &sizeValue : sizes) {
            if (!sizeValue.isObject())
                continue;

            const QJsonObject size = sizeValue.toObject();
            const QString source = size.value(QStringLiteral("src")).toString().trimmed();
            const qint64 width = size.value(QStringLiteral("width")).toVariant().toLongLong();
            const qint64 height = size.value(QStringLiteral("height")).toVariant().toLongLong();
            const qint64 area = width > 0 && height > 0 ? width * height : 0;
            if (!source.isEmpty() && area > bestArea) {
                bestSource = source;
                bestArea = area;
            }
        }

        if (!bestSource.isEmpty()) {
            screenshotUrls.append(bestSource);
            if (bestArea > largestArea) {
                screenshotUrl = bestSource;
                screenshotCaption = caption;
                largestArea = bestArea;
            }
        }
    }

    item.screenshot = screenshotUrl;
    item.screenshotCaption = screenshotCaption;
    item.screenshots = screenshotUrls;
}

QVariantMap appItemVariantMap(const AppModel::Item &item)
{
    QVariantMap values;
    values.insert(QStringLiteral("name"), item.name);
    values.insert(QStringLiteral("summary"), item.summary);
    values.insert(QStringLiteral("version"), item.version);
    values.insert(QStringLiteral("architecture"), item.architecture);
    values.insert(QStringLiteral("identifier"), item.identifier);
    values.insert(QStringLiteral("category"), item.category);
    values.insert(QStringLiteral("actionText"), item.actionText);
    values.insert(QStringLiteral("actionIcon"), item.actionIcon);
    values.insert(QStringLiteral("icon"), item.icon);
    values.insert(QStringLiteral("status"), item.status);
    values.insert(QStringLiteral("baseImage"), item.baseImage);
    values.insert(QStringLiteral("created"), item.created);
    values.insert(QStringLiteral("integratedApps"), item.integratedApps);
    values.insert(QStringLiteral("description"), item.description);
    values.insert(QStringLiteral("integration"), item.integration);
    values.insert(QStringLiteral("type"), item.type);
    values.insert(QStringLiteral("size"), item.size);
    values.insert(QStringLiteral("iconUrl"), item.iconUrl);
    values.insert(QStringLiteral("screenshot"), item.screenshot);
    values.insert(QStringLiteral("screenshotCaption"), item.screenshotCaption);
    values.insert(QStringLiteral("accentColor"), item.accentColor);
    values.insert(QStringLiteral("developer"), item.developer);
    values.insert(QStringLiteral("license"), item.license);
    values.insert(QStringLiteral("homepage"), item.homepage);
    values.insert(QStringLiteral("runtime"), item.runtime);
    values.insert(QStringLiteral("osTarget"), item.osTarget);
    values.insert(QStringLiteral("screenshots"), item.screenshots);
    values.insert(QStringLiteral("releases"), item.releases);
    values.insert(QStringLiteral("uptime"), item.uptime);
    values.insert(QStringLiteral("containerMode"), item.containerMode);
    return values;
}

} // namespace

AppHubBackend::AppHubBackend(QObject *parent)
    : QObject(parent)
    , m_flathubModel(new AppModel(this))
    , m_flathubUpdatesModel(new AppModel(this))
    , m_flathubRuntimeUpdatesModel(new AppModel(this))
    , m_otherFlatpakModel(new AppModel(this))
    , m_systemFlatpakModel(new AppModel(this))
    , m_flatpakAddonsModel(new AppModel(this))
    , m_flathubFeaturedModel(new AppModel(this))
    , m_flathubBrowseModel(new AppModel(this))
    , m_flathubBrowseFeaturedModel(new AppModel(this))
    , m_flathubCollectionModel(new AppModel(this))
    , m_appHubModel(new AppModel(this))
    , m_appHubFeaturedModel(new AppModel(this))
    , m_userBundleModel(new AppModel(this))
    , m_userBundleRecipesModel(new AppModel(this))
    , m_userBundleBuildsModel(new AppModel(this))
    , m_appHubBackupsModel(new AppModel(this))
    , m_distroboxModel(new AppModel(this))
    , m_distroboxImagesModel(new AppModel(this))
    , m_process(new QProcess(this))
    , m_appHubInstallWatcher(new QFileSystemWatcher(this))
    , m_userBundleWatcher(new QFileSystemWatcher(this))
    , m_network(new QNetworkAccessManager(this))
{
    for (const QString &category : flathubCategorySlugs())
        m_flathubCategoryModels.insert(category, new AppModel(this));

    connect(m_process, &QProcess::finished, this, &AppHubBackend::processFinished);
    connect(m_process, &QProcess::errorOccurred, this, &AppHubBackend::processErrorOccurred);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &AppHubBackend::processOutputReady);
    connect(m_appHubInstallWatcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        watchAppHubInstallDirectory();
        refreshAppHubCatalog();
    });
    watchAppHubInstallDirectory();
    connect(m_userBundleWatcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        watchUserBundleDirectory();
        refreshUserBundles();
    });
    watchUserBundleDirectory();

    connect(m_process, &QProcess::readyReadStandardError, this, &AppHubBackend::processOutputReady);
}

AppModel *AppHubBackend::flathubModel()
{
    return m_flathubModel;
}

AppModel *AppHubBackend::flathubUpdatesModel()
{
    return m_flathubUpdatesModel;
}

AppModel *AppHubBackend::flathubRuntimeUpdatesModel()
{
    return m_flathubRuntimeUpdatesModel;
}

AppModel *AppHubBackend::systemFlatpakModel()
{
    return m_systemFlatpakModel;
}

AppModel *AppHubBackend::flatpakAddonsModel()
{
    return m_flatpakAddonsModel;
}

AppModel *AppHubBackend::flathubFeaturedModel()
{
    return m_flathubFeaturedModel;
}

AppModel *AppHubBackend::flathubBrowseModel()
{
    return m_flathubBrowseModel;
}

AppModel *AppHubBackend::flathubBrowseFeaturedModel()
{
    return m_flathubBrowseFeaturedModel;
}

AppModel *AppHubBackend::flathubCollectionModel()
{
    return m_flathubCollectionModel;
}

int AppHubBackend::flathubCollection() const
{
    return m_flathubCollection;
}

void AppHubBackend::setFlathubCollection(int collection)
{
    if (collection < TrendingCollection || collection > RecentlyUpdatedCollection || collection == m_flathubCollection)
        return;

    cancelFlathubCollectionRequest();
    m_flathubCollection = collection;
    emit flathubCollectionChanged();

    const auto cached = m_flathubCollectionCache.constFind(collection);
    if (cached != m_flathubCollectionCache.cend()) {
        m_flathubCollectionModel->setItems(cached.value());
        emit flathubCollectionHasMoreChanged();
        return;
    }

    m_flathubCollectionModel->setItems({});
    emit flathubCollectionHasMoreChanged();
    refreshFlathubCollection();
}

bool AppHubBackend::flathubCollectionLoading() const
{
    return m_flathubCollectionLoading;
}

bool AppHubBackend::flathubCollectionHasMore() const
{
    const int nextPage = m_flathubCollectionNextPage.value(m_flathubCollection, 1);
    const int totalPages = m_flathubCollectionTotalPages.value(m_flathubCollection, 0);
    return totalPages > 0 && nextPage <= totalPages;
}

int AppHubBackend::flathubCategoryRevision() const
{
    return m_flathubCategoryRevision;
}

bool AppHubBackend::flathubBrowseLoading() const
{
    return m_flathubBrowseLoading;
}

bool AppHubBackend::flathubBrowseHasMore() const
{
    return m_flathubBrowseTotalPages > 0 && m_flathubBrowseNextPage <= m_flathubBrowseTotalPages;
}

QString AppHubBackend::flatpakSortMode() const
{
    return m_flatpakSortMode;
}

void AppHubBackend::setFlatpakSortMode(const QString &mode)
{
    const QString normalizedMode = mode.trimmed().toLower();
    if ((normalizedMode != QLatin1String("name") && normalizedMode != QLatin1String("size"))
        || normalizedMode == m_flatpakSortMode)
        return;

    m_flatpakSortMode = normalizedMode;
    emit flatpakSortModeChanged();

    if (m_currentSection == Flathub && m_query.isEmpty()) {
        m_flathubModel->setItems(sortedInstalledFlatpaks(m_flathubModel->items()));
        m_otherFlatpakModel->setItems(sortedInstalledFlatpaks(m_otherFlatpakModel->items()));
        m_systemFlatpakModel->setItems(sortedInstalledFlatpaks(m_systemFlatpakModel->items()));
    }
}

QString AppHubBackend::flatpakUpdateIdentifier() const
{
    return m_flatpakUpdateIdentifier;
}

bool AppHubBackend::flatpakUpdateSystemWide() const
{
    return m_flatpakUpdateSystemWide;
}

int AppHubBackend::flatpakUpdateProgress() const
{
    return m_flatpakUpdateProgress;
}

QStringList AppHubBackend::appHubCategories() const
{
    return m_appHubCategories;
}

QString AppHubBackend::appHubCategory() const
{
    return m_appHubCategory;
}

void AppHubBackend::setAppHubCategory(const QString &category)
{
    if (!m_appHubCategories.contains(category) || category == m_appHubCategory)
        return;

    m_appHubCategory = category;
    emit appHubCategoryChanged();
    m_appHubModel->setItems(filterAppHubItems(m_allAppHubItems));
}

bool AppHubBackend::appHubInstalledOnly() const
{
    return m_appHubInstalledOnly;
}

void AppHubBackend::setAppHubInstalledOnly(bool installedOnly)
{
    if (installedOnly == m_appHubInstalledOnly)
        return;

    m_appHubInstalledOnly = installedOnly;
    emit appHubInstalledOnlyChanged();
    m_appHubModel->setItems(filterAppHubItems(m_allAppHubItems));
}

AppModel *AppHubBackend::appHubModel()
{
    return m_appHubModel;
}

AppModel *AppHubBackend::appHubFeaturedModel()
{
    return m_appHubFeaturedModel;
}

AppModel *AppHubBackend::userBundleModel()
{
    return m_userBundleModel;
}

AppModel *AppHubBackend::userBundleRecipesModel()
{
    return m_userBundleRecipesModel;
}

AppModel *AppHubBackend::userBundleBuildsModel()
{
    return m_userBundleBuildsModel;
}

QUrl AppHubBackend::userBundleRoot() const
{
    return QUrl::fromLocalFile(m_userBundleStore.rootPath());
}

QUrl AppHubBackend::userBundleOutputUrl() const
{
    return m_userBundleOutputUrl;
}

QString AppHubBackend::userBundleArchitecture() const
{
    return m_userBundleStore.hostPackageArchitecture();
}

AppModel *AppHubBackend::appHubBackupsModel()
{
    return m_appHubBackupsModel;
}

AppModel *AppHubBackend::distroboxModel()
{
    return m_distroboxModel;
}

AppModel *AppHubBackend::distroboxImagesModel()
{
    return m_distroboxImagesModel;
}

bool AppHubBackend::rootfulDistroboxesLoaded() const
{
    return m_rootfulDistroboxesLoaded;
}

int AppHubBackend::currentSection() const
{
    return m_currentSection;
}

void AppHubBackend::setCurrentSection(int section)
{
    if (section < Flathub || section > Distrobox || section == m_currentSection)
        return;

    if (m_currentSection == Flathub) {
        cancelFlathubSearchRequests();
        if (m_operation == Operation::FlatpakSearch && m_process->state() != QProcess::NotRunning)
            m_process->kill();
    }

    m_currentSection = section;
    emit currentSectionChanged();
    if (m_currentSection == Distrobox) {
        if (m_operation == Operation::None && m_process->state() == QProcess::NotRunning)
            refreshDistrobox();
    } else {
        if (m_currentSection == Flathub) {
            initializeFlathub();
            if (!m_flathubSearchLoaded || m_flathubLoadedQuery != m_query)
                search(m_query);
        } else {
            search(m_query);
        }
    }
}

void AppHubBackend::refreshDistroboxes()
{
    if (m_currentSection != Distrobox || m_operation != Operation::None || m_process->state() != QProcess::NotRunning)
        return;

    refreshDistrobox();
}

bool AppHubBackend::busy() const
{
    return m_busy;
}

QString AppHubBackend::operationAction() const
{
    switch (m_operation) {
    case Operation::AppHubSync: return QStringLiteral("apphub-refresh");
    case Operation::FlatpakCatalog: return QStringLiteral("flatpak-catalog");
    case Operation::FlatpakRepositoryAdd: return QStringLiteral("flatpak-repository-add");
    case Operation::FlatpakRepositoryRemove: return QStringLiteral("flatpak-repository-remove");
    case Operation::FlatpakInstall: return QStringLiteral("flatpak-install");
    case Operation::FlatpakUpdate: return QStringLiteral("flatpak-update");
    case Operation::FlatpakRollbackInfo:
    case Operation::FlatpakRollbackParent: return QStringLiteral("flatpak-rollback-prepare");
    case Operation::FlatpakRollback: return QStringLiteral("flatpak-rollback");
    case Operation::FlatpakRemove: return QStringLiteral("flatpak-remove");
    case Operation::FlatpakAddonInstall: return QStringLiteral("flatpak-addon-install");
    case Operation::FlatpakAddonRemove: return QStringLiteral("flatpak-addon-remove");
    case Operation::AppHubInstall: return QStringLiteral("apphub-build");
    case Operation::AppHubRemove: return QStringLiteral("apphub-remove");
    case Operation::AppHubRestore: return QStringLiteral("apphub-restore");
    case Operation::UserBundleGenerate: return QStringLiteral("apphub-generate");
    case Operation::UserBundleBuild: return QStringLiteral("apphub-build-bundle");
    case Operation::DistroboxCreate: return QStringLiteral("distrobox-create");
    case Operation::DistroboxMount: return QStringLiteral("distrobox-start");
    case Operation::DistroboxStart: return QStringLiteral("distrobox-start");
    case Operation::DistroboxStop: return QStringLiteral("distrobox-stop");
    case Operation::DistroboxStopAll: return QStringLiteral("distrobox-stop-all");
    case Operation::DistroboxClone: return QStringLiteral("distrobox-clone");
    case Operation::DistroboxRepair: return QStringLiteral("distrobox-repair");
    case Operation::DistroboxRemove: return QStringLiteral("distrobox-remove");
    case Operation::DistroboxRemoveAll: return QStringLiteral("distrobox-remove-all");
    case Operation::DistroboxRootfulList: return QStringLiteral("distrobox-rootful-list");
    case Operation::DistroboxImageRemove: return QStringLiteral("distrobox-image-remove");
    case Operation::None:
    case Operation::FlatpakSearch:
        return {};
    }
    return {};
}

QString AppHubBackend::operationIdentifier() const
{
    return m_operationIdentifier;
}

QString AppHubBackend::operationLabel() const
{
    switch (m_operation) {
    case Operation::AppHubSync: return tr("Refreshing");
    case Operation::FlatpakCatalog: return tr("Loading catalog");
    case Operation::FlatpakRepositoryAdd: return tr("Adding repository");
    case Operation::FlatpakInstall: return tr("Installing");
    case Operation::FlatpakUpdate: return tr("Updating");
    case Operation::FlatpakRollbackInfo:
    case Operation::FlatpakRollbackParent: return tr("Looking for the previous build");
    case Operation::FlatpakRollback: return tr("Rolling back");
    case Operation::FlatpakRepositoryRemove:
    case Operation::FlatpakRemove: return tr("Removing");
    case Operation::FlatpakAddonInstall: return tr("Installing add-on");
    case Operation::FlatpakAddonRemove: return tr("Removing add-on");
    case Operation::AppHubInstall: return tr("Activating");
    case Operation::AppHubRemove: return tr("Removing");
    case Operation::AppHubRestore: return tr("Restoring");
    case Operation::UserBundleGenerate: return tr("Generating");
    case Operation::UserBundleBuild: return tr("Building");
    case Operation::DistroboxCreate: return tr("Creating container");
    case Operation::DistroboxMount: return tr("Authorizing container start");
    case Operation::DistroboxStart: return tr("Starting container");
    case Operation::DistroboxStop: return tr("Stopping container");
    case Operation::DistroboxStopAll: return tr("Stopping all containers");
    case Operation::DistroboxClone: return tr("Cloning container");
    case Operation::DistroboxRepair: return tr("Repairing");
    case Operation::DistroboxRemove: return tr("Deleting container");
    case Operation::DistroboxRemoveAll: return tr("Deleting all containers");
    case Operation::DistroboxRootfulList: return tr("Loading rootful containers");
    case Operation::DistroboxImageRemove: return tr("Removing image");
    case Operation::None:
    case Operation::FlatpakSearch:
        return {};
    }
    return {};
}

QString AppHubBackend::statusMessage() const
{
    return m_statusMessage;
}

QString AppHubBackend::operationLog() const
{
    return m_operationLog;
}

void AppHubBackend::setBusy(bool busy)
{
    if (m_busy == busy)
        return;

    m_busy = busy;
    emit busyChanged();
    emit operationStateChanged();
}

void AppHubBackend::setStatusMessage(const QString &message)
{
    if (m_statusMessage == message)
        return;

    m_statusMessage = message;
    emit statusMessageChanged();
}

QString AppHubBackend::findExecutable(const QString &program) const
{
    if (program.contains('/'))
        return program;

    const QString executable = QStandardPaths::findExecutable(program);
    if (!executable.isEmpty())
        return executable;

    const QString userExecutable = QDir(QStandardPaths::writableLocation(QStandardPaths::HomeLocation))
                                       .filePath(QStringLiteral(".local/bin/%1").arg(program));
    const QFileInfo executableInfo(userExecutable);
    return executableInfo.isFile() && executableInfo.isExecutable() ? userExecutable : QString();
}

QString AppHubBackend::distroboxHelper() const
{
    const QString helper = findExecutable(QStringLiteral("appfinder-distrobox-helper"));
    if (!helper.isEmpty())
        return helper;

#ifdef APPFINDER_DISTROBOX_HELPER_PATH
    const QString installedHelper = QStringLiteral(APPFINDER_DISTROBOX_HELPER_PATH);
    const QFileInfo installedHelperInfo(installedHelper);
    if (installedHelperInfo.isFile() && installedHelperInfo.isExecutable())
        return installedHelper;
#endif

    const QString adjacentHelper = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("appfinder-distrobox-helper"));
    const QFileInfo adjacentHelperInfo(adjacentHelper);
    return adjacentHelperInfo.isFile() && adjacentHelperInfo.isExecutable() ? adjacentHelper : QString();
}

bool AppHubBackend::isRootfulDistrobox(const QString &name) const
{
    for (const AppModel::Item &item : m_rootfulDistroboxItems) {
        if (item.identifier == name)
            return true;
    }
    return false;
}

QByteArray AppHubBackend::runCommand(const QString &program, const QStringList &arguments, int timeout, qsizetype outputLimit) const
{
    if (!outputLimit)
        outputLimit = MaxProcessOutputBytes;
    const QString executable = findExecutable(program);
    if (executable.isEmpty())
        return {};

    QProcess process;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
    environment.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
    process.setProcessEnvironment(environment);
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(executable, arguments);
    if (!process.waitForStarted(timeout))
        return {};

    QElapsedTimer timer;
    timer.start();
    QByteArray output;
    QByteArray errorOutput;
    while (process.state() != QProcess::NotRunning) {
        const int remaining = timeout - static_cast<int>(timer.elapsed());
        if (remaining <= 0) {
            process.kill();
            process.waitForFinished();
            return {};
        }

        process.waitForFinished(qMin(remaining, 100));
        output += process.readAllStandardOutput();
        errorOutput += process.readAllStandardError();
        if (output.size() + errorOutput.size() > outputLimit) {
            process.kill();
            process.waitForFinished();
            return {};
        }
    }

    output += process.readAllStandardOutput();
    errorOutput += process.readAllStandardError();
    if (output.size() + errorOutput.size() > outputLimit || process.exitCode() != 0)
        return {};

    return output;
}

bool AppHubBackend::rootMountIsShared() const
{
    const QByteArray output = runCommand(QStringLiteral("findmnt"),
                                         {QStringLiteral("--noheadings"), QStringLiteral("--output"), QStringLiteral("PROPAGATION"), QStringLiteral("/")});
    return QString::fromLocal8Bit(output).trimmed() == QLatin1String("shared");
}

bool AppHubBackend::startOperation(const QString &program,
                                   const QStringList &arguments,
                                   Operation operation,
                                   const QString &identifier,
                                   const QString &workingDirectory,
                                   bool usePseudoTerminal)
{
    if (m_process->state() != QProcess::NotRunning || m_flatpakRefreshActive || m_distroboxRefreshActive || m_appHubRefreshActive) {
        setStatusMessage(QStringLiteral("Another operation is still running."));
        return false;
    }

    QString executable = findExecutable(program);
    if (executable.isEmpty()) {
        setStatusMessage(QStringLiteral("%1 is not installed.").arg(program));
        return false;
    }

    QStringList processArguments = arguments;
    if (operation == Operation::FlatpakRemove)
        processArguments.insert(1, QStringLiteral("--delete-data"));
    if (usePseudoTerminal) {
        const QString script = findExecutable(QStringLiteral("script"));
        if (script.isEmpty()) {
            setStatusMessage(QStringLiteral("The script utility is required to create a Distrobox."));
            return false;
        }
        processArguments = {QStringLiteral("--quiet"), QStringLiteral("--return"), QStringLiteral("--command"),
                            pseudoTerminalCommand(executable, arguments), QStringLiteral("/dev/null")};
        executable = script;
    }

    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
    environment.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
    if (operation == Operation::FlatpakInstall || operation == Operation::FlatpakUpdate || operation == Operation::FlatpakRollback)
        environment.insert(QStringLiteral("FLATPAK_FANCY_OUTPUT"), QStringLiteral("0"));
    m_process->setProcessEnvironment(environment);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    m_process->setWorkingDirectory(workingDirectory);
    m_processOutput.clear();
    m_processErrorOutput.clear();
    m_processOutputTooLarge = false;
    m_operation = operation;
    m_operationIdentifier = identifier;
    m_operationDisplayName = notificationName(identifier);
    if (operation == Operation::FlatpakSearch)
        m_flatpakSearchQuery = m_query;
    if (operation == Operation::FlatpakInstall || operation == Operation::FlatpakUpdate || operation == Operation::AppHubInstall) {
        if (operation == Operation::FlatpakUpdate)
            m_flatpakUpdateIdentifier = identifier;
        m_flatpakUpdateProgress = -1;
        emit flatpakUpdateStateChanged();
    }
    emit operationStateChanged();
    m_operationLog = QStringLiteral("Starting %1…").arg(program);
    emit operationLogChanged();
    setBusy(true);
    m_process->start(executable, processArguments);
    return true;
}

void AppHubBackend::startDistroboxRepairStep(const QStringList &arguments)
{
    const QString executable = findExecutable(QStringLiteral("podman"));
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
    environment.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
    m_process->setProcessEnvironment(environment);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    m_process->setWorkingDirectory(QString());
    m_processOutput.clear();
    m_processErrorOutput.clear();
    m_processOutputTooLarge = false;
    m_operationLog = QStringLiteral("Running Podman repair step…");
    emit operationLogChanged();
    m_process->start(executable, arguments);
}

bool AppHubBackend::continueDistroboxRepair(int exitCode, QProcess::ExitStatus exitStatus)
{
    const bool missingManCache = m_distroboxRepairStep == DistroboxRepairStep::ManCacheInspect && exitCode == 1;
    if (exitStatus != QProcess::NormalExit || (exitCode != 0 && !missingManCache) || m_processOutputTooLarge)
        return false;

    const QString name = m_operationIdentifier;
    switch (m_distroboxRepairStep) {
    case DistroboxRepairStep::Inspect: {
        const QString state = QString::fromLocal8Bit(m_processOutput).trimmed();
        m_distroboxRepairWasRunning = state == QLatin1String("true");
        if (m_distroboxRepairWasRunning) {
            m_distroboxRepairStep = DistroboxRepairStep::Chown;
            startDistroboxRepairStep({QStringLiteral("exec"), QStringLiteral("--user"), QStringLiteral("0"), name,
                                      QStringLiteral("chown"), QStringLiteral("0:0"), QStringLiteral("/etc/sudo.conf"),
                                      QStringLiteral("/usr/bin/sudo")});
        } else {
            m_distroboxRepairStep = DistroboxRepairStep::Start;
            startDistroboxRepairStep({QStringLiteral("container"), QStringLiteral("start"), name});
        }
        return true;
    }
    case DistroboxRepairStep::Start:
        m_distroboxRepairStep = DistroboxRepairStep::Chown;
        startDistroboxRepairStep({QStringLiteral("exec"), QStringLiteral("--user"), QStringLiteral("0"), name,
                                  QStringLiteral("chown"), QStringLiteral("0:0"), QStringLiteral("/etc/sudo.conf"),
                                  QStringLiteral("/usr/bin/sudo")});
        return true;
    case DistroboxRepairStep::Chown:
        m_distroboxRepairStep = DistroboxRepairStep::Chmod;
        startDistroboxRepairStep({QStringLiteral("exec"), QStringLiteral("--user"), QStringLiteral("0"), name,
                                  QStringLiteral("chmod"), QStringLiteral("4755"), QStringLiteral("/usr/bin/sudo")});
        return true;
    case DistroboxRepairStep::Chmod:
        m_distroboxRepairStep = DistroboxRepairStep::ManCacheInspect;
        startDistroboxRepairStep({QStringLiteral("exec"), QStringLiteral("--user"), QStringLiteral("0"), name,
                                  QStringLiteral("test"), QStringLiteral("-d"), QStringLiteral("/var/cache/man")});
        return true;
    case DistroboxRepairStep::ManCacheInspect:
        if (exitCode == 0) {
            m_distroboxRepairStep = DistroboxRepairStep::ManCacheOwner;
            startDistroboxRepairStep({QStringLiteral("exec"), QStringLiteral("--user"), QStringLiteral("0"), name,
                                      QStringLiteral("chown"), QStringLiteral("-R"), QStringLiteral("man:man"),
                                      QStringLiteral("/var/cache/man")});
            return true;
        }
        if (!m_distroboxRepairWasRunning) {
            m_distroboxRepairStep = DistroboxRepairStep::Stop;
            startDistroboxRepairStep({QStringLiteral("container"), QStringLiteral("stop"), name});
            return true;
        }
        m_distroboxRepairStep = DistroboxRepairStep::None;
        return false;
    case DistroboxRepairStep::ManCacheOwner:
        m_distroboxRepairStep = DistroboxRepairStep::ManCacheMode;
        startDistroboxRepairStep({QStringLiteral("exec"), QStringLiteral("--user"), QStringLiteral("0"), name,
                                  QStringLiteral("chmod"), QStringLiteral("-R"), QStringLiteral("u+rwX"),
                                  QStringLiteral("/var/cache/man")});
        return true;
    case DistroboxRepairStep::ManCacheMode:
        if (!m_distroboxRepairWasRunning) {
            m_distroboxRepairStep = DistroboxRepairStep::Stop;
            startDistroboxRepairStep({QStringLiteral("container"), QStringLiteral("stop"), name});
            return true;
        }
        m_distroboxRepairStep = DistroboxRepairStep::None;
        return false;
    case DistroboxRepairStep::Stop:
        m_distroboxRepairStep = DistroboxRepairStep::None;
        return false;
    case DistroboxRepairStep::None:
        return false;
    }
    return false;
}

void AppHubBackend::emitFlatpakOperationResult(Operation operation,
                                               const QString &identifier,
                                               bool success,
                                               const QString &error)
{
    QString action;
    switch (operation) {
    case Operation::FlatpakCatalog:
        if (!success)
            emit remoteCatalogReady(identifier, {}, error);
        return;
    case Operation::FlatpakRepositoryRemove:
        emit remoteRemovalFinished(identifier, m_process->arguments().value(1) == QLatin1String("--system"), error);
        return;
    case Operation::FlatpakRepositoryAdd:
        action = QStringLiteral("add-repository");
        break;
    case Operation::FlatpakInstall:
        action = QStringLiteral("install");
        break;
    case Operation::FlatpakUpdate:
        action = QStringLiteral("update");
        break;
    case Operation::FlatpakRollbackInfo:
    case Operation::FlatpakRollbackParent:
        action = QStringLiteral("rollback-prepare");
        break;
    case Operation::FlatpakRollback:
        action = QStringLiteral("rollback");
        break;
    case Operation::FlatpakRemove:
        action = QStringLiteral("remove");
        break;
    default:
        return;
    }

    if (success)
        showOperationNotification(operation, identifier);
    emit flatpakOperationFinished(identifier, action, success, error);
}

void AppHubBackend::emitAppHubOperationResult(Operation operation,
                                             const QString &identifier,
                                             bool success,
                                             const QString &error)
{
    QString action;
    switch (operation) {
    case Operation::AppHubInstall:
        action = QStringLiteral("install");
        break;
    case Operation::AppHubRemove:
        action = QStringLiteral("remove");
        break;
    case Operation::AppHubRestore:
        action = QStringLiteral("restore");
        break;
    default:
        return;
    }

    if (success)
        showOperationNotification(operation, identifier);
    emit appHubOperationFinished(identifier, action, success, error);
}

void AppHubBackend::emitDistroboxOperationResult(Operation operation,
                                                 const QString &identifier,
                                                 bool success,
                                                 const QString &error)
{
    if (!success)
        m_pendingRootfulDistroboxOperation = false;

    QString action;
    switch (operation) {
    case Operation::DistroboxCreate: action = QStringLiteral("create"); break;
    case Operation::DistroboxStart: action = QStringLiteral("start"); break;
    case Operation::DistroboxStop: action = QStringLiteral("stop"); break;
    case Operation::DistroboxStopAll: action = QStringLiteral("stop-all"); break;
    case Operation::DistroboxClone: action = QStringLiteral("clone"); break;
    case Operation::DistroboxRepair: action = QStringLiteral("repair"); break;
    case Operation::DistroboxRemove: action = QStringLiteral("remove"); break;
    case Operation::DistroboxRemoveAll: action = QStringLiteral("remove-all"); break;
    case Operation::DistroboxImageRemove: action = QStringLiteral("image-remove"); break;
    default: return;
    }

    if (success)
        showOperationNotification(operation, identifier);
    emit distroboxOperationFinished(identifier, action, success, error);
}

QString AppHubBackend::notificationName(const QString &identifier) const
{
    const auto findName = [&identifier](const QList<AppModel::Item> &items) {
        for (const AppModel::Item &item : items) {
            if (item.identifier == identifier && !item.name.trimmed().isEmpty())
                return item.name.trimmed();
        }
        return QString();
    };

    const QList<AppModel *> models {
        m_flathubModel,
        m_flathubUpdatesModel,
        m_flathubRuntimeUpdatesModel,
        m_otherFlatpakModel,
        m_systemFlatpakModel,
        m_flatpakAddonsModel,
        m_flathubFeaturedModel,
        m_flathubBrowseModel,
        m_flathubBrowseFeaturedModel,
        m_flathubCollectionModel,
        m_appHubModel,
        m_appHubFeaturedModel,
        m_userBundleModel,
        m_distroboxModel,
        m_distroboxImagesModel
    };
    for (const AppModel *model : models) {
        const QString name = findName(model->items());
        if (!name.isEmpty())
            return name;
    }

    for (AppModel *model : m_flathubCategoryModels) {
        const QString name = findName(model->items());
        if (!name.isEmpty())
            return name;
    }

    QString name = findName(m_allAppHubItems);
    if (name.isEmpty())
        name = findName(m_allDistroboxItems);
    if (!name.isEmpty())
        return name;

    name = identifier.section(QStringLiteral("/"), 0, 0).section(QStringLiteral("."), -1).trimmed();
    return name.isEmpty() ? identifier : name;
}

void AppHubBackend::showOperationNotification(Operation operation, const QString &identifier) const
{
    const QString executable = findExecutable(QStringLiteral("notify-send"));
    if (executable.isEmpty())
        return;

    const QString subject = m_operationDisplayName.isEmpty() ? notificationName(identifier) : m_operationDisplayName;
    QString title;
    QString body;
    switch (operation) {
    case Operation::FlatpakInstall:
        title = tr("%1 was installed.").arg(subject);
        break;
    case Operation::FlatpakUpdate:
        title = identifier == QStringLiteral("all-flatpaks")
            ? tr("Flatpaks were updated.")
            : tr("%1 was updated.").arg(subject);
        break;
    case Operation::FlatpakRollback:
        title = tr("%1 was rolled back.").arg(subject);
        break;
    case Operation::FlatpakRemove:
        title = tr("%1 was removed.").arg(subject);
        break;
    case Operation::FlatpakAddonInstall:
        title = tr("Add-on installed");
        body = tr("%1 was installed successfully.").arg(identifier);
        break;
    case Operation::FlatpakAddonRemove:
        title = tr("Add-on removed");
        body = tr("%1 was removed successfully.").arg(identifier);
        break;
    case Operation::AppHubInstall:
        title = tr("AppBox activated");
        body = tr("%1 was activated successfully.").arg(identifier);
        break;
    case Operation::AppHubRemove:
        title = tr("AppBox removed");
        body = tr("%1 was removed successfully.").arg(identifier);
        break;
    case Operation::AppHubRestore:
        title = tr("AppBox restored");
        body = tr("%1 was restored successfully.").arg(identifier);
        break;
    case Operation::UserBundleGenerate:
        title = tr("Bundle project generated");
        body = tr("%1 is ready to edit.").arg(identifier);
        break;
    case Operation::UserBundleBuild:
        title = tr("Bundle built");
        body = tr("%1 was built successfully.").arg(identifier);
        break;
    case Operation::DistroboxCreate:
        title = tr("Container created");
        body = tr("%1 was created successfully.").arg(identifier);
        break;
    case Operation::DistroboxStart:
        title = tr("Container started");
        body = tr("%1 was started successfully.").arg(identifier);
        break;
    case Operation::DistroboxStop:
        title = tr("Container stopped");
        body = tr("%1 was stopped successfully.").arg(identifier);
        break;
    case Operation::DistroboxStopAll:
        title = tr("Containers stopped");
        body = tr("All running containers were stopped.");
        break;
    case Operation::DistroboxClone:
        title = tr("Container cloned");
        body = tr("%1 was cloned successfully.").arg(identifier);
        break;
    case Operation::DistroboxRepair:
        title = tr("Container repaired");
        body = tr("%1 was repaired successfully.").arg(identifier);
        break;
    case Operation::DistroboxRemove:
        title = tr("Container deleted");
        body = tr("%1 was deleted successfully.").arg(identifier);
        break;
    case Operation::DistroboxRemoveAll:
        title = tr("Containers deleted");
        body = tr("All containers were deleted.");
        break;
    case Operation::DistroboxImageRemove:
        title = tr("Container image removed");
        body = tr("%1 was removed successfully.").arg(subject);
        break;
    default:
        return;
    }

    QStringList arguments {
        QStringLiteral("--app-name=AppFinder"),
        QStringLiteral("--icon=nx-software-center"),
        title
    };
    if (!body.isEmpty())
        arguments.append(body);
    QProcess::startDetached(executable, arguments);
}

void AppHubBackend::initializeFlathub()
{
    if (m_flathubInitialized)
        return;

    m_flathubInitialized = true;
    refreshFlathubFeatured();
    m_flathubCollectionCache.clear();
    m_flathubCollectionNextPage.clear();
    m_flathubCollectionTotalPages.clear();
    refreshFlathubCollection();
    refreshFlathubCategories();
}

void AppHubBackend::refresh()
{
    QTimer::singleShot(0, this, [this] {
        refreshAppHubRepository();
        refreshUserBundles();
        setStatusMessage(QStringLiteral("Sources refreshed."));
    });
}

void AppHubBackend::loadMoreFlathubCollection()
{
    if (m_flathubCollectionLoading || !flathubCollectionHasMore())
        return;

    requestFlathubCollectionPage(m_flathubCollectionNextPage.value(m_flathubCollection, 1));
}

AppModel *AppHubBackend::flathubCategoryModel(const QString &category) const
{
    return m_flathubCategoryModels.value(category, nullptr);
}

bool AppHubBackend::flathubCategoryLoading(const QString &category) const
{
    return m_flathubCategoryRequests.contains(category);
}

bool AppHubBackend::flathubCategoryHasMore(const QString &category) const
{
    const int nextPage = m_flathubCategoryNextPage.value(category, 1);
    const int totalPages = m_flathubCategoryTotalPages.value(category, 0);
    return totalPages > 0 && nextPage <= totalPages;
}

void AppHubBackend::loadMoreFlathubCategory(const QString &category)
{
    if (!m_flathubCategoryModels.contains(category) || flathubCategoryLoading(category) || !flathubCategoryHasMore(category))
        return;

    requestFlathubCategoryPage(category, m_flathubCategoryNextPage.value(category, 1));
}

void AppHubBackend::browseFlathubCategory(const QString &category, const QString &subcategory)
{
    if (!flathubBrowseCategorySlugs().contains(category) || (!subcategory.isEmpty() && !isSafeIdentifier(subcategory)))
        return;

    if (category == m_flathubBrowseCategory && subcategory == m_flathubBrowseSubcategory)
        return;

    const bool categoryChanged = category != m_flathubBrowseCategory;
    cancelFlathubBrowseRequests(categoryChanged);
    m_flathubBrowseCategory = category;
    m_flathubBrowseSubcategory = subcategory;
    const QString cacheKey = flathubBrowseCacheKey(category, subcategory);
    m_flathubBrowseNextPage = m_flathubBrowseNextPageCache.value(cacheKey, 1);
    m_flathubBrowseTotalPages = m_flathubBrowseTotalPagesCache.value(cacheKey, 0);
    m_flathubBrowseModel->setItems(m_flathubBrowseCache.value(cacheKey));

    if (categoryChanged) {
        const auto featured = m_flathubBrowseFeaturedCache.constFind(category);
        m_flathubBrowseFeaturedModel->setItems(featured == m_flathubBrowseFeaturedCache.cend()
                                                   ? QList<AppModel::Item>()
                                                   : QList<AppModel::Item>{featured.value()});
    }

    emit flathubBrowseStateChanged();

    if (!m_flathubBrowseCache.contains(cacheKey)) {
        requestFlathubBrowseCategoryPage(1);
    } else if (!subcategory.isEmpty() && flathubBrowseHasMore()) {
        requestFlathubBrowseCategoryPage(m_flathubBrowseNextPage);
    } else if (categoryChanged && m_flathubBrowseFeaturedModel->items().isEmpty()
               && !m_flathubBrowseModel->items().isEmpty()) {
        requestFlathubBrowseFeatured(m_flathubBrowseModel->items().first());
    }
}

void AppHubBackend::loadMoreFlathubBrowseCategory()
{
    if (m_flathubBrowseLoading || !flathubBrowseHasMore())
        return;

    requestFlathubBrowseCategoryPage(m_flathubBrowseNextPage);
}

void AppHubBackend::refreshAppHubRepository()
{
    const QString executable = findExecutable(QStringLiteral("nx-apphub-cli"));
    if (executable.isEmpty()) {
        refreshAppHubCatalog();
        setStatusMessage(QStringLiteral("nx-apphub-cli is not installed; using the local AppHub repository."));
        return;
    }

    if (!startOperation(executable,
                       {QStringLiteral("search"), QStringLiteral("--"), m_query.isEmpty() ? QStringLiteral("app") : m_query},
                       Operation::AppHubSync))
        return;
    setStatusMessage(QStringLiteral("Refreshing NX AppHub metadata…"));
}

void AppHubBackend::search(const QString &query)
{
    const QString normalizedQuery = query.trimmed();
    if (normalizedQuery.size() > MaxQueryLength) {
        setStatusMessage(QStringLiteral("Search text is too long."));
        return;
    }
    m_flatpakSearchRetryAttempt = 0;
    m_query = normalizedQuery;
    if (m_currentSection == Flathub) {
        cancelFlathubSearchRequests();

        if (m_operation == Operation::FlatpakSearch && m_process->state() != QProcess::NotRunning) {
            if (m_flatpakSearchQuery != m_query) {
                m_flathubModel->setItems({});
                m_process->kill();
            }
            return;
        }
    }

    switch (m_currentSection) {
    case Flathub:
        if (m_query.isEmpty()) {
            refreshFlatpakInstalled();
            m_flathubLoadedQuery = m_query;
            m_flathubSearchLoaded = true;
        } else {
            m_flathubSearchLoaded = false;
            m_flathubModel->setItems({});
            startOperation(QStringLiteral("flatpak"),
                           {QStringLiteral("search"), QStringLiteral("--columns=application,name,description,version,remotes"), QStringLiteral("--arch=%1").arg(architecture()), QStringLiteral("--"), m_query},
                           Operation::FlatpakSearch);
        }
        break;
    case AppHub:
        if (m_allAppHubItems.isEmpty())
            refreshAppHubCatalog();
        m_appHubModel->setItems(filterAppHubItems(m_allAppHubItems));
        break;
    case Distrobox:
        m_distroboxModel->setItems(filterItems(m_allDistroboxItems));
        break;
    }
}

bool AppHubBackend::appHubOsTargetMatches(const QString &target) const
{
    const QString normalizedTarget = target.trimmed();
    return !normalizedTarget.isEmpty()
        && QSysInfo::productType().compare(QStringLiteral("nitrux"), Qt::CaseInsensitive) == 0
        && QSysInfo::productVersion().trimmed() == normalizedTarget;
}

QVariantMap AppHubBackend::appHubItemDetails(const QString &identifier) const
{
    if (!isSafeIdentifier(identifier))
        return {};

    const AppModel::Item *selectedItem = nullptr;
    for (const AppModel::Item &item : m_allAppHubItems) {
        if (item.identifier == identifier) {
            selectedItem = &item;
            break;
        }
    }
    if (!selectedItem)
        return {};

    QVariantMap details = appItemVariantMap(*selectedItem);
    QVariantList similarApps;
    const QString category = normalizedAppHubCategory(*selectedItem);
    if (!category.isEmpty()) {
        for (const AppModel::Item &item : m_allAppHubItems) {
            if (item.identifier == identifier || normalizedAppHubCategory(item) != category)
                continue;

            similarApps.append(appItemVariantMap(item));
            if (similarApps.size() >= MaxFeaturedItems)
                break;
        }
    }
    details.insert(QStringLiteral("similarApps"), similarApps);
    return details;
}

void AppHubBackend::loadFlathubAppDetails(const QString &identifier)
{
    if (!isSafeIdentifier(identifier))
        return;

    AppModel::Item detailItem;
    detailItem.identifier = identifier;
    detailItem.icon = QStringLiteral("application-x-flatpak");
    bool found = false;
    const AppModel *sourceModel = nullptr;
    QString detailCategory;
    const QList<AppModel *> models = {
        m_flathubModel,
        m_flathubUpdatesModel,
        m_otherFlatpakModel,
        m_systemFlatpakModel,
        m_flathubFeaturedModel,
        m_flathubBrowseModel,
        m_flathubBrowseFeaturedModel,
        m_flathubCollectionModel
    };
    for (const AppModel *model : models) {
        if (!model)
            continue;
        for (const AppModel::Item &item : model->items()) {
            if (item.identifier == identifier) {
                detailItem = item;
                found = true;
                sourceModel = model;
                break;
            }
        }
        if (found)
            break;
    }

    for (auto iterator = m_flathubCategoryModels.cbegin(); iterator != m_flathubCategoryModels.cend(); ++iterator) {
        const AppModel *model = iterator.value();
        if (!model)
            continue;
        for (const AppModel::Item &item : model->items()) {
            if (item.identifier == identifier) {
                detailCategory = iterator.key();
                if (!found) {
                    detailItem = item;
                    found = true;
                    sourceModel = model;
                }
                break;
            }
        }
        if (!detailCategory.isEmpty())
            break;
    }

    detailItem.actionText = m_installedFlatpaks.contains(identifier) ? QStringLiteral("Remove") : QStringLiteral("Install");
    detailItem.actionIcon = m_installedFlatpaks.contains(identifier) ? QStringLiteral("edit-delete") : QStringLiteral("list-add");
    detailItem.status = m_installedFlatpaks.contains(identifier) ? QStringLiteral("Installed") : QStringLiteral("Available");

    const QString encodedIdentifier = QString::fromUtf8(QUrl::toPercentEncoding(identifier));
    QNetworkRequest request(QUrl(QStringLiteral("https://flathub.org/api/v2/appstream/%1").arg(encodedIdentifier)));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
    getWithRetry(m_network, this, request, 0,
                 [] { return true; },
                 [this, detailItem, detailCategory, sourceModel](const QByteArray &response, bool valid) mutable {
                     if (!valid || response.size() > MaxFeaturedResponseBytes)
                         return;

                     QJsonParseError parseError;
                     const QJsonDocument document = QJsonDocument::fromJson(response, &parseError);
                     if (parseError.error != QJsonParseError::NoError || !document.isObject())
                         return;

                     populateFlathubAppstreamItem(document.object(), detailItem);
                     QString category = detailCategory;
                     if (category.isEmpty()) {
                         category = detailItem.category.toLower();
                         if (category == QLatin1String("game"))
                             category = QStringLiteral("game-only");
                     }

                     const AppModel *similarModel = m_flathubCategoryModels.value(category, nullptr);
                     if (!similarModel || similarModel->items().size() < 2)
                         similarModel = sourceModel;

                     const auto similarItems = std::make_shared<QList<AppModel::Item>>();
                     QSet<QString> similarIdentifiers;
                     if (similarModel) {
                         for (AppModel::Item item : similarModel->items()) {
                             if (item.identifier == detailItem.identifier || similarIdentifiers.contains(item.identifier))
                                 continue;

                             const bool installed = m_installedFlatpaks.contains(item.identifier);
                             item.actionText = installed ? QStringLiteral("Remove") : QStringLiteral("Install");
                             item.actionIcon = installed ? QStringLiteral("edit-delete") : QStringLiteral("list-add");
                             item.status = installed ? QStringLiteral("Installed") : QStringLiteral("Available");
                             similarItems->append(item);
                             similarIdentifiers.insert(item.identifier);
                             if (similarItems->size() >= MaxFeaturedItems)
                                 break;
                         }
                     }

                     const auto emitDetails = [this, detailItem, similarItems] {
                         QVariantList similarApps;
                         for (const AppModel::Item &item : *similarItems)
                             similarApps.append(appItemVariantMap(item));

                         QVariantMap details = appItemVariantMap(detailItem);
                         details.insert(QStringLiteral("similarApps"), similarApps);
                         emit flathubAppDetailsReady(details);
                     };
                     emitDetails();

                     const auto pendingPreviews = std::make_shared<int>(0);
                     for (const AppModel::Item &item : *similarItems) {
                         if (item.screenshot.isEmpty() && isSafeIdentifier(item.identifier))
                             ++*pendingPreviews;
                     }

                     for (qsizetype index = 0; index < similarItems->size(); ++index) {
                         const AppModel::Item &item = similarItems->at(index);
                         if (!item.screenshot.isEmpty() || !isSafeIdentifier(item.identifier))
                             continue;

                         const QString encodedSimilarIdentifier = QString::fromUtf8(QUrl::toPercentEncoding(item.identifier));
                         QNetworkRequest similarRequest(QUrl(QStringLiteral("https://flathub.org/api/v2/appstream/%1").arg(encodedSimilarIdentifier)));
                         similarRequest.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
                         getWithRetry(m_network, this, similarRequest, 0,
                                      [] { return true; },
                                      [this, index, similarItems, pendingPreviews, emitDetails](const QByteArray &similarResponse, bool similarValid) {
                                          if (similarValid && similarResponse.size() <= MaxFeaturedResponseBytes) {
                                              QJsonParseError similarParseError;
                                              const QJsonDocument similarDocument = QJsonDocument::fromJson(similarResponse, &similarParseError);
                                              if (similarParseError.error == QJsonParseError::NoError && similarDocument.isObject())
                                                  populateFlathubAppstreamItem(similarDocument.object(), (*similarItems)[index]);
                                          }

                                          if (--*pendingPreviews == 0)
                                              emitDetails();
                                      });
                     }
                 });
}

static QMap<QString, QUrl> parseFlatpakRemotes(const QByteArray &output, QMap<QString, QString> *titles = nullptr)
{
    QMap<QString, QUrl> remotes;
    for (const QByteArray &line : output.split('\n')) {
        const auto fields = line.split('\t');
        if (fields.size() != 2 && !(titles && fields.size() == 3))
            continue;
        const QString name = QString::fromUtf8(fields.first()).trimmed();
        remotes.insert(name, QUrl(QString::fromUtf8(fields.at(1)).trimmed()).adjusted(QUrl::StripTrailingSlash));
        if (titles)
            titles->insert(name, QString::fromUtf8(fields.value(2)).simplified());
    }
    return remotes;
}

QMap<QString, QUrl> AppHubBackend::flatpakRemotes(bool systemWide, QMap<QString, QString> *titles) const
{
    const QByteArray output = runCommand(QStringLiteral("flatpak"),
        {QStringLiteral("remotes"), systemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
         QStringLiteral("--show-disabled"), titles ? QStringLiteral("--columns=name,url,title") : QStringLiteral("--columns=name,url")});
    return parseFlatpakRemotes(output, titles);
}

static bool isFlathubRepository(const QString &name, const QUrl &url)
{
    if (url.isEmpty())
        return name == QLatin1String("flathub");
    return (url.host() == QLatin1String("dl.flathub.org") || url.host() == QLatin1String("flathub.org"))
        && url.path() == QLatin1String("/repo");
}

void AppHubBackend::refreshOtherRemotes()
{
    QVariantList repositories;
    for (bool systemWide : {false, true}) {
        QMap<QString, QString> titles;
        const auto remotes = flatpakRemotes(systemWide, &titles);
        for (auto it = remotes.cbegin(); it != remotes.cend(); ++it) {
            if (isFlathubRepository(it.key(), it.value()))
                continue;
            QString displayName = titles.value(it.key());
            if (displayName.isEmpty() || displayName.contains(QLatin1String("://"))) {
                displayName = it.value().host();
                if (displayName.isEmpty())
                    displayName = it.key();
                displayName.replace(QRegularExpression(QStringLiteral("[-_]+")), QStringLiteral(" "));
                if (!displayName.isEmpty())
                    displayName[0] = displayName.at(0).toUpper();
            }
            repositories.append(QVariantMap{{QStringLiteral("name"), it.key()}, {QStringLiteral("url"), it.value().toString()},
                                            {QStringLiteral("displayName"), displayName}, {QStringLiteral("systemWide"), systemWide}});
        }
    }
    if (repositories != m_flatpakRepositories) {
        m_flatpakRepositories = repositories;
        emit flatpakRepositoriesChanged();
    }
}

void AppHubBackend::removeRemote(const QString &name, bool systemWide)
{
    for (const auto &entry : std::as_const(m_flatpakRepositories)) {
        const auto remote = entry.toMap();
        if (remote.value(QStringLiteral("name")).toString() != name || remote.value(QStringLiteral("systemWide")).toBool() != systemWide)
            continue;
        if (!startOperation(QStringLiteral("flatpak"),
                            {QStringLiteral("remote-delete"), systemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
                             QStringLiteral("--"), name}, Operation::FlatpakRepositoryRemove, name)) {
            emit remoteRemovalFinished(name, systemWide, statusMessage());
        } else {
            m_process->closeWriteChannel();
        }
        return;
    }
}

static QString remoteAppStreamPath(const QString &name, bool systemWide, const QString &arch)
{
    const QString root = systemWide
        ? qEnvironmentVariable("FLATPAK_SYSTEM_DIR", QStringLiteral("/var/lib/flatpak"))
        : qEnvironmentVariable("FLATPAK_USER_DIR", QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/flatpak"));
    return QDir(root).filePath(QStringLiteral("appstream/%1/%2").arg(name, arch));
}

static QString remoteAppIcon(const QDir &icons, const QString &id)
{
    for (const auto &size : {QStringLiteral("64x64"), QStringLiteral("128x128")}) {
        const QString path = icons.filePath(size + QLatin1Char('/') + id + QStringLiteral(".png"));
        if (QFileInfo(path).isFile())
            return QUrl::fromLocalFile(path).toString();
    }
    return {};
}

static int remoteLanguageRank(const QXmlStreamReader &xml, const QString &locale)
{
    const QString lang = xml.attributes().value(QStringLiteral("xml:lang")).toString().replace(QLatin1Char('-'), QLatin1Char('_'));
    return lang == locale ? 3 : lang == locale.section(QLatin1Char('_'), 0, 0) ? 2 : lang.isEmpty() ? 1 : 0;
}

static void readRemoteText(QXmlStreamReader &xml, const QString &locale, QString &value, int &rank)
{
    const int candidate = remoteLanguageRank(xml, locale);
    const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements).simplified();
    if (candidate > rank && !text.isEmpty()) {
        value = text;
        rank = candidate;
    }
}

static void readRemoteDescription(QXmlStreamReader &xml, const QString &locale, QVariantMap &item, int &rank)
{
    const int candidate = remoteLanguageRank(xml, locale);
    if (candidate <= rank) {
        xml.skipCurrentElement();
        return;
    }

    // Keep AppStream formatting without forwarding arbitrary markup to Qt rich text.
    QString html;
    int depth = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isCharacters()) {
            html += xml.text().toString().toHtmlEscaped();
        } else if (xml.isStartElement() || xml.isEndElement()) {
            if (xml.isEndElement() && depth == 0)
                break;
            depth += xml.isStartElement() ? 1 : -1;
            const auto tag = xml.name();
            if (tag == QLatin1String("p") || tag == QLatin1String("ul") || tag == QLatin1String("ol")
                || tag == QLatin1String("li") || tag == QLatin1String("em") || tag == QLatin1String("code")) {
                html += xml.isStartElement() ? QStringLiteral("<") : QStringLiteral("</");
                html += tag;
                html += QLatin1Char('>');
            }
        }
    }
    if (!html.trimmed().isEmpty()) {
        item.insert(QStringLiteral("description"), html.trimmed());
        rank = candidate;
    }
}

static QMap<QString, QVariantMap> remoteCatalogMetadata(const QByteArray &data)
{
    QMap<QString, QVariantMap> result;
    QXmlStreamReader xml(data);
    const QString locale = QLocale().name();
    if (!xml.readNextStartElement() || xml.name() != QLatin1String("components"))
        return {};
    while (xml.readNextStartElement()) {
        if (xml.name() != QLatin1String("component")) {
            xml.skipCurrentElement();
            continue;
        }
        QVariantMap item;
        QString id, ref, summary, developer;
        int summaryRank = 0, developerRank = 0, descriptionRank = 0;
        QStringList screenshots, categories;
        QVariantList releases;
        qint64 first = 0, last = 0;
        while (xml.readNextStartElement()) {
            const auto tag = xml.name();
            if (tag == QLatin1String("id")) {
                id = xml.readElementText();
            } else if (tag == QLatin1String("bundle") && xml.attributes().value(QStringLiteral("type")) == QLatin1String("flatpak")) {
                item.insert(QStringLiteral("runtime"), xml.attributes().value(QStringLiteral("runtime")).toString());
                ref = xml.readElementText().trimmed();
            } else if (tag == QLatin1String("summary")) {
                readRemoteText(xml, locale, summary, summaryRank);
            } else if (tag == QLatin1String("description")) {
                readRemoteDescription(xml, locale, item, descriptionRank);
            } else if (tag == QLatin1String("developer_name")) {
                readRemoteText(xml, locale, developer, developerRank);
            } else if (tag == QLatin1String("developer")) {
                while (xml.readNextStartElement()) {
                    if (xml.name() == QLatin1String("name"))
                        readRemoteText(xml, locale, developer, developerRank);
                    else
                        xml.skipCurrentElement();
                }
            } else if (tag == QLatin1String("project_license")) {
                item.insert(QStringLiteral("license"), xml.readElementText().trimmed());
            } else if (tag == QLatin1String("url") && xml.attributes().value(QStringLiteral("type")) == QLatin1String("homepage")) {
                const QUrl url(xml.readElementText().trimmed());
                if (!url.host().isEmpty() && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http")))
                    item.insert(QStringLiteral("homepage"), url.toString());
            } else if (tag == QLatin1String("categories")) {
                while (xml.readNextStartElement()) {
                    if (xml.name() == QLatin1String("category"))
                        categories.append(xml.readElementText().trimmed());
                    else
                        xml.skipCurrentElement();
                }
            } else if (tag == QLatin1String("screenshots")) {
                while (xml.readNextStartElement()) {
                    if (xml.name() != QLatin1String("screenshot")) {
                        xml.skipCurrentElement();
                        continue;
                    }
                    const bool preferred = xml.attributes().value(QStringLiteral("type")) == QLatin1String("default");
                    QString image;
                    while (xml.readNextStartElement()) {
                        if (xml.name() != QLatin1String("image")) {
                            xml.skipCurrentElement();
                            continue;
                        }
                        const bool thumbnail = xml.attributes().value(QStringLiteral("type")) == QLatin1String("thumbnail");
                        const QUrl url(xml.readElementText().trimmed());
                        if ((!thumbnail || image.isEmpty()) && url.scheme() == QLatin1String("https") && !url.host().isEmpty())
                            image = url.toString();
                    }
                    if (!image.isEmpty() && !screenshots.contains(image)) {
                        if (preferred)
                            screenshots.prepend(image);
                        else
                            screenshots.append(image);
                    }
                }
            } else if (tag == QLatin1String("releases")) {
                while (xml.readNextStartElement()) {
                    if (xml.name() == QLatin1String("release")) {
                        const auto attrs = xml.attributes();
                        qint64 stamp = attrs.value(QStringLiteral("timestamp")).toLongLong();
                        if (!stamp)
                            stamp = QDate::fromString(attrs.value(QStringLiteral("date")).toString(), Qt::ISODate).startOfDay().toSecsSinceEpoch();
                        const QString version = attrs.value(QStringLiteral("version")).toString();
                        QVariantMap release{{QStringLiteral("version"), version}, {QStringLiteral("timestamp"), stamp}};
                        int releaseRank = 0;
                        while (xml.readNextStartElement()) {
                            if (xml.name() == QLatin1String("description"))
                                readRemoteDescription(xml, locale, release, releaseRank);
                            else
                                xml.skipCurrentElement();
                        }
                        if (!version.isEmpty())
                            releases.append(release);
                        if (stamp > 0 && (!first || stamp < first))
                            first = stamp;
                        last = qMax(last, stamp);
                    } else {
                        xml.skipCurrentElement();
                    }
                }
            } else {
                xml.skipCurrentElement();
            }
        }
        if (!developer.isEmpty())
            item.insert(QStringLiteral("developer"), developer);
        if (!categories.isEmpty()) {
            item.insert(QStringLiteral("category"), categories.first());
            item.insert(QStringLiteral("categories"), categories);
        }
        if (!screenshots.isEmpty()) {
            item.insert(QStringLiteral("screenshot"), screenshots.first());
            item.insert(QStringLiteral("screenshots"), screenshots);
        }
        if (!releases.isEmpty()) {
            std::stable_sort(releases.begin(), releases.end(), [](const QVariant &a, const QVariant &b) {
                return a.toMap().value(QStringLiteral("timestamp")).toLongLong() > b.toMap().value(QStringLiteral("timestamp")).toLongLong();
            });
            item.insert(QStringLiteral("releases"), releases);
            item.insert(QStringLiteral("version"), releases.first().toMap().value(QStringLiteral("version")));
        }
        if (!summary.isEmpty())
            item.insert(QStringLiteral("summary"), summary);
        item.insert(QStringLiteral("firstRelease"), first);
        item.insert(QStringLiteral("lastRelease"), last);
        result.insert(ref.isEmpty() ? id : ref, item);
    }
    return xml.hasError() ? QMap<QString, QVariantMap>() : result;
}

void AppHubBackend::browseRemote(const QString &name, bool systemWide)
{
    const QString scope = systemWide ? QStringLiteral("--system") : QStringLiteral("--user");
    const QString arch = architecture();
    if (!isSafeIdentifier(name)) {
        listRemoteApps(name, scope);
        return;
    }
    const QDir cache(remoteAppStreamPath(name, systemWide, arch));
    const auto timestamp = QFileInfo(cache.filePath(QStringLiteral(".timestamp"))).lastModified();
    if (!cache.exists(QStringLiteral("active/icons")) || !timestamp.isValid() || timestamp.addDays(1) < QDateTime::currentDateTime()) {
        if (startOperation(QStringLiteral("flatpak"),
                           {QStringLiteral("update"), scope, QStringLiteral("--appstream"), QStringLiteral("--arch=%1").arg(arch),
                            QStringLiteral("--"), name}, Operation::FlatpakCatalog, name))
            return;
        emit remoteCatalogReady(name, {}, statusMessage());
        return;
    }
    listRemoteApps(name, scope);
}

void AppHubBackend::listRemoteApps(const QString &name, const QString &scope)
{
    if (!startOperation(QStringLiteral("flatpak"),
                        {QStringLiteral("remote-ls"), scope, QStringLiteral("--app"), QStringLiteral("--arch=%1").arg(architecture()),
                         QStringLiteral("--columns=application,name,branch,commit,runtime,download-size,version"), QStringLiteral("--"), name},
                        Operation::FlatpakCatalog, name))
        emit remoteCatalogReady(name, {}, statusMessage());
}

QVariantMap AppHubBackend::installedRemoteApps(bool systemWide) const
{
    const QByteArray output = runCommand(QStringLiteral("flatpak"),
        {QStringLiteral("list"), systemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
         QStringLiteral("--app"), QStringLiteral("--arch=%1").arg(architecture()),
         QStringLiteral("--columns=application,branch,origin,active")});
    QVariantMap installed;
    for (const QByteArray &line : output.split('\n')) {
        const auto fields = QString::fromUtf8(line).split(QLatin1Char('\t'));
        if (fields.size() != 4)
            continue;
        const QString ref = fields.at(0) + QStringLiteral("//") + fields.at(1);
        installed.insert(ref, QVariantMap{{QStringLiteral("origin"), fields.at(2)},
                                          {QStringLiteral("commit"), fields.at(3).trimmed()}});
    }
    return installed;
}

void AppHubBackend::applyRemoteAppAction(const QString &name, bool systemWide, const QString &ref,
                                        const QString &displayName, const QString &action)
{
    const QString scope = systemWide ? QStringLiteral("--system") : QStringLiteral("--user");
    Operation operation;
    QString command;
    if (action == QLatin1String("install")) {
        operation = Operation::FlatpakInstall;
        command = QStringLiteral("install");
    } else if (action == QLatin1String("update")) {
        operation = Operation::FlatpakUpdate;
        command = QStringLiteral("update");
    } else if (action == QLatin1String("remove")) {
        operation = Operation::FlatpakRemove;
        command = QStringLiteral("uninstall");
    } else {
        return;
    }
    QStringList arguments{command, scope, QStringLiteral("-y"), QStringLiteral("--app"), QStringLiteral("--")};
    if (operation == Operation::FlatpakInstall) {
        arguments.append(name);
    } else {
        const QByteArray origin = runCommand(QStringLiteral("flatpak"),
            {QStringLiteral("info"), scope, QStringLiteral("--show-origin"), QStringLiteral("--"), ref});
        if (QString::fromUtf8(origin).trimmed() != name) {
            emitFlatpakOperationResult(operation, ref, false, tr("This application is no longer installed from %1.").arg(name));
            return;
        }
    }
    arguments.append(ref);
    if (startOperation(QStringLiteral("flatpak"), arguments, operation, ref))
        m_operationDisplayName = displayName;
    else
        emitFlatpakOperationResult(operation, ref, false, statusMessage());
}

QVariantMap AppHubBackend::prepareFlatpakFile(const QUrl &fileUrl)
{
    m_flatpakRef.reset();
    QFile input(fileUrl.toLocalFile());
    const bool repo = fileUrl.fileName().endsWith(QLatin1String(".flatpakrepo"), Qt::CaseInsensitive);
    const char *group = repo ? "Flatpak Repo" : "Flatpak Ref";
    const QVariantMap invalid {{QStringLiteral("repository"), repo}, {QStringLiteral("error"), repo
        ? tr("Could not read a Flatpak repository from this file.") : tr("Could not read a Flatpak application reference from this file.")}};
    if (!QFileInfo(input).isFile() || !input.open(QIODevice::ReadOnly))
        return invalid;
    const QByteArray data = input.read(MaxMetadataBytes + 1);
    if (data.size() > MaxMetadataBytes || data.contains('\0') || input.error() != QFile::NoError)
        return invalid;

    std::unique_ptr<GKeyFile, decltype(&g_key_file_unref)> ref(g_key_file_new(), g_key_file_unref);
    if (!g_key_file_load_from_data(ref.get(), data.constData(), data.size(), G_KEY_FILE_NONE, nullptr)
        || (!repo && g_key_file_get_boolean(ref.get(), group, "IsRuntime", nullptr)))
        return invalid;
    const auto value = [&](const char *key) {
        gchar *raw = g_key_file_get_string(ref.get(), group, key, nullptr);
        const QString result = QString::fromUtf8(raw);
        g_free(raw);
        return result;
    };
    QString id = repo ? QFileInfo(input).completeBaseName() : value("Name");
    if (repo) {
        id.replace(QRegularExpression(QStringLiteral("[^a-zA-Z0-9._-]+")), QStringLiteral("-"));
        if (id.isEmpty() || !id.front().isLetterOrNumber())
            id.prepend(QStringLiteral("remote-"));
    }
    const QString url = value("Url");
    const QUrl repository(url, QUrl::StrictMode);
    if (!isSafeIdentifier(id) || !repository.isValid() || repository.isRelative())
        return invalid;

    const auto remotes = flatpakRemotes(false);
    const QString existing = remotes.key(repository.adjusted(QUrl::StripTrailingSlash));
    const QString title = value("Title");
    QVariantMap details {{QStringLiteral("identifier"), id}, {QStringLiteral("name"), title.isEmpty() ? id : title},
                         {QStringLiteral("url"), url}, {QStringLiteral("repository"), repo},
                         {QStringLiteral("flathub"), isFlathubRepository(id, repository.adjusted(QUrl::StripTrailingSlash))},
                         {QStringLiteral("knownRemote"), !existing.isEmpty()}, {QStringLiteral("runtimeRepo"), value("RuntimeRepo")}};
    if (repo && !existing.isEmpty()) {
        details.insert(QStringLiteral("identifier"), existing);
        return details;
    }
    if (repo && remotes.contains(id)) {
        details.insert(QStringLiteral("error"), tr("A user repository named %1 already points to %2.").arg(id, remotes.value(id).toString()));
        return details;
    }

    const QString suffix = repo ? QStringLiteral(".flatpakrepo") : QStringLiteral(".flatpakref");
    auto snapshot = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/appfinder-XXXXXX") + suffix);
    if (!snapshot->open() || snapshot->write(data) != data.size() || !snapshot->flush()) {
        details.insert(QStringLiteral("error"), tr("Could not prepare the Flatpak file."));
        return details;
    }
    snapshot->close();
    m_flatpakRef = std::move(snapshot);
    m_flatpakRefId = id;
    m_repositoryFile = repo;
    return details;
}

void AppHubBackend::applyFlatpakFile()
{
    if (!m_flatpakRef)
        return;
    const auto operation = m_repositoryFile ? Operation::FlatpakRepositoryAdd : Operation::FlatpakInstall;
    const QStringList arguments = m_repositoryFile
        ? QStringList{QStringLiteral("remote-add"), QStringLiteral("--user"), QStringLiteral("--from"),
                      m_flatpakRefId, m_flatpakRef->fileName()}
        : QStringList{QStringLiteral("install"), QStringLiteral("--user"), QStringLiteral("-y"),
                      QStringLiteral("--noninteractive"), QStringLiteral("--from"), m_flatpakRef->fileName()};
    if (!startOperation(QStringLiteral("flatpak"), arguments, operation, m_flatpakRefId))
        emitFlatpakOperationResult(operation, m_flatpakRefId, false, statusMessage());
}

void AppHubBackend::installFlatpak(const QString &identifier)
{
    if (!isSafeIdentifier(identifier)) {
        const QString error = QStringLiteral("Invalid Flatpak identifier.");
        setStatusMessage(error);
        emitFlatpakOperationResult(Operation::FlatpakInstall, identifier, false, error);
        return;
    }
    const bool hadPendingFlatpakRemote = m_flatpakInstallNeedsRemote;
    m_flatpakInstallNeedsRemote = true;
    if (!startOperation(QStringLiteral("flatpak"),
                       {QStringLiteral("remote-add"), QStringLiteral("--user"), QStringLiteral("--if-not-exists"), QStringLiteral("flathub"), QStringLiteral("https://dl.flathub.org/repo/flathub.flatpakrepo")},
                       Operation::FlatpakInstall,
                       identifier)) {
        m_flatpakInstallNeedsRemote = hadPendingFlatpakRemote;
        emitFlatpakOperationResult(Operation::FlatpakInstall, identifier, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("Preparing Flathub for %1…").arg(identifier));
}

void AppHubBackend::launchFlatpak(const QString &identifier)
{
    if (!isSafeIdentifier(identifier))
        return;

    const QString executable = findExecutable(QStringLiteral("flatpak"));
    if (executable.isEmpty()) {
        setStatusMessage(QStringLiteral("flatpak is not installed."));
        return;
    }

    if (!QProcess::startDetached(executable, {QStringLiteral("run"), identifier}))
        setStatusMessage(QStringLiteral("Could not open %1.").arg(identifier));
}

void AppHubBackend::prepareFlatpakRollback(const QString &identifier, bool systemWide)
{
    if (m_busy) {
        emitFlatpakOperationResult(Operation::FlatpakRollbackInfo, identifier, false,
                                   tr("Another operation is still running."));
        return;
    }
    m_flatpakRollbackIdentifier.clear();
    m_flatpakRollbackRef.clear();
    m_flatpakRollbackCommit.clear();
    m_flatpakRollbackCurrentCommit.clear();
    const auto &installed = systemWide ? m_systemInstalledFlatpaks : m_userInstalledFlatpaks;
    if (!isSafeIdentifier(identifier) || !installed.contains(identifier)) {
        emitFlatpakOperationResult(Operation::FlatpakRollbackInfo, identifier, false,
                                   tr("Invalid or uninstalled Flatpak identifier."));
        return;
    }
    m_flatpakRollbackIdentifier = identifier;
    m_flatpakRollbackSystemWide = systemWide;
    if (!startOperation(QStringLiteral("flatpak"),
                        {QStringLiteral("info"), systemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
                         QStringLiteral("--show-ref"), QStringLiteral("--show-origin"), QStringLiteral("--show-commit"),
                         QStringLiteral("--"), identifier}, Operation::FlatpakRollbackInfo, identifier)) {
        emitFlatpakOperationResult(Operation::FlatpakRollbackInfo, identifier, false, statusMessage());
        return;
    }
    setStatusMessage(tr("Looking for the previous build of %1…").arg(identifier));
}

void AppHubBackend::rollbackFlatpak(const QString &identifier, bool systemWide)
{
    if (m_busy) {
        emitFlatpakOperationResult(Operation::FlatpakRollback, identifier, false,
                                   tr("Another operation is still running."));
        return;
    }
    const auto &installed = systemWide ? m_systemInstalledFlatpaks : m_userInstalledFlatpaks;
    if (identifier != m_flatpakRollbackIdentifier || systemWide != m_flatpakRollbackSystemWide
        || !installed.contains(identifier) || m_flatpakRollbackRef.isEmpty()
        || !isFlatpakCommit(m_flatpakRollbackCommit)) {
        emitFlatpakOperationResult(Operation::FlatpakRollback, identifier, false,
                                   tr("No previous build is available for this Flatpak."));
        return;
    }
    const QString flatpak = findExecutable(QStringLiteral("flatpak"));
    if (flatpak.isEmpty()) {
        emitFlatpakOperationResult(Operation::FlatpakRollback, identifier, false, tr("flatpak is not installed."));
        return;
    }
    QStringList arguments {QStringLiteral("update"), systemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
                           QStringLiteral("-y"), QStringLiteral("--app"),
                           QStringLiteral("--commit=%1").arg(m_flatpakRollbackCommit),
                           QStringLiteral("--"), m_flatpakRollbackRef};
    // Flatpak requires root permissions to deploy a specific system commit.
    if (systemWide)
        arguments.prepend(flatpak);
    if (!startOperation(systemWide ? QStringLiteral("pkexec") : flatpak, arguments,
                        Operation::FlatpakRollback, identifier)) {
        emitFlatpakOperationResult(Operation::FlatpakRollback, identifier, false, statusMessage());
        return;
    }
    m_flatpakRollbackCommit.clear();
    setStatusMessage(tr("Rolling back %1…").arg(identifier));
}

void AppHubBackend::updateFlatpak(const QString &identifier)
{
    m_flatpakUpdateSystemWide = false;
    if (!isSafeIdentifier(identifier)) {
        const QString error = QStringLiteral("Invalid Flatpak identifier.");
        setStatusMessage(error);
        emitFlatpakOperationResult(Operation::FlatpakUpdate, identifier, false, error);
        return;
    }
    if (!startOperation(QStringLiteral("flatpak"),
                        {QStringLiteral("update"), QStringLiteral("--user"), QStringLiteral("-y"), QStringLiteral("--app"), identifier},
                        Operation::FlatpakUpdate,
                        identifier)) {
        emitFlatpakOperationResult(Operation::FlatpakUpdate, identifier, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("Updating %1 from Flathub…").arg(identifier));
}

void AppHubBackend::updateFlatpakRuntime(const QString &identifier, bool systemWide)
{
    m_flatpakUpdateSystemWide = systemWide;
    if (!isSafeIdentifier(identifier)) {
        const QString error = QStringLiteral("Invalid Flatpak runtime identifier.");
        setStatusMessage(error);
        emitFlatpakOperationResult(Operation::FlatpakUpdate, identifier, false, error);
        return;
    }
    if (!startOperation(QStringLiteral("flatpak"),
                        {QStringLiteral("update"), systemWide ? QStringLiteral("--system") : QStringLiteral("--user"), QStringLiteral("-y"), QStringLiteral("--runtime"), identifier},
                        Operation::FlatpakUpdate,
                        identifier)) {
        emitFlatpakOperationResult(Operation::FlatpakUpdate, identifier, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("Updating runtime %1 from Flathub…").arg(identifier));
}

void AppHubBackend::updateAllFlatpaks()
{
    if (m_busy) {
        setStatusMessage(QStringLiteral("Another operation is still running."));
        return;
    }

    m_pendingFlatpakUpdates.clear();
    for (const AppModel::Item &item : m_flathubUpdatesModel->items())
        m_pendingFlatpakUpdates.append({item.identifier, false, false});

    const QByteArray systemAppUpdates = runCommand(
        QStringLiteral("flatpak"),
        {QStringLiteral("remote-ls"), QStringLiteral("--system"), QStringLiteral("--app"),
         QStringLiteral("--updates"), QStringLiteral("--arch=%1").arg(architecture()),
         QStringLiteral("--columns=application"), QStringLiteral("flathub")});
    for (const QByteArray &line : systemAppUpdates.split('\n')) {
        const QString identifier = QString::fromLocal8Bit(line).trimmed();
        if (isSafeIdentifier(identifier))
            m_pendingFlatpakUpdates.append({identifier, false, true});
    }

    for (const AppModel::Item &item : m_flathubRuntimeUpdatesModel->items())
        m_pendingFlatpakUpdates.append({item.identifier, true, item.integration == QStringLiteral("system")});

    if (m_pendingFlatpakUpdates.isEmpty()) {
        setStatusMessage(QStringLiteral("No Flatpak updates are available."));
        return;
    }

    m_flatpakUpdateAllActive = true;
    setStatusMessage(QStringLiteral("Updating Flatpaks and runtimes…"));
    startNextFlatpakUpdate();
}

void AppHubBackend::removeFlatpak(const QString &identifier)
{
    removeInstalledFlatpak(identifier, !m_userInstalledFlatpaks.contains(identifier) && m_systemInstalledFlatpaks.contains(identifier));
}

void AppHubBackend::removeInstalledFlatpak(const QString &identifier, bool systemWide)
{
    const QSet<QString> &installed = systemWide ? m_systemInstalledFlatpaks : m_userInstalledFlatpaks;
    if (!isSafeIdentifier(identifier) || !installed.contains(identifier)) {
        const QString error = QStringLiteral("Invalid or uninstalled Flatpak identifier.");
        setStatusMessage(error);
        emitFlatpakOperationResult(Operation::FlatpakRemove, identifier, false, error);
        return;
    }

    if (!startOperation(QStringLiteral("flatpak"),
                        {QStringLiteral("uninstall"), systemWide ? QStringLiteral("--system") : QStringLiteral("--user"), QStringLiteral("-y"), QStringLiteral("--app"), identifier},
                        Operation::FlatpakRemove,
                        identifier)) {
        emitFlatpakOperationResult(Operation::FlatpakRemove, identifier, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("Removing %1…").arg(identifier));
}

void AppHubBackend::loadFlatpakAddons(const QString &identifier, bool systemWide, bool useInstalledOrigin)
{
    const QSet<QString> &installed = systemWide ? m_systemInstalledFlatpaks : m_userInstalledFlatpaks;
    if (!isSafeIdentifier(identifier) || !installed.contains(identifier)) {
        m_flatpakAddonsApplication.clear();
        m_flatpakAddonsModel->setItems({});
        setStatusMessage(QStringLiteral("Invalid or uninstalled Flatpak identifier."));
        return;
    }

    m_flatpakAddonsOrigin = useInstalledOrigin
        ? QString::fromUtf8(runCommand(QStringLiteral("flatpak"),
            {QStringLiteral("info"), systemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
             QStringLiteral("--show-origin"), identifier})).trimmed()
        : QStringLiteral("flathub");
    m_flatpakAddonsApplication = identifier;
    m_flatpakAddonsSystemWide = systemWide;
    refreshFlatpakAddons();
}

void AppHubBackend::installFlatpakAddon(const QString &ref)
{
    if (!splitFlatpakRuntimeRef(ref)) {
        setStatusMessage(QStringLiteral("Invalid Flatpak add-on reference."));
        return;
    }

    if (!startOperation(QStringLiteral("flatpak"),
                        {QStringLiteral("install"), m_flatpakAddonsSystemWide ? QStringLiteral("--system") : QStringLiteral("--user"), QStringLiteral("-y"), QStringLiteral("--runtime"), QStringLiteral("--"), m_flatpakAddonsOrigin, ref},
                        Operation::FlatpakAddonInstall,
                        ref))
        return;
    setStatusMessage(QStringLiteral("Installing Flatpak add-on…"));
}

void AppHubBackend::removeFlatpakAddon(const QString &ref)
{
    if (!splitFlatpakRuntimeRef(ref)) {
        setStatusMessage(QStringLiteral("Invalid Flatpak add-on reference."));
        return;
    }

    if (!startOperation(QStringLiteral("flatpak"),
                        {QStringLiteral("uninstall"), m_flatpakAddonsSystemWide ? QStringLiteral("--system") : QStringLiteral("--user"), QStringLiteral("-y"), QStringLiteral("--runtime"), ref},
                        Operation::FlatpakAddonRemove,
                        ref))
        return;
    setStatusMessage(QStringLiteral("Removing Flatpak add-on…"));
}

void AppHubBackend::appHubAction(const QString &identifier)
{
    const bool installed = appHubItemInstalled(identifier);
    const Operation operation = installed ? Operation::AppHubRemove : Operation::AppHubInstall;
    if (!isSafeIdentifier(identifier)) {
        const QString error = QStringLiteral("Invalid NX AppHub identifier.");
        setStatusMessage(error);
        emitAppHubOperationResult(operation, identifier, false, error);
        return;
    }
    const QString action = installed ? QStringLiteral("remove") : QStringLiteral("install");
    if (!startOperation(QStringLiteral("nx-apphub-cli"), {action, identifier},
                       operation, identifier)) {
        emitAppHubOperationResult(operation, identifier, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("%1 %2 through NX AppHub…").arg(installed ? QStringLiteral("Removing") : QStringLiteral("Activating"), identifier));
}

void AppHubBackend::launchAppHub(const QString &identifier)
{
    if (!isSafeIdentifier(identifier))
        return;

    const QDir installDirectory(appHubInstallDirectory());
    const QStringList appBoxes = installDirectory.entryList({QStringLiteral("%1-*-%2.AppBox").arg(identifier, architecture())},
                                                              QDir::Files,
                                                              QDir::Name);
    if (appBoxes.isEmpty()) {
        setStatusMessage(QStringLiteral("AppBox is not installed."));
        return;
    }

    const QString appBoxPath = installDirectory.filePath(appBoxes.constFirst());
    if (!QProcess::startDetached(appBoxPath, {}))
        setStatusMessage(QStringLiteral("Could not open %1.").arg(identifier));
}

void AppHubBackend::initializeUserBundles()
{
    if (!m_userBundlesInitialized)
        refreshUserBundles();
}

void AppHubBackend::refreshUserBundles()
{
    m_userBundlesInitialized = true;
    QString error;
    if (!m_userBundleStore.ensureRoot(&error)) {
        m_userBundleModel->setItems({});
        m_userBundleRecipesModel->setItems({});
        m_userBundleBuildsModel->setItems({});
        setStatusMessage(error);
        return;
    }

    const QList<AppModel::Item> items = m_userBundleStore.projects();
    QList<AppModel::Item> recipes;
    QList<AppModel::Item> builds;
    for (const AppModel::Item &item : items) {
        if (item.status == QLatin1String("Bundle Built"))
            builds.append(item);
        else
            recipes.append(item);
    }
    m_userBundleModel->setItems(items);
    m_userBundleRecipesModel->setItems(recipes);
    m_userBundleBuildsModel->setItems(builds);
}

void AppHubBackend::generateUserBundle(const QString &projectId, const QVariantMap &options)
{
    QString error;
    if (!m_userBundleStore.ensureRoot(&error)) {
        setStatusMessage(error);
        emit userBundleGenerated(projectId, false, error);
        return;
    }
    if (!m_userBundleStore.isValidProjectId(projectId) || m_userBundleStore.projectExists(projectId)) {
        error = QStringLiteral("Choose a valid, unused project ID.");
        setStatusMessage(error);
        emit userBundleGenerated(projectId, false, error);
        return;
    }

    const QString package = options.value(QStringLiteral("package")).toString().trimmed();
    const QString distro = options.value(QStringLiteral("distro")).toString().trimmed().toLower();
    const QString release = options.value(QStringLiteral("release")).toString().trimmed();
    const QString integration = options.value(QStringLiteral("integration")).toString().trimmed().toLower();
    const QVariant componentsOption = options.value(QStringLiteral("components"));
    QStringList components = componentsOption.toStringList();
    if (components.isEmpty()) {
        for (const QVariant &component : componentsOption.toList())
            components.append(component.toString());
    }
    components.removeAll(QString());
    if (components.isEmpty())
        components.append(QStringLiteral("main"));

    const QStringList distributions = {QStringLiteral("debian"), QStringLiteral("ubuntu"),
                                       QStringLiteral("devuan"), QStringLiteral("kde-neon"),
                                       QStringLiteral("nitrux")};
    const QStringList integrations = {QStringLiteral("cli"), QStringLiteral("gui"), QStringLiteral("wm")};
    if (!isSafeIdentifier(package) || !distributions.contains(distro) || !isSafeIdentifier(release)
        || !integrations.contains(integration)
        || std::any_of(components.cbegin(), components.cend(), [](const QString &component) {
               return !isSafeIdentifier(component);
           })) {
        error = QStringLiteral("The template-generation details are invalid.");
        setStatusMessage(error);
        emit userBundleGenerated(projectId, false, error);
        return;
    }

    m_userBundleGenerationDirectory = std::make_unique<QTemporaryDir>(
        QDir(m_userBundleStore.rootPath()).filePath(QStringLiteral(".appfinder-XXXXXX")));
    if (!m_userBundleGenerationDirectory->isValid()) {
        error = QStringLiteral("Could not create a temporary project directory.");
        m_userBundleGenerationDirectory.reset();
        setStatusMessage(error);
        emit userBundleGenerated(projectId, false, error);
        return;
    }

    const QString staging = m_userBundleGenerationDirectory->path();
    if (!QDir(staging).mkpath(QStringLiteral("metadata"))
        || !QDir(staging).mkpath(QStringLiteral("scripts"))
        || !QDir(staging).mkpath(QStringLiteral("dist"))) {
        error = QStringLiteral("Could not prepare the project directories.");
        m_userBundleGenerationDirectory.reset();
        setStatusMessage(error);
        emit userBundleGenerated(projectId, false, error);
        return;
    }

    QStringList arguments{
        QStringLiteral("generate"),
        QStringLiteral("--package"), package,
        QStringLiteral("--distro"), distro,
        QStringLiteral("--release"), release,
        QStringLiteral("--arch"), m_userBundleStore.hostPackageArchitecture(),
        QStringLiteral("--components")
    };
    arguments.append(components);
    arguments << QStringLiteral("--output") << QDir(staging).filePath(QStringLiteral("app.yml"))
              << QStringLiteral("--description-output") << QDir(staging).filePath(QStringLiteral("metadata/app_description.md"))
              << QStringLiteral("--integration-type") << integration;

    if (!startOperation(QStringLiteral("nx-apphub-cli"), arguments,
                        Operation::UserBundleGenerate, projectId, staging)) {
        error = statusMessage();
        m_userBundleGenerationDirectory.reset();
        emit userBundleGenerated(projectId, false, error);
        return;
    }
    setStatusMessage(QStringLiteral("Generating the %1 personal-bundle project…").arg(projectId));
}

QVariantMap AppHubBackend::loadUserBundle(const QString &projectId) const
{
    return m_userBundleStore.load(projectId);
}

void AppHubBackend::launchUserBundle(const QString &projectId)
{
    const QVariantMap document = m_userBundleStore.load(projectId);
    if (!document.value(QStringLiteral("valid")).toBool()) {
        setStatusMessage(document.value(QStringLiteral("error")).toString());
        return;
    }

    const QVariantMap recipe = document.value(QStringLiteral("recipe")).toMap();
    const QString integration = recipe.value(QStringLiteral("integration")).toMap().value(QStringLiteral("type")).toString().trimmed().toLower();
    if (integration != QLatin1String("gui")) {
        setStatusMessage(QStringLiteral("Only GUI personal bundles can be opened here."));
        return;
    }

    const QString artifactPath = document.value(QStringLiteral("outputUrl")).toUrl().toLocalFile();
    const QFileInfo artifactInfo(artifactPath);
    if (!artifactInfo.isFile() || artifactInfo.isSymbolicLink()) {
        setStatusMessage(QStringLiteral("The personal bundle has not been built."));
        return;
    }

    if (QProcess::startDetached(artifactPath, {}))
        setStatusMessage(QStringLiteral("Opening %1.").arg(projectId));
    else
        setStatusMessage(QStringLiteral("Could not open %1.").arg(projectId));
}

bool AppHubBackend::createUserBundle(const QString &projectId,
                                     const QVariantMap &recipe,
                                     const QVariantMap &metadata)
{
    QString error;
    const bool created = m_userBundleStore.create(projectId, recipe, metadata, &error);
    if (created) {
        refreshUserBundles();
        setStatusMessage(QStringLiteral("Created the %1 personal-bundle project.").arg(projectId));
    } else {
        setStatusMessage(error);
    }
    emit userBundleSaved(projectId, created, error);
    return created;
}

bool AppHubBackend::saveUserBundle(const QString &projectId,
                                   const QVariantMap &recipe,
                                   const QVariantMap &metadata)
{
    QString error;
    const bool saved = m_userBundleStore.save(projectId, recipe, metadata, &error);
    if (saved) {
        refreshUserBundles();
        setStatusMessage(QStringLiteral("Saved the %1 personal-bundle project.").arg(projectId));
    } else {
        setStatusMessage(error);
    }
    emit userBundleSaved(projectId, saved, error);
    return saved;
}

bool AppHubBackend::removeUserBundle(const QString &projectId)
{
    QString error;
    const bool removed = m_userBundleStore.remove(projectId, &error);
    if (removed) {
        refreshUserBundles();
        setStatusMessage(QStringLiteral("Removed the %1 personal-bundle project.").arg(projectId));
    } else {
        setStatusMessage(error);
    }
    return removed;
}

void AppHubBackend::buildUserBundle(const QString &projectId)
{
    const QVariantMap document = m_userBundleStore.load(projectId);
    if (!document.value(QStringLiteral("valid")).toBool()) {
        const QString error = document.value(QStringLiteral("error")).toString();
        setStatusMessage(error);
        emit userBundleBuilt(projectId, false, {}, error);
        return;
    }

    const QVariantMap recipe = document.value(QStringLiteral("recipe")).toMap();
    const QString preflightError = m_userBundleStore.preflight(recipe);
    if (!preflightError.isEmpty()) {
        setStatusMessage(preflightError);
        emit userBundleBuilt(projectId, false, {}, preflightError);
        return;
    }

    const QString project = m_userBundleStore.projectPath(projectId);
    const QString dist = QDir(project).filePath(QStringLiteral("dist"));
    if (!QDir().mkpath(dist) || QFileInfo(dist).isSymbolicLink()) {
        const QString error = QStringLiteral("Could not prepare a safe build-output directory.");
        setStatusMessage(error);
        emit userBundleBuilt(projectId, false, {}, error);
        return;
    }

    m_userBundleOutputPath = m_userBundleStore.outputPath(projectId, recipe);
    const QFileInfo previousOutput(m_userBundleOutputPath);
    if (previousOutput.exists() && (!previousOutput.isFile() || previousOutput.isSymbolicLink())) {
        const QString error = QStringLiteral("The expected build output is not a safe regular file.");
        m_userBundleOutputPath.clear();
        setStatusMessage(error);
        emit userBundleBuilt(projectId, false, {}, error);
        return;
    }
    m_userBundleOutputPreviouslyExisted = previousOutput.isFile();
    m_userBundlePreviousOutputModified = previousOutput.lastModified();
    m_userBundlePreviousOutputSize = previousOutput.size();
    m_userBundleArtifactBackupDirectory.reset();
    if (m_userBundleOutputPreviouslyExisted) {
        m_userBundleArtifactBackupDirectory = std::make_unique<QTemporaryDir>();
        const QString backupPath = QDir(m_userBundleArtifactBackupDirectory->path()).filePath(QStringLiteral("previous.AppImage"));
        if (!m_userBundleArtifactBackupDirectory->isValid() || !QFile::copy(m_userBundleOutputPath, backupPath)) {
            const QString error = QStringLiteral("The existing personal bundle could not be preserved before building.");
            m_userBundleArtifactBackupDirectory.reset();
            m_userBundleOutputPath.clear();
            setStatusMessage(error);
            emit userBundleBuilt(projectId, false, {}, error);
            return;
        }
    }
    if (!m_userBundleOutputUrl.isEmpty()) {
        m_userBundleOutputUrl.clear();
        emit userBundleOutputUrlChanged();
    }

    if (!startOperation(QStringLiteral("nx-apphub-cli"),
                        {QStringLiteral("build"), QDir(project).filePath(QStringLiteral("app.yml"))},
                        Operation::UserBundleBuild, projectId, dist)) {
        const QString error = statusMessage();
        m_userBundleArtifactBackupDirectory.reset();
        m_userBundleOutputPath.clear();
        emit userBundleBuilt(projectId, false, {}, error);
        return;
    }
    setStatusMessage(QStringLiteral("Building the %1 personal bundle…").arg(projectId));
}

void AppHubBackend::cancelUserBundleBuild()
{
    if (m_operation != Operation::UserBundleBuild || m_process->state() == QProcess::NotRunning)
        return;

    appendOperationLog(QByteArray("\nBuild cancelled by the user.\n"));
    m_process->kill();
}

bool AppHubBackend::userBundleApplicationConflict(const QString &projectId) const
{
    const QVariantMap document = m_userBundleStore.load(projectId);
    if (!document.value(QStringLiteral("valid")).toBool())
        return false;

    const QString outputPath = m_userBundleStore.outputPath(projectId, document.value(QStringLiteral("recipe")).toMap());
    const QFileInfo outputInfo(outputPath);
    if (!outputInfo.isFile() || outputInfo.isSymbolicLink())
        return false;

    const QString destination = QDir(QDir::homePath() + QStringLiteral("/Applications")).filePath(outputInfo.fileName());
    const QFileInfo destinationInfo(destination);
    return destinationInfo.exists() || destinationInfo.isSymbolicLink();
}

bool AppHubBackend::moveUserBundleToApplications(const QString &projectId)
{
    return moveUserBundleToApplicationsImpl(projectId, false);
}

bool AppHubBackend::replaceUserBundleInApplications(const QString &projectId)
{
    return moveUserBundleToApplicationsImpl(projectId, true);
}

bool AppHubBackend::moveUserBundleToApplicationsImpl(const QString &projectId, bool replaceExisting)
{
    const QVariantMap document = m_userBundleStore.load(projectId);
    if (!document.value(QStringLiteral("valid")).toBool()) {
        setStatusMessage(document.value(QStringLiteral("error")).toString());
        return false;
    }

    const QString outputPath = m_userBundleStore.outputPath(projectId, document.value(QStringLiteral("recipe")).toMap());
    const QFileInfo outputInfo(outputPath);
    if (!outputInfo.isFile() || outputInfo.isSymbolicLink()) {
        setStatusMessage(QStringLiteral("The personal bundle has not been built."));
        return false;
    }

    const QDir applicationsDirectory(QDir::homePath() + QStringLiteral("/Applications"));
    if (!applicationsDirectory.mkpath(QStringLiteral("."))) {
        setStatusMessage(QStringLiteral("Could not create the Applications directory."));
        return false;
    }

    const QString destination = applicationsDirectory.filePath(outputInfo.fileName());
    const QFileInfo destinationInfo(destination);
    if (destinationInfo.exists() || destinationInfo.isSymbolicLink()) {
        if (!replaceExisting) {
            setStatusMessage(QStringLiteral("An application with this name already exists."));
            return false;
        }

        if (!destinationInfo.isFile() || destinationInfo.isSymbolicLink()) {
            setStatusMessage(QStringLiteral("The existing Applications entry cannot be replaced."));
            return false;
        }

        QTemporaryDir backupDirectory(applicationsDirectory.filePath(QStringLiteral(".appfinder-replace-XXXXXX")));
        if (!backupDirectory.isValid()) {
            setStatusMessage(QStringLiteral("Could not prepare to replace the existing application."));
            return false;
        }

        const QString backupPath = QDir(backupDirectory.path()).filePath(QStringLiteral("previous.AppImage"));
        if (!QFile::rename(destination, backupPath)) {
            setStatusMessage(QStringLiteral("Could not preserve the existing application before replacement."));
            return false;
        }

        if (!QFile::rename(outputPath, destination)) {
            if (!QFile::rename(backupPath, destination)) {
                backupDirectory.setAutoRemove(false);
                setStatusMessage(QStringLiteral("Could not move the new bundle. The existing application remains at %1.").arg(backupPath));
            } else {
                setStatusMessage(QStringLiteral("Could not move the new bundle. The existing application was restored."));
            }
            return false;
        }
    } else if (!QFile::rename(outputPath, destination)) {
        setStatusMessage(QStringLiteral("Could not move the personal bundle to Applications."));
        return false;
    }

    refreshUserBundles();
    setStatusMessage(QStringLiteral("Moved %1 to Applications.").arg(outputInfo.fileName()));
    return true;
}

bool AppHubBackend::removeUserBundleArtifact(const QString &projectId)
{
    const QVariantMap document = m_userBundleStore.load(projectId);
    if (!document.value(QStringLiteral("valid")).toBool()) {
        setStatusMessage(document.value(QStringLiteral("error")).toString());
        return false;
    }

    const QString outputPath = m_userBundleStore.outputPath(projectId, document.value(QStringLiteral("recipe")).toMap());
    const QFileInfo outputInfo(outputPath);
    if (!outputInfo.isFile() || outputInfo.isSymbolicLink()) {
        setStatusMessage(QStringLiteral("The personal bundle has not been built."));
        return false;
    }

    if (!QFile::remove(outputPath)) {
        setStatusMessage(QStringLiteral("Could not remove the personal bundle."));
        return false;
    }

    refreshUserBundles();
    setStatusMessage(QStringLiteral("Removed %1. The recipe was kept.").arg(outputInfo.fileName()));
    return true;
}

bool AppHubBackend::appHubHasBackups(const QString &identifier) const
{
    return !appHubBackupItems(identifier).isEmpty();
}

void AppHubBackend::loadAppHubBackups(const QString &identifier)
{
    m_appHubBackupsModel->setItems(appHubBackupItems(identifier));
}

void AppHubBackend::restoreAppHubBackup(const QString &identifier, const QString &backup)
{
    const QList<AppModel::Item> backups = appHubBackupItems(identifier);
    const auto selectedBackup = std::find_if(backups.cbegin(), backups.cend(), [&backup](const AppModel::Item &item) {
        return item.identifier == backup;
    });
    if (selectedBackup == backups.cend()) {
        const QString error = QStringLiteral("Invalid or unavailable NX AppHub backup.");
        setStatusMessage(error);
        emitAppHubOperationResult(Operation::AppHubRestore, identifier, false, error);
        return;
    }

    if (!startOperation(QStringLiteral("nx-apphub-cli"),
                        {QStringLiteral("downgrade"), identifier, QStringLiteral("--backup"), backup},
                        Operation::AppHubRestore,
                        identifier)) {
        emitAppHubOperationResult(Operation::AppHubRestore, identifier, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("Restoring a backup for %1…").arg(identifier));
}

bool AppHubBackend::isFlatpakInstalled(const QString &identifier) const
{
    return isSafeIdentifier(identifier) && m_installedFlatpaks.contains(identifier);
}

void AppHubBackend::createDistrobox(const QString &name, const QString &image, const QString &home, bool rootful, const QVariantMap &options)
{
    const QString normalizedName = name.trimmed();
    const QString normalizedImage = image.trimmed();
    const QString normalizedHome = home.trimmed();
    const QString additionalFlags = options.value(QStringLiteral("additionalFlags")).toString().trimmed();
    QString additionalPackages = options.value(QStringLiteral("additionalPackages")).toString().trimmed();
    const QString initPackages = options.value(QStringLiteral("initPackages")).toString().trimmed();
    const QString initHooks = options.value(QStringLiteral("initHooks")).toString().trimmed();
    const QString preInitHooks = options.value(QStringLiteral("preInitHooks")).toString().trimmed();
    if (!initPackages.isEmpty())
        additionalPackages = (additionalPackages.isEmpty() ? QString() : additionalPackages + QLatin1Char(' ')) + initPackages;
    const QString platform = options.value(QStringLiteral("platform")).toString().trimmed();
    const bool initEnabled = options.value(QStringLiteral("init")).toBool();
    const bool nvidiaEnabled = options.value(QStringLiteral("nvidia")).toBool();
    if (additionalFlags.size() > 4096 || additionalPackages.size() > 4096 || initPackages.size() > 4096
        || initHooks.size() > 4096 || preInitHooks.size() > 4096 || platform.size() > 128
        || platform.startsWith(QLatin1Char('-'))) {
        setStatusMessage(QStringLiteral("Invalid Distrobox options."));
        emitDistroboxOperationResult(Operation::DistroboxCreate, normalizedName, false, statusMessage());
        return;
    }
    if (!isSafeIdentifier(normalizedName) || normalizedImage.isEmpty() || normalizedImage.size() > MaxQueryLength
        || normalizedImage.startsWith(QLatin1Char('-')) || normalizedHome.startsWith(QLatin1Char('-'))) {
        setStatusMessage(QStringLiteral("Invalid Distrobox details."));
        emitDistroboxOperationResult(Operation::DistroboxCreate, normalizedName, false, statusMessage());
        return;
    }

    m_pendingRootfulDistroboxOperation = rootful;
    if (rootful) {
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty()) {
            setStatusMessage(QStringLiteral("PolicyKit is not installed."));
            emitDistroboxOperationResult(Operation::DistroboxCreate, normalizedName, false, statusMessage());
            return;
        }
        if (helper.isEmpty()) {
            setStatusMessage(QStringLiteral("The rootful container helper is not installed."));
            emitDistroboxOperationResult(Operation::DistroboxCreate, normalizedName, false, statusMessage());
            return;
        }

        QStringList arguments {helper, QStringLiteral("create"), normalizedName, normalizedImage};
        arguments.append(normalizedHome);
        if (!additionalFlags.isEmpty() || !additionalPackages.isEmpty() || !initHooks.isEmpty() || !preInitHooks.isEmpty() || initEnabled || nvidiaEnabled || !platform.isEmpty()) {
            QJsonObject optionObject;
            optionObject.insert(QStringLiteral("additionalFlags"), additionalFlags);
            optionObject.insert(QStringLiteral("additionalPackages"), additionalPackages);
            optionObject.insert(QStringLiteral("initHooks"), initHooks);
            optionObject.insert(QStringLiteral("preInitHooks"), preInitHooks);
            optionObject.insert(QStringLiteral("init"), initEnabled);
            optionObject.insert(QStringLiteral("nvidia"), nvidiaEnabled);
            optionObject.insert(QStringLiteral("platform"), platform);
            arguments.append(QString::fromUtf8(QJsonDocument(optionObject).toJson(QJsonDocument::Compact)));
        }
        if (!startOperation(pkexec, arguments, Operation::DistroboxCreate, normalizedName)) {
            emitDistroboxOperationResult(Operation::DistroboxCreate, normalizedName, false, statusMessage());
            return;
        }
    } else {
        const QString executable = findExecutable(QStringLiteral("distrobox-create"));
        if (executable.isEmpty()) {
            setStatusMessage(QStringLiteral("distrobox-create is not installed."));
            emitDistroboxOperationResult(Operation::DistroboxCreate, normalizedName, false, statusMessage());
            return;
        }

        QStringList arguments {QStringLiteral("--yes"), QStringLiteral("--name"), normalizedName, QStringLiteral("--image"), normalizedImage};
        if (!normalizedHome.isEmpty())
            arguments << QStringLiteral("--home") << normalizedHome;
        if (!additionalFlags.isEmpty())
            arguments << QStringLiteral("--additional-flags") << additionalFlags;
        if (!additionalPackages.isEmpty())
            arguments << QStringLiteral("--additional-packages") << additionalPackages;
        if (!initHooks.isEmpty())
            arguments << QStringLiteral("--init-hooks") << initHooks;
        if (!preInitHooks.isEmpty())
            arguments << QStringLiteral("--pre-init-hooks") << preInitHooks;
        if (initEnabled)
            arguments << QStringLiteral("--init");
        if (nvidiaEnabled)
            arguments << QStringLiteral("--nvidia");
        if (!platform.isEmpty())
            arguments << QStringLiteral("--platform") << platform;
        if (!startOperation(executable, arguments, Operation::DistroboxCreate, normalizedName, {}, true)) {
            emitDistroboxOperationResult(Operation::DistroboxCreate, normalizedName, false, statusMessage());
            return;
        }
    }

    setStatusMessage(QStringLiteral("Creating %1…").arg(normalizedName));
}

bool AppHubBackend::startDistroboxContainer(const QString &name)
{
    const QString executable = findExecutable(QStringLiteral("podman"));
    if (executable.isEmpty()) {
        setStatusMessage(QStringLiteral("podman is not installed."));
        return false;
    }
    if (!startOperation(executable,
                        {QStringLiteral("container"), QStringLiteral("start"), name},
                        Operation::DistroboxStart,
                        name)) {
        return false;
    }
    setStatusMessage(QStringLiteral("Starting %1…").arg(name));
    return true;
}

void AppHubBackend::startDistrobox(const QString &name)
{
    if (!isSafeIdentifier(name)) {
        const QString error = QStringLiteral("Invalid Distrobox name.");
        setStatusMessage(error);
        emitDistroboxOperationResult(Operation::DistroboxStart, name, false, error);
        return;
    }
    if (findExecutable(QStringLiteral("podman")).isEmpty()) {
        const QString error = QStringLiteral("podman is not installed.");
        setStatusMessage(error);
        emitDistroboxOperationResult(Operation::DistroboxStart, name, false, error);
        return;
    }

    const bool rootShared = rootMountIsShared();
    if (isRootfulDistrobox(name)) {
        m_pendingRootfulDistroboxOperation = true;
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The rootful container helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxStart, name, false, error);
            return;
        }
        if (!startOperation(pkexec,
                            {helper, QStringLiteral("start"), name},
                            Operation::DistroboxStart,
                            name)) {
            emitDistroboxOperationResult(Operation::DistroboxStart, name, false, statusMessage());
            return;
        }
        setStatusMessage(QStringLiteral("Starting %1…").arg(name));
        return;
    }

    if (!rootShared) {
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The Distrobox helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxStart, name, false, error);
            return;
        }
        if (!startOperation(pkexec,
                            {helper, QStringLiteral("make-rshared")},
                            Operation::DistroboxMount,
                            name)) {
            emitDistroboxOperationResult(Operation::DistroboxStart, name, false, statusMessage());
            return;
        }
        setStatusMessage(QStringLiteral("Authorizing container start…"));
        return;
    }

    if (!startDistroboxContainer(name))
        emitDistroboxOperationResult(Operation::DistroboxStart, name, false, statusMessage());
}

void AppHubBackend::stopDistrobox(const QString &name)
{
    if (!isSafeIdentifier(name)) {
        setStatusMessage(QStringLiteral("Invalid Distrobox name."));
        emitDistroboxOperationResult(Operation::DistroboxStop, name, false, statusMessage());
        return;
    }
    const QString executable = findExecutable(QStringLiteral("podman"));
    if (executable.isEmpty()) {
        setStatusMessage(QStringLiteral("podman is not installed."));
        emitDistroboxOperationResult(Operation::DistroboxStop, name, false, statusMessage());
        return;
    }
    if (isRootfulDistrobox(name)) {
        m_pendingRootfulDistroboxOperation = true;
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The rootful container helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxStop, name, false, error);
            return;
        }
        if (!startOperation(pkexec,
                            {helper, QStringLiteral("stop"), name},
                            Operation::DistroboxStop,
                            name)) {
            emitDistroboxOperationResult(Operation::DistroboxStop, name, false, statusMessage());
            return;
        }
    } else if (!startOperation(executable, {QStringLiteral("container"), QStringLiteral("kill"), name}, Operation::DistroboxStop, name)) {
        emitDistroboxOperationResult(Operation::DistroboxStop, name, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("Stopping %1…").arg(name));
}

void AppHubBackend::stopAllDistroboxes()
{
    refreshDistrobox();
    QStringList rootfulNames;
    QStringList rootlessNames;
    for (const AppModel::Item &item : m_allDistroboxItems) {
        const QString status = item.status.toLower();
        if (!isSafeIdentifier(item.identifier)
            || (!status.contains(QLatin1String("up")) && !status.contains(QLatin1String("running"))))
            continue;

        if (isRootfulDistrobox(item.identifier))
            rootfulNames.append(item.identifier);
        else
            rootlessNames.append(item.identifier);
    }

    if (rootfulNames.isEmpty() && rootlessNames.isEmpty()) {
        setStatusMessage(QStringLiteral("No running Distrobox containers."));
        return;
    }

    m_pendingDistroboxBulkNames = rootfulNames.isEmpty() ? QStringList() : rootlessNames;
    m_pendingRootfulDistroboxOperation = !rootfulNames.isEmpty();
    if (!rootfulNames.isEmpty()) {
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            m_pendingDistroboxBulkNames.clear();
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The rootful container helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxStopAll, {}, false, error);
            return;
        }

        QStringList arguments {helper, QStringLiteral("stop-all")};
        arguments.append(rootfulNames);
        if (!startOperation(pkexec, arguments, Operation::DistroboxStopAll)) {
            m_pendingDistroboxBulkNames.clear();
            emitDistroboxOperationResult(Operation::DistroboxStopAll, {}, false, statusMessage());
            return;
        }
    } else {
        QStringList arguments {QStringLiteral("container"), QStringLiteral("stop")};
        arguments.append(rootlessNames);
        if (!startOperation(QStringLiteral("podman"), arguments, Operation::DistroboxStopAll)) {
            m_pendingDistroboxBulkNames.clear();
            emitDistroboxOperationResult(Operation::DistroboxStopAll, {}, false, statusMessage());
            return;
        }
    }

    setStatusMessage(QStringLiteral("Stopping containers…"));
}

void AppHubBackend::cloneDistrobox(const QString &source, const QString &name)
{
    if (!isSafeIdentifier(source) || !isSafeIdentifier(name)) {
        setStatusMessage(QStringLiteral("Invalid Distrobox name."));
        emitDistroboxOperationResult(Operation::DistroboxClone, name, false, statusMessage());
        return;
    }

    if (isRootfulDistrobox(source)) {
        m_pendingRootfulDistroboxOperation = true;
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The rootful container helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxClone, name, false, error);
            return;
        }
        if (!startOperation(pkexec,
                            {helper, QStringLiteral("clone"), source, name},
                            Operation::DistroboxClone,
                            name)) {
            emitDistroboxOperationResult(Operation::DistroboxClone, name, false, statusMessage());
            return;
        }
    } else {
        const QString executable = findExecutable(QStringLiteral("distrobox-create"));
        if (executable.isEmpty()) {
            setStatusMessage(QStringLiteral("distrobox-create is not installed."));
            emitDistroboxOperationResult(Operation::DistroboxClone, name, false, statusMessage());
            return;
        }
        if (!startOperation(executable,
                            {QStringLiteral("--clone"), source, QStringLiteral("--name"), name},
                            Operation::DistroboxClone,
                            name,
                            {},
                            true)) {
            emitDistroboxOperationResult(Operation::DistroboxClone, name, false, statusMessage());
            return;
        }
    }

    setStatusMessage(QStringLiteral("Cloning %1 as %2…").arg(source, name));
}

void AppHubBackend::repairDistrobox(const QString &name)
{
    if (!isSafeIdentifier(name)) {
        setStatusMessage(QStringLiteral("Invalid Distrobox name."));
        emitDistroboxOperationResult(Operation::DistroboxRepair, name, false, statusMessage());
        return;
    }
    const QString executable = findExecutable(QStringLiteral("podman"));
    if (executable.isEmpty()) {
        setStatusMessage(QStringLiteral("podman is not installed."));
        emitDistroboxOperationResult(Operation::DistroboxRepair, name, false, statusMessage());
        return;
    }

    if (isRootfulDistrobox(name)) {
        m_pendingRootfulDistroboxOperation = true;
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The rootful container helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxRepair, name, false, error);
            return;
        }
        if (!startOperation(pkexec,
                            {helper, QStringLiteral("repair"), name},
                            Operation::DistroboxRepair,
                            name)) {
            emitDistroboxOperationResult(Operation::DistroboxRepair, name, false, statusMessage());
            return;
        }
        setStatusMessage(QStringLiteral("Repairing %1…").arg(name));
        return;
    }

    m_distroboxRepairWasRunning = false;
    m_distroboxRepairStep = DistroboxRepairStep::Inspect;
    if (!startOperation(executable,
                        {QStringLiteral("container"), QStringLiteral("inspect"), QStringLiteral("--format"),
                         QStringLiteral("{{.State.Running}}"), name},
                        Operation::DistroboxRepair,
                        name)) {
        m_distroboxRepairStep = DistroboxRepairStep::None;
        emitDistroboxOperationResult(Operation::DistroboxRepair, name, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("Repairing %1…").arg(name));
}

void AppHubBackend::removeDistrobox(const QString &name)
{
    if (!isSafeIdentifier(name)) {
        setStatusMessage(QStringLiteral("Invalid Distrobox name."));
        emitDistroboxOperationResult(Operation::DistroboxRemove, name, false, statusMessage());
        return;
    }
    const QString executable = findExecutable(QStringLiteral("podman"));
    if (executable.isEmpty()) {
        setStatusMessage(QStringLiteral("podman is not installed."));
        emitDistroboxOperationResult(Operation::DistroboxRemove, name, false, statusMessage());
        return;
    }
    if (isRootfulDistrobox(name)) {
        m_pendingRootfulDistroboxOperation = true;
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The rootful container helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxRemove, name, false, error);
            return;
        }
        if (!startOperation(pkexec,
                            {helper, QStringLiteral("remove"), name},
                            Operation::DistroboxRemove,
                            name)) {
            emitDistroboxOperationResult(Operation::DistroboxRemove, name, false, statusMessage());
            return;
        }
    } else if (!startOperation(executable,
                               {QStringLiteral("container"), QStringLiteral("rm"), QStringLiteral("--force"), name},
                               Operation::DistroboxRemove,
                               name)) {
        emitDistroboxOperationResult(Operation::DistroboxRemove, name, false, statusMessage());
        return;
    }
    setStatusMessage(QStringLiteral("Removing %1…").arg(name));
}

void AppHubBackend::removeAllDistroboxes()
{
    refreshDistrobox();
    QStringList rootfulNames;
    QStringList rootlessNames;
    for (const AppModel::Item &item : m_allDistroboxItems) {
        if (!isSafeIdentifier(item.identifier))
            continue;

        if (isRootfulDistrobox(item.identifier))
            rootfulNames.append(item.identifier);
        else
            rootlessNames.append(item.identifier);
    }

    if (rootfulNames.isEmpty() && rootlessNames.isEmpty()) {
        setStatusMessage(QStringLiteral("No Distrobox containers to delete."));
        return;
    }

    m_pendingDistroboxBulkNames = rootfulNames.isEmpty() ? QStringList() : rootlessNames;
    m_pendingRootfulDistroboxOperation = !rootfulNames.isEmpty();
    if (!rootfulNames.isEmpty()) {
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            m_pendingDistroboxBulkNames.clear();
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The rootful container helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxRemoveAll, {}, false, error);
            return;
        }

        QStringList arguments {helper, QStringLiteral("remove-all")};
        arguments.append(rootfulNames);
        if (!startOperation(pkexec, arguments, Operation::DistroboxRemoveAll)) {
            m_pendingDistroboxBulkNames.clear();
            emitDistroboxOperationResult(Operation::DistroboxRemoveAll, {}, false, statusMessage());
            return;
        }
    } else {
        QStringList arguments {QStringLiteral("container"), QStringLiteral("rm"), QStringLiteral("--force")};
        arguments.append(rootlessNames);
        if (!startOperation(QStringLiteral("podman"), arguments, Operation::DistroboxRemoveAll)) {
            m_pendingDistroboxBulkNames.clear();
            emitDistroboxOperationResult(Operation::DistroboxRemoveAll, {}, false, statusMessage());
            return;
        }
    }

    setStatusMessage(QStringLiteral("Deleting containers…"));
}

void AppHubBackend::openDistrobox(const QString &name)
{
    if (!isSafeIdentifier(name)) {
        setStatusMessage(QStringLiteral("Invalid Distrobox name."));
        emit distroboxOperationFinished(name, QStringLiteral("open"), false, statusMessage());
        return;
    }

    refreshDistrobox();
    const auto container = std::find_if(m_allDistroboxItems.cbegin(), m_allDistroboxItems.cend(), [&name](const AppModel::Item &item) {
        return item.identifier == name;
    });
    if (container == m_allDistroboxItems.cend()) {
        setStatusMessage(QStringLiteral("Container %1 was not found.").arg(name));
        emit distroboxOperationFinished(name, QStringLiteral("open"), false, statusMessage());
        return;
    }

    const QString status = container->status.toLower();
    const bool running = status.contains(QLatin1String("up")) || status.contains(QLatin1String("running"));
    if (!running) {
        m_pendingDistroboxOpen = name;
        startDistrobox(name);
        if (m_operation != Operation::DistroboxStart)
            m_pendingDistroboxOpen.clear();
        return;
    }

    openDistroboxInStation(name);
}

void AppHubBackend::removeDistroboxImage(const QString &identifier, bool rootful)
{
    if (!isSafeContainerImageIdentifier(identifier)) {
        setStatusMessage(QStringLiteral("Invalid container image identifier."));
        emitDistroboxOperationResult(Operation::DistroboxImageRemove, identifier, false, statusMessage());
        return;
    }

    if (rootful) {
        const QString pkexec = findExecutable(QStringLiteral("pkexec"));
        const QString helper = distroboxHelper();
        if (pkexec.isEmpty() || helper.isEmpty()) {
            const QString error = pkexec.isEmpty()
                ? QStringLiteral("PolicyKit is not installed.")
                : QStringLiteral("The rootful container helper is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxImageRemove, identifier, false, error);
            return;
        }

        m_pendingRootfulDistroboxOperation = true;
        if (!startOperation(pkexec,
                            {helper, QStringLiteral("image-remove"), identifier},
                            Operation::DistroboxImageRemove,
                            identifier)) {
            emitDistroboxOperationResult(Operation::DistroboxImageRemove, identifier, false, statusMessage());
            return;
        }
    } else {
        const QString engine = containerEngine();
        if (engine.isEmpty()) {
            const QString error = QStringLiteral("podman or docker is not installed.");
            setStatusMessage(error);
            emitDistroboxOperationResult(Operation::DistroboxImageRemove, identifier, false, error);
            return;
        }
        if (!startOperation(engine,
                            {QStringLiteral("image"), QStringLiteral("rm"), identifier},
                            Operation::DistroboxImageRemove,
                            identifier)) {
            emitDistroboxOperationResult(Operation::DistroboxImageRemove, identifier, false, statusMessage());
            return;
        }
    }

    setStatusMessage(QStringLiteral("Removing image %1…").arg(identifier.left(12)));
}

void AppHubBackend::openDistroboxInStation(const QString &name)
{
    const QString executable = findExecutable(QStringLiteral("distrobox"));
    if (executable.isEmpty()) {
        setStatusMessage(QStringLiteral("distrobox is not installed."));
        emit distroboxOperationFinished(name, QStringLiteral("open"), false, statusMessage());
        return;
    }

    const QString terminal = findExecutable(QStringLiteral("station"));
    if (terminal.isEmpty()) {
        setStatusMessage(QStringLiteral("Station is not installed."));
        emit distroboxOperationFinished(name, QStringLiteral("open"), false, statusMessage());
        return;
    }

    QStringList arguments {
        QStringLiteral("--command"), executable,
        QStringLiteral("--argument"), QStringLiteral("enter")
    };
    if (isRootfulDistrobox(name))
        arguments << QStringLiteral("--argument") << QStringLiteral("--root");
    arguments << QStringLiteral("--argument") << name
              << QStringLiteral("--working-directory") << QDir::homePath();
    if (QProcess::startDetached(terminal, arguments)) {
        setStatusMessage(QStringLiteral("Opening a Station terminal in %1.").arg(name));
        return;
    }

    setStatusMessage(QStringLiteral("Could not open %1 in Station.").arg(name));
    emit distroboxOperationFinished(name, QStringLiteral("open"), false, statusMessage());
}

void AppHubBackend::refreshOtherInstalledApps()
{
    refreshFlatpakInstalled(true);
}

void AppHubBackend::refreshFlatpakAfterUpdate(const std::function<void()> &finished, bool afterOperation)
{
    const QList<QStringList> commands {
        {QStringLiteral("list"), QStringLiteral("--user"), QStringLiteral("--app"), QStringLiteral("--columns=application,name,origin,version,arch,size")},
        {QStringLiteral("list"), QStringLiteral("--system"), QStringLiteral("--app"), QStringLiteral("--columns=application,name,origin,version,arch,size")},
        {QStringLiteral("remotes"), QStringLiteral("--user"), QStringLiteral("--show-disabled"), QStringLiteral("--columns=name,url")},
        {QStringLiteral("remotes"), QStringLiteral("--system"), QStringLiteral("--show-disabled"), QStringLiteral("--columns=name,url")},
        {QStringLiteral("remote-ls"),
         QStringLiteral("--user"),
         QStringLiteral("--app"),
         QStringLiteral("--updates"),
         QStringLiteral("--arch=%1").arg(architecture()),
         QStringLiteral("--columns=application,name,version,download-size"),
         QStringLiteral("flathub")},
        {QStringLiteral("remote-ls"),
         QStringLiteral("--user"),
         QStringLiteral("--runtime"),
         QStringLiteral("--updates"),
         QStringLiteral("--arch=%1").arg(architecture()),
         QStringLiteral("--columns=application,name,version,download-size"),
         QStringLiteral("flathub")},
        {QStringLiteral("remote-ls"),
         QStringLiteral("--system"),
         QStringLiteral("--runtime"),
         QStringLiteral("--updates"),
         QStringLiteral("--arch=%1").arg(architecture()),
         QStringLiteral("--columns=application,name,version,download-size"),
         QStringLiteral("flathub")}
    };
    m_flatpakRefreshActive = true;
    emit flatpakRefreshStateChanged();
    runFlatpakRefreshCommands(commands, {}, finished, afterOperation);
}

void AppHubBackend::runFlatpakRefreshCommands(QList<QStringList> commands, QList<QByteArray> outputs,
                                              const std::function<void()> &finished, bool afterOperation)
{
    if (!afterOperation && outputs.isEmpty()) {
        const auto updateCommands = commands.mid(4);
        runRefreshCommands(QStringLiteral("flatpak"), commands.mid(0, 4), {}, [this, updateCommands, finished](const QList<QByteArray> &installedOutputs) {
            applyFlatpakInstalled(installedOutputs.at(0), installedOutputs.at(1), parseFlatpakRemotes(installedOutputs.at(2)),
                                  parseFlatpakRemotes(installedOutputs.at(3)), false);
            m_flatpakInstalledLoading = false;
            emit flatpakInstalledLoadingChanged();
            runFlatpakRefreshCommands(updateCommands, installedOutputs, finished, false);
        });
        return;
    }

    runRefreshCommands(QStringLiteral("flatpak"), commands, outputs, [this, finished, afterOperation](const QList<QByteArray> &outputs) {
        const auto applySnapshot = [this, outputs, finished, afterOperation] {
            if (afterOperation)
                applyFlatpakInstalled(outputs.at(0), outputs.at(1), parseFlatpakRemotes(outputs.at(2)),
                                      parseFlatpakRemotes(outputs.at(3)), false);
            applyFlatpakUpdates(outputs.at(4), outputs.at(5), outputs.at(6));
            m_flatpakRefreshActive = false;
            emit flatpakRefreshStateChanged();
            finished();
        };
        if (afterOperation && m_operation == Operation::FlatpakUpdate) {
            emitFlatpakOperationResult(m_operation, m_operationIdentifier, true);
            QTimer::singleShot(qMax(0, m_flatpakUpdateRemovalDuration), this, applySnapshot);
        } else {
            if (afterOperation && m_operation == Operation::FlatpakRollback)
                emitFlatpakOperationResult(m_operation, m_operationIdentifier, true);
            applySnapshot();
        }
    });
}

void AppHubBackend::runRefreshCommands(const QString &program, QList<QStringList> commands, QList<QByteArray> outputs,
                                       const std::function<void(const QList<QByteArray> &)> &finished)
{
    if (commands.isEmpty()) {
        finished(outputs);
        return;
    }

    auto *process = new QProcess(this);
    auto *timer = new QTimer(process);
    timer->setSingleShot(true);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
    environment.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
    process->setProcessEnvironment(environment);
    auto output = std::make_shared<QByteArray>();
    auto bytesRead = std::make_shared<qsizetype>(0);
    auto timedOut = std::make_shared<bool>(false);
    connect(timer, &QTimer::timeout, process, [process, timedOut] {
        *timedOut = true;
        process->kill();
    });
    const auto readOutput = [process, output, bytesRead] {
        const QByteArray chunk = process->readAllStandardOutput();
        *bytesRead += chunk.size() + process->readAllStandardError().size();
        if (*bytesRead > MaxProcessOutputBytes)
            process->kill();
        else
            output->append(chunk);
    };
    connect(process, &QProcess::readyReadStandardOutput, process, readOutput);
    connect(process, &QProcess::readyReadStandardError, process, readOutput);
    const QStringList arguments = commands.takeFirst();
    auto complete = [this, program, process, timer, commands, outputs, finished, output, bytesRead, timedOut, readOutput]
                          (int exitCode, QProcess::ExitStatus exitStatus) mutable {
        timer->stop();
        readOutput();
        outputs.append(!*timedOut && *bytesRead <= MaxProcessOutputBytes
                       && exitStatus == QProcess::NormalExit && exitCode == 0 ? *output : QByteArray());
        process->deleteLater();
        runRefreshCommands(program, commands, outputs, finished);
    };
    connect(process, &QProcess::finished, this, complete);
    connect(process, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) mutable {
        if (error == QProcess::FailedToStart)
            complete(-1, QProcess::CrashExit);
    });
    timer->start(10000);
    process->start(findExecutable(program), arguments);
}

void AppHubBackend::refreshFlatpakInstalled(bool otherSourcesOnly)
{
    if (m_flatpakRefreshActive)
        return;

    m_flatpakInstalledLoading = true;
    emit flatpakInstalledLoadingChanged();

    const auto finished = [this] {
        if (m_currentSection == Flathub && !m_query.isEmpty())
            search(m_query);
    };
    if (!otherSourcesOnly) {
        refreshFlatpakAfterUpdate(finished, false);
        return;
    }

    m_flatpakRefreshActive = true;
    emit flatpakRefreshStateChanged();
    runRefreshCommands(QStringLiteral("flatpak"), {
        {QStringLiteral("list"), QStringLiteral("--user"), QStringLiteral("--app"), QStringLiteral("--columns=application,name,origin,version,arch,size")},
        {QStringLiteral("list"), QStringLiteral("--system"), QStringLiteral("--app"), QStringLiteral("--columns=application,name,origin,version,arch,size")},
        {QStringLiteral("remotes"), QStringLiteral("--user"), QStringLiteral("--show-disabled"), QStringLiteral("--columns=name,url")},
        {QStringLiteral("remotes"), QStringLiteral("--system"), QStringLiteral("--show-disabled"), QStringLiteral("--columns=name,url")}
    }, {}, [this, finished](const QList<QByteArray> &outputs) {
        applyFlatpakInstalled(outputs.at(0), outputs.at(1), parseFlatpakRemotes(outputs.at(2)),
                              parseFlatpakRemotes(outputs.at(3)), true);
        m_flatpakInstalledLoading = false;
        emit flatpakInstalledLoadingChanged();
        m_flatpakRefreshActive = false;
        emit flatpakRefreshStateChanged();
        finished();
    });
}

void AppHubBackend::applyFlatpakInstalled(const QByteArray &userOutput, const QByteArray &systemOutput,
                                         const QMap<QString, QUrl> &userRemotes, const QMap<QString, QUrl> &systemRemotes,
                                         bool otherSourcesOnly)
{
    m_installedFlatpaks.clear();
    m_userInstalledFlatpaks.clear();
    m_systemInstalledFlatpaks.clear();

    QList<AppModel::Item> otherApplications;
    const auto installedItems = [this, &otherApplications, &userRemotes, &systemRemotes](const QByteArray &output, bool systemWide) {
        const auto &remotes = systemWide ? systemRemotes : userRemotes;
        QList<AppModel::Item> items;
        for (const QByteArray &line : output.split(10)) {
            const QStringList fields = QString::fromLocal8Bit(line).split(QLatin1String("\t"));
            if (fields.size() < 6 || fields.first().trimmed().isEmpty())
                continue;

            const QString identifier = fields.at(0).trimmed();
            if (identifier == QLatin1String("Application") || !isSafeIdentifier(identifier))
                continue;

            m_installedFlatpaks.insert(identifier);
            if (systemWide)
                m_systemInstalledFlatpaks.insert(identifier);
            else
                m_userInstalledFlatpaks.insert(identifier);

            const QString origin = fields.value(2).trimmed();
            const QUrl url = remotes.value(origin);
            const bool flathub = isFlathubRepository(origin, url);
            auto &destination = flathub ? items : otherApplications;
            destination.append({
                fields.value(1, identifier).trimmed(),
                QStringLiteral("Installed through Flatpak"),
                fields.value(3).trimmed(),
                fields.value(4).trimmed(),
                identifier,
                QStringLiteral("Desktop Application"),
                QStringLiteral("Remove"),
                QStringLiteral("edit-delete"),
                identifier,
                QStringLiteral("Installed"),
                {},
                {},
                {},
                QStringLiteral("Installed through Flatpak"),
                systemWide ? QStringLiteral("system") : QStringLiteral("user"),
                QStringLiteral("GUI Application"),
                fields.value(5).trimmed(),
                {},
                {},
                {}
            });
        }
        return items;
    };

    const auto userApps = installedItems(userOutput, false);
    const auto systemApps = installedItems(systemOutput, true);
    m_otherFlatpakModel->setItems(sortedInstalledFlatpaks(otherApplications));
    if (otherSourcesOnly)
        return;

    m_flathubSearchLoaded = m_query.isEmpty();
    if (m_flathubSearchLoaded)
        m_flathubLoadedQuery = m_query;
    m_flathubModel->setItems(filterItems(sortedInstalledFlatpaks(userApps)));
    m_systemFlatpakModel->setItems(filterItems(sortedInstalledFlatpaks(systemApps)));
}

void AppHubBackend::applyFlatpakUpdates(const QByteArray &output, const QByteArray &userRuntimeOutput,
                                       const QByteArray &systemRuntimeOutput)
{
    QList<AppModel::Item> items;

    for (const QByteArray &line : output.split('\n')) {
        const QStringList fields = QString::fromLocal8Bit(line).split('\t');
        if (fields.size() < 4)
            continue;

        const QString identifier = fields.at(0).trimmed();
        if (!isSafeIdentifier(identifier) || !m_userInstalledFlatpaks.contains(identifier))
            continue;

        QString name = fields.value(1).trimmed();
        if (name.isEmpty())
            name = identifier;

        items.append({
            name,
            QStringLiteral("Update available"),
            fields.value(2).trimmed(),
            architecture(),
            identifier,
            QStringLiteral("Desktop Application"),
            {},
            {},
            identifier,
            QStringLiteral("Update Available"),
            {},
            {},
            {},
            QStringLiteral("An updated version is available from Flathub."),
            {},
            QStringLiteral("GUI Application"),
            fields.value(3).trimmed(),
            {},
            {},
            {},
            {}
        });
    }

    std::stable_sort(items.begin(), items.end(), [](const AppModel::Item &left, const AppModel::Item &right) {
        const int nameComparison = left.name.compare(right.name, Qt::CaseInsensitive);
        if (nameComparison != 0)
            return nameComparison < 0;
        return left.identifier.compare(right.identifier, Qt::CaseInsensitive) < 0;
    });
    m_flathubUpdatesModel->setItems(items);

    const auto parseRuntimeUpdates = [this](const QByteArray &output, bool systemWide) {
        QList<AppModel::Item> runtimeItems;
        for (const QByteArray &line : output.split(10)) {
            const QStringList fields = QString::fromLocal8Bit(line).split(QChar(9));
            if (fields.size() < 4)
                continue;

            const QString identifier = fields.at(0).trimmed();
            if (!isSafeIdentifier(identifier))
                continue;

            QString name = fields.value(1).trimmed();
            if (name.isEmpty())
                name = identifier;

            runtimeItems.append({
                name,
                QStringLiteral("Update available"),
                fields.value(2).trimmed(),
                architecture(),
                identifier,
                QStringLiteral("Runtime"),
                {},
                {},
                QStringLiteral("application-x-flatpak"),
                QStringLiteral("Update Available"),
                {},
                {},
                {},
                QStringLiteral("An updated Flatpak runtime is available from Flathub."),
                systemWide ? QStringLiteral("system") : QStringLiteral("user"),
                QStringLiteral("Flatpak Runtime"),
                fields.value(3).trimmed(),
                {},
                {},
                {},
                {}
            });
        }
        return runtimeItems;
    };

    QList<AppModel::Item> runtimeItems = parseRuntimeUpdates(userRuntimeOutput, false);
    runtimeItems.append(parseRuntimeUpdates(systemRuntimeOutput, true));
    std::stable_sort(runtimeItems.begin(), runtimeItems.end(), [](const AppModel::Item &left, const AppModel::Item &right) {
        const int nameComparison = left.name.compare(right.name, Qt::CaseInsensitive);
        if (nameComparison != 0)
            return nameComparison < 0;
        return left.identifier.compare(right.identifier, Qt::CaseInsensitive) < 0;
    });
    m_flathubRuntimeUpdatesModel->setItems(runtimeItems);
}

void AppHubBackend::refreshFlatpakAddons()
{
    QList<AppModel::Item> items;
    if (m_flatpakAddonsApplication.isEmpty() || m_flatpakAddonsOrigin.isEmpty()) {
        m_flatpakAddonsModel->setItems(items);
        return;
    }

    const QString appRef = QString::fromLocal8Bit(
        runCommand(QStringLiteral("flatpak"),
                   {QStringLiteral("info"), m_flatpakAddonsSystemWide ? QStringLiteral("--system") : QStringLiteral("--user"), QStringLiteral("--show-ref"), m_flatpakAddonsApplication}))
                               .trimmed();
    const QStringList appRefParts = appRef.split(QLatin1String("/"));
    if (appRefParts.size() != 4 || appRefParts.at(0) != QLatin1String("app")
        || appRefParts.at(1) != m_flatpakAddonsApplication || !isSafeIdentifier(appRefParts.at(2))
        || !isSafeIdentifier(appRefParts.at(3))) {
        m_flatpakAddonsModel->setItems(items);
        return;
    }

    const QString appArchitecture = appRefParts.at(2);
    const QString appBranch = appRefParts.at(3);
    const QByteArray metadata = runCommand(
        QStringLiteral("flatpak"),
        {QStringLiteral("info"), m_flatpakAddonsSystemWide ? QStringLiteral("--system") : QStringLiteral("--user"), QStringLiteral("--show-metadata"), m_flatpakAddonsApplication});
    const QList<FlatpakExtensionPoint> extensionPoints = flatpakExtensionPoints(metadata, appBranch);
    if (extensionPoints.isEmpty()) {
        m_flatpakAddonsModel->setItems(items);
        return;
    }

    QSet<QString> installedRefs;
    const QByteArray installedOutput = runCommand(
        QStringLiteral("flatpak"),
        {QStringLiteral("list"),
         m_flatpakAddonsSystemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
         QStringLiteral("--runtime"),
         QStringLiteral("--all"),
         QStringLiteral("--columns=application,arch,branch")});
    for (const QByteArray &rawLine : installedOutput.split(10)) {
        const QStringList fields = QString::fromLocal8Bit(rawLine).split(QLatin1String("\t"));
        if (fields.size() < 3)
            continue;

        const QString identifier = fields.at(0).trimmed();
        const QString refArchitecture = fields.at(1).trimmed();
        const QString branch = fields.at(2).trimmed();
        if (!isSafeIdentifier(identifier) || !isSafeIdentifier(refArchitecture) || !isSafeIdentifier(branch))
            continue;

        installedRefs.insert(QStringLiteral("runtime/%1/%2/%3").arg(identifier, refArchitecture, branch));
    }

    const QByteArray remoteOutput = runCommand(
        QStringLiteral("flatpak"),
        {QStringLiteral("remote-ls"),
         m_flatpakAddonsSystemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
         QStringLiteral("--runtime"),
         QStringLiteral("--arch=%1").arg(appArchitecture),
         QStringLiteral("--columns=application,name,description,version,branch,arch,download-size"),
         QStringLiteral("--"), m_flatpakAddonsOrigin});
    QSet<QString> seenRefs;

    for (const QByteArray &rawLine : remoteOutput.split(10)) {
        const QStringList fields = QString::fromLocal8Bit(rawLine).split(QLatin1String("\t"));
        if (fields.size() < 7)
            continue;

        const QString identifier = fields.at(0).trimmed();
        const QString branch = fields.at(4).trimmed();
        const QString refArchitecture = fields.at(5).trimmed();
        if (!isSafeIdentifier(identifier) || !isSafeIdentifier(branch) || refArchitecture != appArchitecture)
            continue;

        bool matchesExtensionPoint = false;
        for (const FlatpakExtensionPoint &point : extensionPoints) {
            if (!point.identifier.startsWith(m_flatpakAddonsApplication + QLatin1String(".")))
                continue;

            const bool identifierMatches = identifier == point.identifier
                || (point.subdirectories && identifier.startsWith(point.identifier + QLatin1String(".")));
            if (identifierMatches && point.branches.contains(branch)) {
                matchesExtensionPoint = true;
                break;
            }
        }
        if (!matchesExtensionPoint)
            continue;

        const QString ref = QStringLiteral("runtime/%1/%2/%3").arg(identifier, refArchitecture, branch);
        if (seenRefs.contains(ref))
            continue;
        seenRefs.insert(ref);

        const bool installed = installedRefs.contains(ref);
        AppModel::Item item;
        item.name = fields.at(1).trimmed();
        if (item.name.isEmpty())
            item.name = appHubDisplayName(identifier.split(QLatin1String(".")).constLast());
        item.summary = fields.at(2).trimmed();
        if (item.summary.isEmpty())
            item.summary = QStringLiteral("Optional Flatpak add-on");
        item.version = fields.at(3).trimmed();
        item.architecture = refArchitecture;
        item.identifier = ref;
        item.category = QStringLiteral("Add-on");
        item.actionText = installed ? QStringLiteral("Remove") : QStringLiteral("Install");
        item.actionIcon = installed ? QStringLiteral("edit-delete") : QStringLiteral("download");
        item.icon = m_flatpakAddonsApplication;
        item.status = installed ? QStringLiteral("Installed") : QStringLiteral("Available");
        item.description = item.summary;
        item.type = QStringLiteral("Runtime Extension");
        item.size = fields.at(6).trimmed();
        items.append(item);
    }

    std::stable_sort(items.begin(), items.end(), [](const AppModel::Item &left, const AppModel::Item &right) {
        const int nameComparison = left.name.compare(right.name, Qt::CaseInsensitive);
        if (nameComparison != 0)
            return nameComparison < 0;
        return left.identifier.compare(right.identifier, Qt::CaseInsensitive) < 0;
    });
    m_flatpakAddonsModel->setItems(items);
}

void AppHubBackend::cancelFlathubFeaturedRequests()
{
    ++m_flathubFeaturedGeneration;
    m_featuredDetailPending = 0;
    if (m_featuredCollectionReply) {
        m_featuredCollectionReply->abort();
        m_featuredCollectionReply->deleteLater();
        m_featuredCollectionReply = nullptr;
    }

    const auto detailReplies = m_featuredDetailReplies.keys();
    m_featuredDetailReplies.clear();
    for (QNetworkReply *reply : detailReplies) {
        reply->abort();
        reply->deleteLater();
    }

    const auto iconReplies = m_featuredIconReplies.keys();
    m_featuredIconReplies.clear();
    for (QNetworkReply *reply : iconReplies) {
        reply->abort();
        reply->deleteLater();
    }
}

void AppHubBackend::refreshFlathubFeatured()
{
    cancelFlathubFeaturedRequests();
    m_featuredItems.clear();
    m_flathubFeaturedModel->setItems({});

    const QString date = QDate::currentDate().toString(Qt::ISODate);
    QNetworkRequest request(QUrl(QStringLiteral("https://flathub.org/api/v2/app-picks/apps-of-the-week/%1").arg(date)));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
    const quint64 generation = m_flathubFeaturedGeneration;
    getWithRetry(m_network, this, request, 0,
                 [this, generation] { return generation == m_flathubFeaturedGeneration; },
                 [this](const QByteArray &response, bool valid) {
                     if (valid && response.size() <= MaxFeaturedResponseBytes)
                         parseFlathubFeaturedCollection(response);
                 });
}

void AppHubBackend::parseFlathubFeaturedCollection(const QByteArray &output)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    const QJsonArray apps = document.object().value(QStringLiteral("apps")).toArray();
    for (const QJsonValue &value : apps) {
        if (m_featuredItems.size() >= MaxFeaturedItems)
            break;
        if (!value.isObject())
            continue;

        const QString identifier = value.toObject().value(QStringLiteral("app_id")).toString().trimmed();
        if (!isSafeIdentifier(identifier))
            continue;

        AppModel::Item item;
        item.name = identifier;
        item.identifier = identifier;
        item.actionText = m_installedFlatpaks.contains(identifier) ? QStringLiteral("Remove") : QStringLiteral("Install");
        item.actionIcon = m_installedFlatpaks.contains(identifier) ? QStringLiteral("edit-delete") : QStringLiteral("list-add");
        item.icon = QStringLiteral("application-x-flatpak");
        item.status = m_installedFlatpaks.contains(identifier) ? QStringLiteral("Installed") : QStringLiteral("Available");
        m_featuredItems.append(item);
    }

    const quint64 generation = m_flathubFeaturedGeneration;
    m_featuredDetailPending = 0;
    for (int index = 0; index < m_featuredItems.size(); ++index) {
        const QString encodedIdentifier = QString::fromUtf8(QUrl::toPercentEncoding(m_featuredItems.at(index).identifier));
        QNetworkRequest request(QUrl(QStringLiteral("https://flathub.org/api/v2/appstream/%1").arg(encodedIdentifier)));
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
        ++m_featuredDetailPending;
        getWithRetry(m_network, this, request, 0,
                     [this, generation] { return generation == m_flathubFeaturedGeneration; },
                     [this, index, generation](const QByteArray &response, bool valid) {
                         if (valid && response.size() <= MaxFeaturedResponseBytes)
                             parseFlathubFeaturedAppstream(response, index);
                         if (generation != m_flathubFeaturedGeneration)
                             return;
                         if (--m_featuredDetailPending == 0)
                             finalizeFlathubFeatured();
                     });
    }
    if (m_featuredDetailPending == 0)
        finalizeFlathubFeatured();
}

void AppHubBackend::parseFlathubFeaturedAppstream(const QByteArray &output, int index)
{
    if (index < 0 || index >= m_featuredItems.size())
        return;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    const QJsonObject object = document.object();
    AppModel::Item &item = m_featuredItems[index];
    item.name = object.value(QStringLiteral("name")).toString(item.identifier).trimmed();
    item.summary = object.value(QStringLiteral("summary")).toString().trimmed();
    item.description = object.value(QStringLiteral("description")).toString().trimmed();
    item.type = object.value(QStringLiteral("type")).toString().trimmed();
    item.iconUrl = object.value(QStringLiteral("icon")).toString().trimmed();

    const QJsonArray categories = object.value(QStringLiteral("categories")).toArray();
    for (const QJsonValue &category : categories) {
        const QString value = category.toString().trimmed();
        if (!value.isEmpty()) {
            item.category = displayCategory(value);
            break;
        }
    }
    if (item.category.isEmpty())
        item.category = QStringLiteral("Application");

    QString screenshotUrl;
    QString screenshotCaption;
    qint64 largestArea = -1;
    const QJsonArray screenshots = object.value(QStringLiteral("screenshots")).toArray();
    for (const QJsonValue &screenshotValue : screenshots) {
        if (!screenshotValue.isObject())
            continue;

        const QJsonObject screenshot = screenshotValue.toObject();
        const QString caption = screenshot.value(QStringLiteral("caption")).toString().trimmed();
        const QJsonArray sizes = screenshot.value(QStringLiteral("sizes")).toArray();
        for (const QJsonValue &sizeValue : sizes) {
            if (!sizeValue.isObject())
                continue;

            const QJsonObject size = sizeValue.toObject();
            const QString source = size.value(QStringLiteral("src")).toString().trimmed();
            const qint64 width = size.value(QStringLiteral("width")).toString().toLongLong();
            const qint64 height = size.value(QStringLiteral("height")).toString().toLongLong();
            const qint64 area = width > 0 && height > 0 ? width * height : 0;
            if (!source.isEmpty() && area > largestArea) {
                screenshotUrl = source;
                screenshotCaption = caption;
                largestArea = area;
            }
        }
    }

    if (screenshotUrl.isEmpty())
        return;

    item.screenshot = screenshotUrl;
    item.screenshotCaption = screenshotCaption;
}

QString AppHubBackend::featuredIconAccent(const QImage &image)
{
    const QColor accent = accentFromArtwork(image);
    return accent.isValid() ? accent.name(QColor::HexRgb) : QString();
}

void AppHubBackend::finalizeFlathubFeatured()
{
    QList<AppModel::Item> readyItems;
    for (const AppModel::Item &item : m_featuredItems) {
        if (!item.iconUrl.isEmpty() && !item.screenshot.isEmpty())
            readyItems.append(item);
    }

    m_featuredItems = readyItems;
    m_flathubFeaturedModel->setItems(m_featuredItems);

    const quint64 generation = m_flathubFeaturedGeneration;
    for (int index = 0; index < m_featuredItems.size(); ++index) {
        QNetworkRequest iconRequest(QUrl(m_featuredItems.at(index).iconUrl));
        iconRequest.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
        getWithRetry(m_network, this, iconRequest, 0,
                     [this, generation] { return generation == m_flathubFeaturedGeneration; },
                     [this, index](const QByteArray &response, bool valid) {
                         if (!valid || response.size() > MaxFeaturedIconBytes || index < 0 || index >= m_featuredItems.size())
                             return;

                         const QImage image = QImage::fromData(response);
                         if (image.isNull())
                             return;

                         const QColor accentColor = accentFromArtwork(image);
                         if (accentColor.isValid()) {
                             m_featuredItems[index].accentColor = accentColor.name(QColor::HexRgb);
                             m_flathubFeaturedModel->setItems(m_featuredItems);
                         }
                     });
    }
}

void AppHubBackend::cancelFlathubSearchRequests()
{
    ++m_flathubSearchGeneration;
    const auto replies = m_flathubSearchDetailReplies.keys();
    m_flathubSearchDetailReplies.clear();
    for (QNetworkReply *reply : replies) {
        reply->abort();
        reply->deleteLater();
    }
}

void AppHubBackend::requestFlathubSearchDetails()
{
    const QList<AppModel::Item> items = m_flathubModel->items();
    const int requestCount = static_cast<int>(items.size());
    const quint64 generation = m_flathubSearchGeneration;
    for (int index = 0; index < requestCount; ++index) {
        const QString identifier = items.at(index).identifier;
        if (!isSafeIdentifier(identifier))
            continue;

        const QString encodedIdentifier = QString::fromUtf8(QUrl::toPercentEncoding(identifier));
        QNetworkRequest request(QUrl(QStringLiteral("https://flathub.org/api/v2/appstream/%1").arg(encodedIdentifier)));
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
        getWithRetry(m_network, this, request, 0,
                     [this, generation] { return generation == m_flathubSearchGeneration; },
                     [this, identifier](const QByteArray &response, bool valid) {
                         if (valid && response.size() <= MaxFeaturedResponseBytes)
                             parseFlathubSearchAppstream(response, identifier);
                     },
                     [this, identifier](QNetworkReply *reply, bool active) {
                         if (active)
                             m_flathubSearchDetailReplies.insert(reply, identifier);
                         else
                             m_flathubSearchDetailReplies.remove(reply);
                     });
    }
}

void AppHubBackend::parseFlathubSearchAppstream(const QByteArray &output, const QString &identifier)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    const QList<AppModel::Item> items = m_flathubModel->items();
    for (const AppModel::Item &item : items) {
        if (item.identifier != identifier)
            continue;

        AppModel::Item updatedItem = item;
        populateFlathubAppstreamItem(document.object(), updatedItem);
        m_flathubModel->updateItem(identifier, updatedItem);
        return;
    }
}

void AppHubBackend::setFlathubCollectionLoading(bool loading)
{
    if (m_flathubCollectionLoading == loading)
        return;

    m_flathubCollectionLoading = loading;
    emit flathubCollectionLoadingChanged();
}

void AppHubBackend::cancelFlathubCollectionRequest()
{
    ++m_flathubCollectionGeneration;
    if (m_flathubCollectionReply) {
        m_flathubCollectionReply->abort();
        m_flathubCollectionReply->deleteLater();
        m_flathubCollectionReply = nullptr;
    }
    setFlathubCollectionLoading(false);
}

void AppHubBackend::refreshFlathubCollection()
{
    cancelFlathubCollectionRequest();
    m_flathubCollectionCache.remove(m_flathubCollection);
    m_flathubCollectionNextPage.remove(m_flathubCollection);
    m_flathubCollectionTotalPages.remove(m_flathubCollection);
    m_flathubCollectionModel->setItems({});
    emit flathubCollectionHasMoreChanged();
    requestFlathubCollectionPage(1);
}

void AppHubBackend::requestFlathubCollectionPage(int page)
{
    if (m_flathubCollectionReply || page < 1)
        return;

    const int requestedCollection = m_flathubCollection;
    const QString slug = flathubCollectionSlug(requestedCollection);
    QNetworkRequest request(QUrl(QStringLiteral("https://flathub.org/api/v2/collection/%1?page=%2&per_page=%3")
                                     .arg(slug)
                                     .arg(page)
                                     .arg(FlathubCollectionPageSize)));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
    const quint64 generation = m_flathubCollectionGeneration;
    setFlathubCollectionLoading(true);
    getWithRetry(m_network, this, request, 0,
                 [this, generation, requestedCollection] {
                     return generation == m_flathubCollectionGeneration && requestedCollection == m_flathubCollection;
                 },
                 [this, requestedCollection, page](const QByteArray &response, bool valid) {
                     setFlathubCollectionLoading(false);
                     if (valid && response.size() <= MaxFeaturedResponseBytes)
                         parseFlathubCollection(response, requestedCollection, page);
                 });
}

void AppHubBackend::parseFlathubCollection(const QByteArray &output, int collection, int page)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    const QJsonObject root = document.object();
    const QList<AppModel::Item> items = appendFlathubHits(page == 1 ? QList<AppModel::Item>() : m_flathubCollectionCache.value(collection),
                                                         root.value(QStringLiteral("hits")).toArray());

    m_flathubCollectionCache.insert(collection, items);
    m_flathubCollectionNextPage.insert(collection, page + 1);
    m_flathubCollectionTotalPages.insert(collection, root.value(QStringLiteral("totalPages")).toInt(page));

    if (collection == m_flathubCollection) {
        m_flathubCollectionModel->setItems(items);
        emit flathubCollectionHasMoreChanged();
    }
}

void AppHubBackend::cancelFlathubCategoryRequests()
{
    ++m_flathubCategoryGeneration;
    const auto replies = m_flathubCategoryReplies;
    const bool hadRequests = !replies.isEmpty() || !m_flathubCategoryRequests.isEmpty();
    m_flathubCategoryReplies.clear();
    m_flathubCategoryRequests.clear();
    for (auto iterator = replies.cbegin(); iterator != replies.cend(); ++iterator) {
        iterator.value()->abort();
        iterator.value()->deleteLater();
    }
    if (hadRequests) {
        ++m_flathubCategoryRevision;
        emit flathubCategoryRevisionChanged();
    }
}

void AppHubBackend::refreshFlathubCategories()
{
    cancelFlathubCategoryRequests();
    m_flathubCategoryNextPage.clear();
    m_flathubCategoryTotalPages.clear();

    for (auto iterator = m_flathubCategoryModels.cbegin(); iterator != m_flathubCategoryModels.cend(); ++iterator) {
        iterator.value()->setItems({});
        requestFlathubCategoryPage(iterator.key(), 1);
    }
}

void AppHubBackend::requestFlathubCategoryPage(const QString &category, int page)
{
    if (!m_flathubCategoryModels.contains(category) || m_flathubCategoryRequests.contains(category) || page < 1)
        return;

    const QString endpoint = flathubCategoryEndpoint(category);
    QNetworkRequest request(QUrl(QStringLiteral("https://flathub.org/api/v2/collection/%1&page=%2&per_page=%3")
                                     .arg(endpoint)
                                     .arg(page)
                                     .arg(FlathubCollectionPageSize)));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
    const quint64 generation = m_flathubCategoryGeneration;
    m_flathubCategoryRequests.insert(category);
    ++m_flathubCategoryRevision;
    emit flathubCategoryRevisionChanged();
    getWithRetry(m_network, this, request, 0,
                 [this, generation, category] {
                     return generation == m_flathubCategoryGeneration && m_flathubCategoryRequests.contains(category);
                 },
                 [this, category, page](const QByteArray &response, bool valid) {
                     m_flathubCategoryRequests.remove(category);
                     if (valid && response.size() <= MaxFeaturedResponseBytes)
                         parseFlathubCategory(response, category, page);
                     ++m_flathubCategoryRevision;
                     emit flathubCategoryRevisionChanged();
                 });
}

void AppHubBackend::parseFlathubCategory(const QByteArray &output, const QString &category, int page)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    AppModel *model = m_flathubCategoryModels.value(category, nullptr);
    if (!model)
        return;

    const QJsonObject root = document.object();
    model->setItems(appendFlathubHits(page == 1 ? QList<AppModel::Item>() : model->items(),
                                     root.value(QStringLiteral("hits")).toArray()));
    m_flathubCategoryNextPage.insert(category, page + 1);
    m_flathubCategoryTotalPages.insert(category, root.value(QStringLiteral("totalPages")).toInt(page));
}

void AppHubBackend::cancelFlathubBrowseRequests(bool cancelFeatured)
{
    ++m_flathubBrowseGeneration;
    if (m_flathubBrowseReply) {
        m_flathubBrowseReply->abort();
        m_flathubBrowseReply->deleteLater();
        m_flathubBrowseReply = nullptr;
    }
    if (cancelFeatured && m_flathubBrowseFeaturedReply) {
        m_flathubBrowseFeaturedReply->abort();
        m_flathubBrowseFeaturedReply->deleteLater();
        m_flathubBrowseFeaturedReply = nullptr;
    }
    if (m_flathubBrowseLoading) {
        m_flathubBrowseLoading = false;
        emit flathubBrowseStateChanged();
    }
}

void AppHubBackend::requestFlathubBrowseCategoryPage(int page)
{
    if (m_flathubBrowseCategory.isEmpty() || m_flathubBrowseReply || page < 1)
        return;

    const QString endpoint = flathubBrowseEndpoint(m_flathubBrowseCategory, m_flathubBrowseSubcategory);
    QNetworkRequest request(QUrl(QStringLiteral("https://flathub.org/api/v2/collection/%1&page=%2&per_page=%3")
                                     .arg(endpoint)
                                     .arg(page)
                                     .arg(FlathubCollectionPageSize)));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
    const quint64 generation = m_flathubBrowseGeneration;
    m_flathubBrowseLoading = true;
    emit flathubBrowseStateChanged();
    getWithRetry(m_network, this, request, 0,
                 [this, generation] { return generation == m_flathubBrowseGeneration; },
                 [this, page](const QByteArray &response, bool valid) {
                     const bool accepted = valid && response.size() <= MaxFeaturedResponseBytes;
                     if (accepted)
                         parseFlathubBrowseCategory(response, page);

                     if (accepted && !m_flathubBrowseSubcategory.isEmpty() && flathubBrowseHasMore()) {
                         requestFlathubBrowseCategoryPage(m_flathubBrowseNextPage);
                         return;
                     }

                     m_flathubBrowseLoading = false;
                     emit flathubBrowseStateChanged();
                 });
}

void AppHubBackend::parseFlathubBrowseCategory(const QByteArray &output, int page)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    const QJsonObject root = document.object();
    const QList<AppModel::Item> items = appendFlathubHits(
        page == 1 ? QList<AppModel::Item>() : m_flathubBrowseModel->items(),
        root.value(QStringLiteral("hits")).toArray());
    m_flathubBrowseModel->setItems(items);
    m_flathubBrowseNextPage = page + 1;
    m_flathubBrowseTotalPages = root.value(QStringLiteral("totalPages")).toInt(page);
    const QString cacheKey = flathubBrowseCacheKey(m_flathubBrowseCategory, m_flathubBrowseSubcategory);
    m_flathubBrowseCache.insert(cacheKey, items);
    m_flathubBrowseNextPageCache.insert(cacheKey, m_flathubBrowseNextPage);
    m_flathubBrowseTotalPagesCache.insert(cacheKey, m_flathubBrowseTotalPages);

    if (page == 1 && m_flathubBrowseSubcategory.isEmpty() && !items.isEmpty()
        && !m_flathubBrowseFeaturedCache.contains(m_flathubBrowseCategory))
        requestFlathubBrowseFeatured(items.first());
}

void AppHubBackend::requestFlathubBrowseFeatured(const AppModel::Item &item)
{
    m_flathubBrowseFeaturedItem = item;
    m_flathubBrowseFeaturedCategory = m_flathubBrowseCategory;
    const QString encodedIdentifier = QString::fromUtf8(QUrl::toPercentEncoding(item.identifier));
    QNetworkRequest request(QUrl(QStringLiteral("https://flathub.org/api/v2/appstream/%1").arg(encodedIdentifier)));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AppFinder"));
    const quint64 generation = m_flathubBrowseGeneration;
    getWithRetry(m_network, this, request, 0,
                 [this, generation] { return generation == m_flathubBrowseGeneration; },
                 [this](const QByteArray &response, bool valid) {
                     if (valid && response.size() <= MaxFeaturedResponseBytes)
                         parseFlathubBrowseFeatured(response);
                 });
}

void AppHubBackend::parseFlathubBrowseFeatured(const QByteArray &output)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    const QJsonObject object = document.object();
    AppModel::Item item = m_flathubBrowseFeaturedItem;
    const QString identifier = item.identifier;
    if (!isSafeIdentifier(identifier))
        return;
    item.name = object.value(QStringLiteral("name")).toString(identifier).trimmed();
    item.summary = object.value(QStringLiteral("summary")).toString().trimmed();
    item.description = object.value(QStringLiteral("description")).toString().trimmed();
    item.type = object.value(QStringLiteral("type")).toString().trimmed();
    item.icon = QStringLiteral("application-x-flatpak");
    item.iconUrl = object.value(QStringLiteral("icon")).toString().trimmed();
    item.category = displayCategory(m_flathubBrowseCategory);
    item.actionText = m_installedFlatpaks.contains(identifier) ? QStringLiteral("Remove") : QStringLiteral("Install");
    item.actionIcon = m_installedFlatpaks.contains(identifier) ? QStringLiteral("edit-delete") : QStringLiteral("list-add");
    item.status = m_installedFlatpaks.contains(identifier) ? QStringLiteral("Installed") : QStringLiteral("Available");

    qint64 largestArea = -1;
    const QJsonArray screenshots = object.value(QStringLiteral("screenshots")).toArray();
    for (const QJsonValue &screenshotValue : screenshots) {
        if (!screenshotValue.isObject())
            continue;

        const QJsonObject screenshot = screenshotValue.toObject();
        const QString caption = screenshot.value(QStringLiteral("caption")).toString().trimmed();
        const QJsonArray sizes = screenshot.value(QStringLiteral("sizes")).toArray();
        for (const QJsonValue &sizeValue : sizes) {
            if (!sizeValue.isObject())
                continue;

            const QJsonObject size = sizeValue.toObject();
            const QString source = size.value(QStringLiteral("src")).toString().trimmed();
            const qint64 width = size.value(QStringLiteral("width")).toVariant().toLongLong();
            const qint64 height = size.value(QStringLiteral("height")).toVariant().toLongLong();
            const qint64 area = width > 0 && height > 0 ? width * height : 0;
            if (!source.isEmpty() && area > largestArea) {
                item.screenshot = source;
                item.screenshotCaption = caption;
                largestArea = area;
            }
        }
    }

    m_flathubBrowseFeaturedCache.insert(m_flathubBrowseFeaturedCategory, item);
    if (m_flathubBrowseFeaturedCategory == m_flathubBrowseCategory)
        m_flathubBrowseFeaturedModel->setItems({item});
}

void AppHubBackend::refreshAppHubCatalog()
{
    if (m_operation == Operation::AppHubRemove || m_operation == Operation::AppHubRestore || m_appHubRefreshActive)
        return;
    applyAppHubCatalog(loadAppHubItems());
}

void AppHubBackend::finishInstalledAppBoxOperation(Operation operation, const QString &identifier)
{
    m_appHubRefreshActive = true;
    const QString repositoryPath = appHubRepositoryPath();
    const QString installPath = appHubInstallDirectory();
    const QString appArchitecture = architecture();
    auto items = std::make_shared<QList<AppModel::Item>>();
    auto *thread = QThread::create([repositoryPath, installPath, appArchitecture, items] {
        *items = loadAppHubItems(repositoryPath, installPath, appArchitecture);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, operation, identifier, items] {
        emitAppHubOperationResult(operation, identifier, true);
        const auto complete = [this, items] {
            applyAppHubCatalog(*items);
            m_appHubRefreshActive = false;
            m_operation = Operation::None;
            emit operationStateChanged();
            clearFlatpakUpdateState();
            setBusy(false);
            setStatusMessage(QStringLiteral("NX AppHub operation completed."));
        };
        if (operation == Operation::AppHubRemove)
            QTimer::singleShot(qMax(0, m_appHubRemovalDuration), this, complete);
        else
            complete();
    });
    thread->start();
}

void AppHubBackend::applyAppHubCatalog(const QList<AppModel::Item> &items)
{
    m_allAppHubItems = items;

    QList<AppModel::Item> featuredItems = m_allAppHubItems;
    for (qsizetype index = featuredItems.size() - 1; index > 0; --index) {
        const qsizetype randomIndex = QRandomGenerator::global()->bounded(static_cast<int>(index + 1));
        featuredItems.swapItemsAt(index, randomIndex);
    }
    if (featuredItems.size() > MaxFeaturedItems)
        featuredItems.resize(MaxFeaturedItems);
    m_appHubFeaturedModel->setItems(featuredItems);
    refreshAppHubCategories();
    m_appHubModel->setItems(filterAppHubItems(m_allAppHubItems));
}

void AppHubBackend::refreshDistrobox()
{
    if (m_distroboxRefreshActive)
        return;

    m_distroboxRefreshActive = true;
    emit distroboxLoadingChanged();
    const QString engine = containerEngine();
    const auto loadDetails = [this, engine](QList<AppModel::Item> items) {
        QList<QStringList> commands;
        if (!items.isEmpty() && !engine.isEmpty()) {
            QStringList inspectArguments {QStringLiteral("container"), QStringLiteral("inspect"), QStringLiteral("--size")};
            for (const AppModel::Item &item : items)
                inspectArguments.append(item.identifier);
            commands.append(inspectArguments);
            commands.append(QStringList {QStringLiteral("info"), QStringLiteral("--format"), QStringLiteral("json")});
        }
        if (!engine.isEmpty()) {
            commands.append(QStringList {QStringLiteral("image"), QStringLiteral("list"), QStringLiteral("--no-trunc"),
                             QStringLiteral("--format"), QStringLiteral("{{.ID}}|{{.Repository}}|{{.Tag}}|{{.Size}}|{{.CreatedAt}}")});
        }
        runRefreshCommands(engine, commands, {}, [this, items](const QList<QByteArray> &outputs) mutable {
            if (!items.isEmpty() && outputs.size() >= 3)
                enrichDistroboxItems(items, outputs.at(0), outputs.at(1));
            m_allDistroboxImageItems = outputs.isEmpty() ? QList<AppModel::Item>()
                : loadDistroboxImageItems(outputs.last(), QStringLiteral("Rootless"));
            m_allDistroboxItems = items;
            mergeDistroboxItems();
            m_distroboxRefreshActive = false;
            emit distroboxLoadingChanged();
            if (m_currentSection == Flathub && !m_query.isEmpty() && !m_flatpakRefreshActive)
                search(m_query);
        });
    };
    runRefreshCommands(QStringLiteral("distrobox"), {{QStringLiteral("list"), QStringLiteral("--no-color")}}, {},
                       [this, engine, loadDetails](const QList<QByteArray> &outputs) {
        const auto items = loadDistroboxItems(outputs.first());
        if (!items.isEmpty() || engine.isEmpty()) {
            loadDetails(items);
            return;
        }
        runRefreshCommands(engine, {{QStringLiteral("container"), QStringLiteral("list"), QStringLiteral("--all"),
                                    QStringLiteral("--no-trunc"), QStringLiteral("--format"),
                                    QStringLiteral("{{.ID}}|{{.Image}}|{{.Names}}|{{.Status}}|{{.Labels}}|{{.Mounts}}")}}, {},
                           [this, loadDetails](const QList<QByteArray> &outputs) {
            loadDetails(loadDistroboxItems(outputs.first()));
        });
    });
}

void AppHubBackend::mergeDistroboxItems()
{
    QSet<QString> identifiers;
    for (const AppModel::Item &item : m_allDistroboxItems)
        identifiers.insert(item.identifier);

    for (const AppModel::Item &item : m_rootfulDistroboxItems) {
        if (!identifiers.contains(item.identifier))
            m_allDistroboxItems.append(item);
    }

    m_distroboxModel->setItems(filterItems(m_allDistroboxItems));
    mergeDistroboxImageItems();
}

void AppHubBackend::mergeDistroboxImageItems()
{
    QList<AppModel::Item> items = m_allDistroboxImageItems;
    QSet<QString> identifiers;
    for (const AppModel::Item &item : std::as_const(items))
        identifiers.insert(item.containerMode + QLatin1Char(':') + item.identifier);

    for (const AppModel::Item &item : m_rootfulDistroboxImageItems) {
        const QString key = item.containerMode + QLatin1Char(':') + item.identifier;
        if (!identifiers.contains(key)) {
            identifiers.insert(key);
            items.append(item);
        }
    }

    std::stable_sort(items.begin(), items.end(), [](const AppModel::Item &left, const AppModel::Item &right) {
        const int modeComparison = left.containerMode.compare(right.containerMode, Qt::CaseInsensitive);
        if (modeComparison != 0)
            return modeComparison < 0;
        return left.name.compare(right.name, Qt::CaseInsensitive) < 0;
    });
    m_distroboxImagesModel->setItems(items);
}

void AppHubBackend::loadRootfulDistroboxes()
{
    if (m_process->state() != QProcess::NotRunning) {
        setStatusMessage(QStringLiteral("Another operation is still running."));
        return;
    }

    const QString pkexec = findExecutable(QStringLiteral("pkexec"));
    if (pkexec.isEmpty()) {
        setStatusMessage(QStringLiteral("PolicyKit is not installed."));
        return;
    }

    const QString helper = distroboxHelper();
    if (helper.isEmpty()) {
        setStatusMessage(QStringLiteral("The rootful container helper is not installed."));
        return;
    }

    if (!startOperation(pkexec,
                        {helper, QStringLiteral("list-rootful")},
                        Operation::DistroboxRootfulList))
        return;

    setStatusMessage(QStringLiteral("Loading rootful containers…"));
}

bool AppHubBackend::applyRootfulDistroboxSnapshot(const QByteArray &output, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(output, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error)
            *error = QStringLiteral("The rootful container helper returned invalid data.");
        return false;
    }

    const QJsonObject snapshot = document.object();
    const QString helperError = snapshot.value(QStringLiteral("error")).toString().trimmed();
    if (!helperError.isEmpty()) {
        if (error)
            *error = helperError;
        return false;
    }

    QList<AppModel::Item> items = loadDistroboxItems(snapshot.value(QStringLiteral("list")).toString().toUtf8());
    enrichDistroboxItems(items,
                         snapshot.value(QStringLiteral("inspect")).toString().toUtf8(),
                         snapshot.value(QStringLiteral("info")).toString().toUtf8());
    const QJsonObject launcherIcons = snapshot.value(QStringLiteral("launcherIcons")).toObject();
    for (AppModel::Item &item : items) {
        const QJsonObject launcherIcon = launcherIcons.value(item.identifier).toObject();
        const QString iconName = launcherIcon.value(QStringLiteral("name")).toString().trimmed();
        const QString iconUrl = launcherIcon.value(QStringLiteral("url")).toString().trimmed();
        if (!iconUrl.isEmpty()) {
            item.icon = QStringLiteral("utilities-terminal");
            item.iconUrl = iconUrl;
        } else if (!iconName.isEmpty()) {
            item.icon = iconName;
            item.iconUrl.clear();
        }
    }
    for (AppModel::Item &item : items)
        item.containerMode = QStringLiteral("Rootful");

    m_rootfulDistroboxImageItems = loadDistroboxImageItems(snapshot.value(QStringLiteral("images")).toString().toUtf8(),
                                                           QStringLiteral("Rootful"));
    m_rootfulDistroboxItems = items;
    if (!m_rootfulDistroboxesLoaded) {
        m_rootfulDistroboxesLoaded = true;
        emit rootfulDistroboxesLoadedChanged();
    }
    mergeDistroboxItems();
    return true;
}

void AppHubBackend::parseFlatpakSearch(const QByteArray &output)
{
    QList<AppModel::Item> items;
    for (const QByteArray &line : output.split('\n')) {
        const QStringList fields = QString::fromLocal8Bit(line).split('\t');
        if (fields.size() < 5 || fields.first().trimmed().isEmpty())
            continue;

        const QString identifier = fields.at(0).trimmed();
        if (identifier == QLatin1String("Application") || !isSafeIdentifier(identifier) || !isFlathubRemote(fields.value(4)))
            continue;

        const bool installed = m_installedFlatpaks.contains(identifier);
        items.append({
            fields.value(1, identifier).trimmed(),
            fields.value(2).trimmed(),
            fields.value(3).trimmed(),
            architecture(),
            identifier,
            QStringLiteral("Flathub Application"),
            installed ? QStringLiteral("Remove") : QStringLiteral("Install"),
            installed ? QStringLiteral("edit-delete") : QStringLiteral("list-add"),
            QStringLiteral("application-x-flatpak"),
            installed ? QStringLiteral("Installed") : QStringLiteral("Available"),
            {},
            {},
            {},
            fields.value(2).trimmed(),
            {},
            QStringLiteral("GUI Application"),
            QString(),
            {},
            {},
            {}
        });
    }

    cancelFlathubSearchRequests();
    m_flathubModel->setItems(items);
    requestFlathubSearchDetails();
}

QList<AppModel::Item> AppHubBackend::sortedInstalledFlatpaks(const QList<AppModel::Item> &items) const
{
    QList<AppModel::Item> sorted = items;
    const auto nameLessThan = [](const AppModel::Item &left, const AppModel::Item &right) {
        const int nameComparison = left.name.compare(right.name, Qt::CaseInsensitive);
        if (nameComparison != 0)
            return nameComparison < 0;
        return left.identifier.compare(right.identifier, Qt::CaseInsensitive) < 0;
    };

    std::stable_sort(sorted.begin(), sorted.end(), [this, nameLessThan](const AppModel::Item &left, const AppModel::Item &right) {
        if (m_flatpakSortMode == QLatin1String("size")) {
            const double leftSize = flatpakSizeBytes(left.size);
            const double rightSize = flatpakSizeBytes(right.size);
            if (leftSize != rightSize)
                return leftSize > rightSize;
        }
        return nameLessThan(left, right);
    });
    return sorted;
}

QList<AppModel::Item> AppHubBackend::filterItems(const QList<AppModel::Item> &items) const
{
    if (m_query.isEmpty())
        return items;

    QList<AppModel::Item> filtered;
    for (const auto &item : items) {
        if (matches(item))
            filtered.append(item);
    }
    return filtered;
}

QList<AppModel::Item> AppHubBackend::filterAppHubItems(const QList<AppModel::Item> &items) const
{
    QList<AppModel::Item> filtered;
    for (const AppModel::Item &item : items) {
        if (!m_query.isEmpty() && !matches(item))
            continue;
        if (m_appHubInstalledOnly && item.status != QLatin1String("Active"))
            continue;
        if (!m_query.isEmpty() || m_appHubInstalledOnly || m_appHubCategory.isEmpty() || normalizedAppHubCategory(item) == m_appHubCategory)
            filtered.append(item);
    }
    return filtered;
}

QString AppHubBackend::normalizedAppHubCategory(const AppModel::Item &item) const
{
    QString category = item.category.section(QChar(u'.'), -1).trimmed();
    if (category.compare(QLatin1String("Utility"), Qt::CaseInsensitive) == 0)
        category = QStringLiteral("Utilities");
    return category;
}

void AppHubBackend::refreshAppHubCategories()
{
    const QStringList categoryOrder = {
        QStringLiteral("Development"),
        QStringLiteral("Graphics"),
        QStringLiteral("Internet"),
        QStringLiteral("Games"),
        QStringLiteral("Multimedia"),
        QStringLiteral("Office"),
        QStringLiteral("System"),
        QStringLiteral("Utilities"),
    };

    QSet<QString> availableCategories;
    for (const AppModel::Item &item : std::as_const(m_allAppHubItems)) {
        const QString category = normalizedAppHubCategory(item);
        if (!category.isEmpty())
            availableCategories.insert(category);
    }

    QStringList categories;
    for (const QString &category : categoryOrder) {
        if (availableCategories.remove(category))
            categories.append(category);
    }

    QStringList additionalCategories = availableCategories.values();
    additionalCategories.sort(Qt::CaseInsensitive);
    categories.append(additionalCategories);

    if (categories != m_appHubCategories) {
        m_appHubCategories = categories;
        emit appHubCategoriesChanged();
    }

    if (!m_appHubCategories.contains(m_appHubCategory)) {
        m_appHubCategory = m_appHubCategories.value(0);
        emit appHubCategoryChanged();
    }
}

QList<AppModel::Item> AppHubBackend::loadAppHubItems() const
{
    return loadAppHubItems(appHubRepositoryPath(), appHubInstallDirectory(), architecture());
}

QList<AppModel::Item> AppHubBackend::loadAppHubItems(const QString &repositoryPath, const QString &installPath,
                                                 const QString &appArchitecture)
{
    const QString appsPath = QDir(repositoryPath).filePath(QStringLiteral("apps"));
    const QString architecturePath = QDir(appsPath).filePath(appArchitecture);
    const QFileInfo repositoryInfo(repositoryPath);
    const QFileInfo appsInfo(appsPath);
    const QFileInfo architectureInfo(architecturePath);
    if (!repositoryInfo.isDir() || repositoryInfo.isSymbolicLink()
        || !appsInfo.isDir() || appsInfo.isSymbolicLink()
        || !architectureInfo.isDir() || architectureInfo.isSymbolicLink())
        return {};

    const QDir architectureDirectory(architecturePath);

    QList<AppModel::Item> items;
    const QStringList applications = architectureDirectory.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &application : applications) {
        if (items.size() >= MaxCatalogItems)
            break;
        if (!isSafeIdentifier(application))
            continue;

        const QFileInfo applicationInfo(architectureDirectory.filePath(application));
        if (!applicationInfo.isDir() || applicationInfo.isSymbolicLink())
            continue;

        const QDir applicationDirectory(applicationInfo.filePath());
        const QByteArray yamlData = readBoundedFile(applicationDirectory.filePath(QStringLiteral("app.yml")), MaxMetadataBytes);
        if (yamlData.isEmpty())
            continue;

        const QString yaml = QString::fromUtf8(yamlData);
        const QString yamlName = appHubValue(yaml, QStringLiteral("name"));
        const QString name = appHubDisplayName(yamlName.isEmpty() ? application : yamlName.simplified());

        QString markdown;
        QStringList screenshots;
        const QFileInfo metadataDirectoryInfo(applicationDirectory.filePath(QStringLiteral("metadata")));
        if (metadataDirectoryInfo.isDir() && !metadataDirectoryInfo.isSymbolicLink()) {
            const QByteArray metadataData = readBoundedFile(applicationDirectory.filePath(QStringLiteral("metadata/app_description.md")), MaxMetadataBytes);
            if (!metadataData.isEmpty())
                markdown = QString::fromUtf8(metadataData);

            const QFileInfo screenshotsDirectoryInfo(applicationDirectory.filePath(QStringLiteral("metadata/screenshots")));
            if (screenshotsDirectoryInfo.isDir() && !screenshotsDirectoryInfo.isSymbolicLink()) {
                const QDir screenshotsDirectory(screenshotsDirectoryInfo.filePath());
                const QStringList screenshotFiles = screenshotsDirectory.entryList(
                    {QStringLiteral("*.png"), QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"), QStringLiteral("*.webp")},
                    QDir::Files | QDir::NoSymLinks,
                    QDir::Name);
                for (const QString &screenshotFile : screenshotFiles)
                    screenshots.append(QUrl::fromLocalFile(screenshotsDirectory.filePath(screenshotFile)).toString());
            }
        }

        const QString category = markdownSection(markdown, QStringLiteral("Category"));
        const QString integration = integrationType(yaml);
        const QString runtime = appHubValue(yaml, QStringLiteral("runtime"));
        const QRegularExpression distroExpression(QStringLiteral("^\\s*-?\\s*distro\\s*:\\s*(.+)$"), QRegularExpression::MultilineOption);
        const QString distro = cleanValue(distroExpression.match(yaml).captured(1));
        const QString summary = markdownSection(markdown, QStringLiteral("Summary"));
        const QString description = markdownSection(markdown, QStringLiteral("Description"));
        const QString homepage = markdownSection(markdown, QStringLiteral("Homepage"));
        const QString license = markdownSection(markdown, QStringLiteral("License"));
        const QString version = appHubValue(yaml, QStringLiteral("version"));
        const QString osTarget = appHubValue(yaml, QStringLiteral("os-target"));

        const bool installed = !QDir(installPath).entryList(
            {QStringLiteral("%1-*-%2.AppBox").arg(application, appArchitecture)}, QDir::Files).isEmpty();
        AppModel::Item item;
        item.name = name;
        item.summary = summary;
        item.version = version;
        item.architecture = appArchitecture;
        item.identifier = application;
        item.category = category;
        item.actionText = installed ? QStringLiteral("Remove") : QStringLiteral("Activate");
        item.actionIcon = installed ? QStringLiteral("edit-delete") : QStringLiteral("run-build");
        item.icon = QStringLiteral("application-x-iso9660-appimage");
        item.status = installed ? QStringLiteral("Active") : QStringLiteral("Inactive");
        item.baseImage = distro;
        item.description = description.isEmpty() ? summary : description;
        item.integration = integration;
        item.type = runtime;
        item.license = license;
        item.homepage = homepage;
        item.runtime = runtime;
        item.osTarget = osTarget;
        item.screenshots = screenshots;
        item.screenshot = screenshots.value(0);
        items.append(item);
    }

    return items;
}

QList<AppModel::Item> AppHubBackend::appHubBackupItems(const QString &identifier) const
{
    if (!isSafeIdentifier(identifier))
        return {};

    const QString backupPath = QFileInfo(appHubRepositoryPath()).dir().filePath(QStringLiteral("backups"));
    const QFileInfo backupDirectoryInfo(backupPath);
    if (!backupDirectoryInfo.isDir() || backupDirectoryInfo.isSymbolicLink())
        return {};

    const QDir backupDirectory(backupPath);
    const QString prefix = identifier + QLatin1Char('-');
    const QString suffix = QLatin1Char('-') + architecture() + QStringLiteral(".tar");
    const QStringList backupFiles = backupDirectory.entryList(
        {prefix + QLatin1Char('*') + suffix},
        QDir::Files | QDir::NoSymLinks,
        QDir::Time);

    QList<AppModel::Item> items;
    for (const QString &backupFile : backupFiles) {
        const QFileInfo backupInfo(backupDirectory.filePath(backupFile));
        if (!backupInfo.isFile() || backupInfo.isSymbolicLink()
            || !backupFile.startsWith(prefix) || !backupFile.endsWith(suffix))
            continue;

        const QString version = backupFile.mid(prefix.size(), backupFile.size() - prefix.size() - suffix.size());
        if (version.isEmpty())
            continue;

        items.append({
            version,
            backupFile,
            version,
            architecture(),
            backupFile,
            QStringLiteral("Backup"),
            QStringLiteral("Restore"),
            QStringLiteral("document-revert"),
            QStringLiteral("document-revert"),
            QStringLiteral("Available"),
            {},
            backupInfo.lastModified().toString(Qt::ISODate),
            {},
            {},
            {},
            {},
            {},
            {},
            {},
            {},
            {},
        });
    }

    return items;
}

QList<AppModel::Item> AppHubBackend::loadDistroboxItems(const QByteArray &output) const
{
    QList<AppModel::Item> items;
    const QString dataLocation = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const auto launcherIcon = [&dataLocation](const QString &name) {
        if (dataLocation.isEmpty())
            return QString();

        QFile launcher(QDir(dataLocation).filePath(QStringLiteral("applications/%1.desktop").arg(name)));
        if (!launcher.open(QIODevice::ReadOnly | QIODevice::Text))
            return QString();

        bool desktopEntry = false;
        while (!launcher.atEnd()) {
            const QString line = QString::fromLocal8Bit(launcher.readLine()).trimmed();
            if (line == QLatin1String("[Desktop Entry]")) {
                desktopEntry = true;
                continue;
            }
            if (desktopEntry && line.startsWith(QLatin1String("[")))
                break;
            if (desktopEntry && line.startsWith(QLatin1String("Icon=")))
                return line.mid(5).trimmed();
        }

        return QString();
    };
    for (const QByteArray &line : output.split('\n')) {
        const QString text = QString::fromLocal8Bit(line).trimmed();
        if (!text.contains('|') || text.startsWith(QLatin1String("ID")))
            continue;

        const QStringList fields = text.split('|');
        if (fields.size() < 4)
            continue;

        QString name;
        QString status;
        QString baseImage;
        if (fields.size() >= 5) {
            if (!fields.mid(4).join(QLatin1Char('|')).contains(QLatin1String("distrobox"), Qt::CaseInsensitive))
                continue;

            baseImage = fields.at(1).trimmed();
            name = fields.at(2).trimmed();
            status = fields.at(3).trimmed();
        } else {
            name = fields.at(1).trimmed();
            status = fields.at(2).trimmed();
            baseImage = fields.at(3).trimmed();
        }

        if (name.isEmpty() || name == QLatin1String("NAME") || !isSafeIdentifier(name))
            continue;

        QString icon = QStringLiteral("utilities-terminal");
        QString iconUrl;
        const QString launcherIconValue = launcherIcon(name);
        if (launcherIconValue.startsWith(QLatin1Char(47)) && QFileInfo::exists(launcherIconValue)) {
            icon = launcherIconValue;
            iconUrl = QUrl::fromLocalFile(launcherIconValue).toString();
        } else if (!launcherIconValue.isEmpty() && !launcherIconValue.startsWith(QLatin1Char(47)))
            icon = launcherIconValue;

        items.append({
            name,
            QStringLiteral("%1 • %2").arg(status, baseImage),
            {},
            {},
            name,
            QStringLiteral("Distrobox"),
            QStringLiteral("Enter"),
            QStringLiteral("utilities-terminal"),
            icon,
            status,
            baseImage,
            {},
            QStringLiteral("0"),
            {},
            {},
            QStringLiteral("Development Sandbox"),
            iconUrl,
            {},
            {},
            {}
        });
    }
    return items;
}

QList<AppModel::Item> AppHubBackend::loadDistroboxImageItems(const QByteArray &output, const QString &containerMode) const
{
    QList<AppModel::Item> items;
    QHash<QString, int> indexes;
    for (const QByteArray &line : output.split('\n')) {
        const QStringList fields = QString::fromLocal8Bit(line).trimmed().split(QLatin1Char('|'));
        if (fields.size() < 5)
            continue;

        const QString identifier = fields.at(0).trimmed();
        if (!isSafeContainerImageIdentifier(identifier))
            continue;

        const QString repository = fields.at(1).trimmed();
        const QString tag = fields.at(2).trimmed();
        const bool tagged = !repository.isEmpty() && repository != QLatin1String("<none>")
                            && !tag.isEmpty() && tag != QLatin1String("<none>");
        const QString reference = tagged ? repository + QLatin1Char(':') + tag : tr("Untagged image");
        const auto existing = indexes.constFind(identifier);
        if (existing != indexes.cend()) {
            AppModel::Item &item = items[existing.value()];
            if (tagged) {
                if (item.name == tr("Untagged image"))
                    item.name = reference;
                else if (!item.name.split(QStringLiteral(", ")).contains(reference))
                    item.name += QStringLiteral(", %1").arg(reference);
            }
            continue;
        }

        AppModel::Item item;
        item.name = reference;
        const QString shortIdentifier = identifier.startsWith(QLatin1String("sha256:"))
            ? identifier.mid(7, 12)
            : identifier.left(12);
        item.summary = QStringLiteral("%1 • %2 • %3").arg(containerMode, shortIdentifier, fields.at(3).trimmed());
        item.version = fields.at(4).trimmed();
        item.identifier = identifier;
        item.category = QStringLiteral("Container Image");
        item.icon = QStringLiteral("package-x-generic");
        item.status = QStringLiteral("Available");
        item.size = fields.at(3).trimmed();
        item.created = fields.at(4).trimmed();
        item.containerMode = containerMode;
        indexes.insert(identifier, items.size());
        items.append(item);
    }

    return items;
}

void AppHubBackend::enrichDistroboxItems(QList<AppModel::Item> &items, const QByteArray &inspectOutput, const QByteArray &infoOutput) const
{
    QHash<QString, QJsonObject> containers;
    const auto addContainer = [&containers](const QJsonValue &value) {
        if (!value.isObject())
            return;

        const QJsonObject object = value.toObject();
        QString name = object.value(QStringLiteral("Name")).toString().trimmed();
        while (name.startsWith(QLatin1Char('/')))
            name.remove(0, 1);
        if (!name.isEmpty())
            containers.insert(name, object);
    };

    const QJsonDocument inspectDocument = QJsonDocument::fromJson(inspectOutput);
    if (inspectDocument.isArray()) {
        for (const QJsonValue &value : inspectDocument.array())
            addContainer(value);
    } else {
        addContainer(inspectDocument.object());
    }

    QString containerMode;
    const QJsonObject host = QJsonDocument::fromJson(infoOutput).object().value(QStringLiteral("host")).toObject();
    const QJsonValue rootless = host.value(QStringLiteral("rootless")).isBool()
        ? host.value(QStringLiteral("rootless"))
        : host.value(QStringLiteral("security")).toObject().value(QStringLiteral("rootless"));
    if (rootless.isBool())
        containerMode = rootless.toBool() ? QStringLiteral("Rootless") : QStringLiteral("Rootful");
    const QString hostArchitecture = host.value(QStringLiteral("arch")).toString().trimmed();

    const auto parseDateTime = [](const QString &value) {
        QString normalized = value;
        const QRegularExpressionMatch fractional = QRegularExpression(QStringLiteral("(\\.\\d{3})\\d+")).match(normalized);
        if (fractional.hasMatch())
            normalized.remove(fractional.capturedStart(1) + fractional.capturedLength(1), fractional.capturedLength(0) - fractional.capturedLength(1));

        QDateTime result = QDateTime::fromString(normalized, Qt::ISODateWithMs);
        if (!result.isValid())
            result = QDateTime::fromString(normalized, Qt::ISODate);
        return result;
    };
    const auto formatUptime = [this](qint64 seconds) {
        if (seconds < 60)
            return tr("less than a minute");

        const qint64 minutes = seconds / 60;
        if (minutes < 60)
            return QStringLiteral("%1m").arg(minutes);

        const qint64 hours = minutes / 60;
        if (hours < 24) {
            const qint64 remainingMinutes = minutes % 60;
            return remainingMinutes > 0
                ? tr("%1h %2m").arg(hours).arg(remainingMinutes)
                : tr("%1h").arg(hours);
        }

        const qint64 days = hours / 24;
        const qint64 remainingHours = hours % 24;
        return remainingHours > 0
            ? tr("%1d %2h").arg(days).arg(remainingHours)
            : tr("%1d").arg(days);
    };

    for (AppModel::Item &item : items) {
        item.containerMode = containerMode;
        const QJsonObject object = containers.value(item.identifier);
        if (object.isEmpty()) {
            if (item.architecture.isEmpty())
                item.architecture = hostArchitecture.isEmpty() ? architecture() : hostArchitecture;
            continue;
        }

        QString containerArchitecture = object.value(QStringLiteral("Architecture")).toString().trimmed();
        if (containerArchitecture.isEmpty())
            containerArchitecture = object.value(QStringLiteral("Platform")).toString().trimmed();
        if (containerArchitecture.isEmpty())
            containerArchitecture = object.value(QStringLiteral("Config")).toObject().value(QStringLiteral("Architecture")).toString().trimmed();
        item.architecture = containerArchitecture.isEmpty()
            ? (hostArchitecture.isEmpty() ? architecture() : hostArchitecture)
            : containerArchitecture;

        const QDateTime created = parseDateTime(object.value(QStringLiteral("Created")).toString());
        if (created.isValid())
            item.created = created.toLocalTime().toString(QStringLiteral("dd/MM/yyyy"));

        bool sizeOk = false;
        qint64 size = object.value(QStringLiteral("SizeRootFs")).toVariant().toLongLong(&sizeOk);
        if (!sizeOk || size < 0)
            size = object.value(QStringLiteral("SizeRw")).toVariant().toLongLong(&sizeOk);
        if (sizeOk && size >= 0)
            item.size = QLocale::system().formattedDataSize(size, 1, QLocale::DataSizeIecFormat);

        const QJsonObject state = object.value(QStringLiteral("State")).toObject();
        const bool running = state.value(QStringLiteral("Running")).isBool()
            ? state.value(QStringLiteral("Running")).toBool()
            : item.status.contains(QLatin1String("up"), Qt::CaseInsensitive)
                || item.status.contains(QLatin1String("running"), Qt::CaseInsensitive);
        const QDateTime started = parseDateTime(state.value(QStringLiteral("StartedAt")).toString());
        if (running && started.isValid()) {
            const qint64 seconds = started.toUTC().secsTo(QDateTime::currentDateTimeUtc());
            if (seconds >= 0)
                item.uptime = formatUptime(seconds);
        }
    }
}

QString AppHubBackend::appHubRepositoryPath() const
{
    const QString overridePath = qEnvironmentVariable("NX_APPHUB_REPO");
    if (!overridePath.isEmpty())
        return overridePath;

    return QDir(QStandardPaths::writableLocation(QStandardPaths::HomeLocation))
        .filePath(QStringLiteral(".local/share/nx-apphub-cli/repo"));
}

QString AppHubBackend::architecture() const
{
    const QString hostArchitecture = QSysInfo::currentCpuArchitecture();
    if (hostArchitecture == QLatin1String("x86_64") || hostArchitecture == QLatin1String("amd64"))
        return QStringLiteral("x86_64");
    if (hostArchitecture == QLatin1String("arm64") || hostArchitecture == QLatin1String("aarch64"))
        return QStringLiteral("aarch64");
    return hostArchitecture;
}

QString AppHubBackend::appHubValue(const QString &yaml, const QString &key)
{
    const QRegularExpression expression(QStringLiteral("^\\s{2}%1\\s*:\\s*(.+)$").arg(QRegularExpression::escape(key)),
                                        QRegularExpression::MultilineOption);
    const auto match = expression.match(yaml);
    return match.hasMatch() ? cleanValue(match.captured(1)) : QString();
}

QString AppHubBackend::integrationType(const QString &yaml)
{
    bool inIntegration = false;
    for (const QString &line : yaml.split(QChar('\n'))) {
        if (line.trimmed() == QLatin1String("integration:")) {
            inIntegration = true;
            continue;
        }
        if (inIntegration && !line.startsWith(QLatin1String("  ")))
            break;
        if (inIntegration && line.startsWith(QLatin1String("  type:")))
            return cleanValue(line.mid(7));
    }
    return {};
}

QString AppHubBackend::markdownSection(const QString &markdown, const QString &heading)
{
    const QRegularExpression expression(
        QStringLiteral("^##\\s+%1\\s*$([\\s\\S]*?)(?=^##\\s+|\\z)").arg(QRegularExpression::escape(heading)),
        QRegularExpression::MultilineOption);
    const auto match = expression.match(markdown);
    if (!match.hasMatch())
        return {};

    QString value = match.captured(1).trimmed();
    value.replace(QRegularExpression(QStringLiteral("\\[([^]]+)\\]\\([^)]*\\)")), QStringLiteral("\\1"));
    return value;
}

QString AppHubBackend::appHubInstallDirectory() const
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::HomeLocation))
        .filePath(QStringLiteral(".local/bin/nx-apphub"));
}

void AppHubBackend::watchAppHubInstallDirectory()
{
    const QString installDirectory = appHubInstallDirectory();
    QString parentDirectory = QFileInfo(installDirectory).dir().absolutePath();
    while (!QFileInfo(parentDirectory).isDir()) {
        const QString nextDirectory = QFileInfo(parentDirectory).dir().absolutePath();
        if (nextDirectory == parentDirectory)
            return;
        parentDirectory = nextDirectory;
    }

    if (!m_appHubInstallWatcher->directories().contains(parentDirectory))
        m_appHubInstallWatcher->addPath(parentDirectory);
    if (QFileInfo(installDirectory).isDir()
        && !m_appHubInstallWatcher->directories().contains(installDirectory))
        m_appHubInstallWatcher->addPath(installDirectory);
}

void AppHubBackend::watchUserBundleDirectory()
{
    const QString rootPath = m_userBundleStore.rootPath();
    const QStringList watchedDirectories = m_userBundleWatcher->directories();
    if (!watchedDirectories.isEmpty())
        m_userBundleWatcher->removePaths(watchedDirectories);

    QString parentDirectory = QFileInfo(rootPath).dir().absolutePath();
    while (!QFileInfo(parentDirectory).isDir()) {
        const QString nextDirectory = QFileInfo(parentDirectory).dir().absolutePath();
        if (nextDirectory == parentDirectory)
            return;
        parentDirectory = nextDirectory;
    }
    m_userBundleWatcher->addPath(parentDirectory);

    const QFileInfo rootInfo(rootPath);
    if (!rootInfo.isDir() || rootInfo.isSymbolicLink())
        return;
    m_userBundleWatcher->addPath(rootPath);

    const QDir root(rootPath);
    const QStringList projects = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &projectId : projects) {
        const QString projectPath = root.filePath(projectId);
        const QFileInfo projectInfo(projectPath);
        if (!projectInfo.isDir() || projectInfo.isSymbolicLink())
            continue;
        m_userBundleWatcher->addPath(projectPath);
        for (const QString &subdirectory : {QStringLiteral("metadata"), QStringLiteral("dist")}) {
            const QString subdirectoryPath = QDir(projectPath).filePath(subdirectory);
            const QFileInfo subdirectoryInfo(subdirectoryPath);
            if (subdirectoryInfo.isDir() && !subdirectoryInfo.isSymbolicLink())
                m_userBundleWatcher->addPath(subdirectoryPath);
        }
    }
}

bool AppHubBackend::appHubItemInstalled(const QString &name) const
{
    if (!isSafeIdentifier(name))
        return false;
    const QDir installDirectory(appHubInstallDirectory());
    return !installDirectory.entryList({QStringLiteral("%1-*-%2.AppBox").arg(name, architecture())},
                                       QDir::Files).isEmpty();
}

bool AppHubBackend::matches(const AppModel::Item &item) const
{
    const Qt::CaseSensitivity sensitivity = Qt::CaseInsensitive;
    return item.name.contains(m_query, sensitivity)
        || item.summary.contains(m_query, sensitivity)
        || item.identifier.contains(m_query, sensitivity)
        || item.category.contains(m_query, sensitivity);
}

QString AppHubBackend::containerEngine() const
{
    const QString podman = findExecutable(QStringLiteral("podman"));
    if (!podman.isEmpty())
        return podman;
    return findExecutable(QStringLiteral("docker"));
}

void AppHubBackend::appendOperationLog(const QByteArray &output)
{
    if (output.isEmpty())
        return;

    QString log = m_operationLog + QString::fromLocal8Bit(output);
    if (log.size() > MaxOperationLogBytes)
        log = log.right(MaxOperationLogBytes);
    if (log == m_operationLog)
        return;

    m_operationLog = log;
    emit operationLogChanged();
}

void AppHubBackend::clearFlatpakUpdateState()
{
    if (m_flatpakUpdateIdentifier.isEmpty() && m_flatpakUpdateProgress < 0 && !m_flatpakUpdateSystemWide)
        return;

    m_flatpakUpdateIdentifier.clear();
    m_flatpakUpdateSystemWide = false;
    m_flatpakUpdateProgress = -1;
    emit flatpakUpdateStateChanged();
}

void AppHubBackend::startNextFlatpakUpdate()
{
    while (!m_pendingFlatpakUpdates.isEmpty()) {
        const FlatpakUpdateRequest request = m_pendingFlatpakUpdates.takeFirst();
        m_flatpakUpdateSystemWide = request.systemWide;
        QStringList arguments {QStringLiteral("update"), request.systemWide ? QStringLiteral("--system") : QStringLiteral("--user"), QStringLiteral("-y")};
        arguments.append(request.runtime ? QStringLiteral("--runtime") : QStringLiteral("--app"));
        arguments.append(request.identifier);
        if (!startOperation(QStringLiteral("flatpak"), arguments, Operation::FlatpakUpdate, request.identifier)) {
            const QString error = statusMessage();
            emitFlatpakOperationResult(Operation::FlatpakUpdate, request.identifier, false, error);
            continue;
        }
        setStatusMessage(request.runtime
                             ? QStringLiteral("Updating runtime %1 from Flathub…").arg(request.identifier)
                             : QStringLiteral("Updating %1 from Flathub…").arg(request.identifier));
        return;
    }

    m_flatpakUpdateAllActive = false;
    refreshFlatpakAfterUpdate([this] {
        setBusy(false);
        setStatusMessage(QStringLiteral("Flatpak updates completed."));
    });
}

void AppHubBackend::restoreUserBundleArtifact()
{
    if (!m_userBundleArtifactBackupDirectory) {
        if (!m_userBundleOutputPreviouslyExisted)
            QFile::remove(m_userBundleOutputPath);
        return;
    }

    QFile input(QDir(m_userBundleArtifactBackupDirectory->path()).filePath(QStringLiteral("previous.AppImage")));
    QSaveFile output(m_userBundleOutputPath);
    bool restored = input.open(QIODevice::ReadOnly) && output.open(QIODevice::WriteOnly);
    while (restored && !input.atEnd()) {
        const QByteArray chunk = input.read(1024 * 1024);
        if ((chunk.isEmpty() && input.error() != QFileDevice::NoError) || output.write(chunk) != chunk.size())
            restored = false;
    }
    if (restored) {
        restored = output.commit();
        if (restored)
            restored = QFile::setPermissions(m_userBundleOutputPath, input.permissions());
    } else if (output.isOpen()) {
        output.cancelWriting();
    }

    if (restored) {
        const QUrl restoredUrl = QUrl::fromLocalFile(m_userBundleOutputPath);
        if (m_userBundleOutputUrl != restoredUrl) {
            m_userBundleOutputUrl = restoredUrl;
            emit userBundleOutputUrlChanged();
        }
    }
    m_userBundleArtifactBackupDirectory.reset();
    if (!restored)
        appendOperationLog(QByteArray("\nWarning: the previous personal bundle could not be restored.\n"));
}

void AppHubBackend::processErrorOccurred(QProcess::ProcessError error)
{
    if (error != QProcess::FailedToStart)
        return;

    const Operation operation = m_operation;
    const QString identifier = m_operationIdentifier;
    if (operation == Operation::FlatpakInstall)
        m_flatpakInstallNeedsRemote = false;
    m_pendingRootfulDistroboxOperation = false;
    const QString message = QStringLiteral("Could not start the requested operation.");
    if (operation == Operation::DistroboxRootfulList)
        emit rootfulDistroboxesLoadFinished(false, message);
    const bool supersededFlatpakSearch = operation == Operation::FlatpakSearch
        && (m_currentSection != Flathub || m_flatpakSearchQuery != m_query);

    if (supersededFlatpakSearch) {
        m_operation = Operation::None;
        emit operationStateChanged();
        setBusy(false);
        if (m_currentSection == Flathub)
            search(m_query);
        return;
    }

    if (operation == Operation::DistroboxMount) {
        if (m_pendingDistroboxOpen == identifier)
            m_pendingDistroboxOpen.clear();
        emitDistroboxOperationResult(Operation::DistroboxStart, identifier, false, message);
        m_operation = Operation::None;
        emit operationStateChanged();
        setBusy(false);
        setStatusMessage(message);
        return;
    }

    if (operation == Operation::UserBundleGenerate) {
        m_userBundleGenerationDirectory.reset();
        emit userBundleGenerated(identifier, false, message);
    } else if (operation == Operation::UserBundleBuild) {
        restoreUserBundleArtifact();
        m_userBundleOutputPath.clear();
        emit userBundleBuilt(identifier, false, {}, message);
    }

    if (operation == Operation::DistroboxStart && m_pendingDistroboxOpen == identifier)
        m_pendingDistroboxOpen.clear();

    if (operation == Operation::DistroboxRepair)
        m_distroboxRepairStep = DistroboxRepairStep::None;

    if (!(m_flatpakUpdateAllActive && operation == Operation::FlatpakUpdate))
        emitFlatpakOperationResult(operation, identifier, false, message);
    emitAppHubOperationResult(operation, identifier, false, message);
    emitDistroboxOperationResult(operation, identifier, false, message);

    m_operation = Operation::None;
    emit operationStateChanged();
    clearFlatpakUpdateState();
    if (m_flatpakUpdateAllActive && operation == Operation::FlatpakUpdate) {
        startNextFlatpakUpdate();
        return;
    }
    setBusy(false);
    setStatusMessage(message);
}

void AppHubBackend::processOutputReady()
{
    if (m_processOutputTooLarge) {
        m_process->readAllStandardOutput();
        m_process->readAllStandardError();
        return;
    }

    const QByteArray standardOutput = m_process->readAllStandardOutput();
    const QByteArray standardError = m_process->readAllStandardError();
    m_processOutput += standardOutput;
    m_processErrorOutput += standardError;

    if (m_operation == Operation::FlatpakInstall || m_operation == Operation::FlatpakUpdate || m_operation == Operation::AppHubInstall) {
        static const QRegularExpression progressPattern(QStringLiteral("(?:^|[^0-9])(100|[0-9]{1,2})%"));
        QRegularExpressionMatchIterator matches = progressPattern.globalMatch(
            QString::fromLocal8Bit(m_processOutput + m_processErrorOutput));
        int progress = -1;
        while (matches.hasNext())
            progress = matches.next().captured(1).toInt();
        if (progress >= 0 && progress != m_flatpakUpdateProgress) {
            m_flatpakUpdateProgress = progress;
            emit flatpakUpdateStateChanged();
            emit operationStateChanged();
        }
    }

    appendOperationLog(standardOutput);
    appendOperationLog(standardError);
    if (m_processOutput.size() + m_processErrorOutput.size() > MaxProcessOutputBytes) {
        m_processOutputTooLarge = true;
        m_process->kill();
    }
}

void AppHubBackend::processFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    processOutputReady();
    const QByteArray processOutput = m_processOutput;
    const QByteArray processErrorOutput = m_processErrorOutput;
    const Operation operation = m_operation;
    const QString identifier = m_operationIdentifier;
    if (operation == Operation::FlatpakCatalog && m_process->arguments().value(0) == QLatin1String("update")) {
        // A failed metadata refresh must not prevent browsing the remote.
        listRemoteApps(identifier, m_process->arguments().at(1));
        return;
    }
    const bool openDistroboxAfterStart = operation == Operation::DistroboxStart && m_pendingDistroboxOpen == identifier;
    const bool rootfulDistroboxOperation = m_pendingRootfulDistroboxOperation;
    if (operation != Operation::DistroboxRootfulList)
        m_pendingRootfulDistroboxOperation = false;
    const bool supersededFlatpakSearch = operation == Operation::FlatpakSearch
        && (m_currentSection != Flathub || m_flatpakSearchQuery != m_query);
    if (operation == Operation::DistroboxMount) {
        QString failure;
        if (m_processOutputTooLarge) {
            failure = QStringLiteral("The operation produced too much output.");
        } else if (exitStatus != QProcess::NormalExit || exitCode != 0) {
            failure = QString::fromLocal8Bit(processErrorOutput).trimmed();
            if (failure.isEmpty())
                failure = QStringLiteral("The operation failed.");
        }

        if (failure.isEmpty() && startDistroboxContainer(identifier))
            return;
        if (failure.isEmpty())
            failure = statusMessage();
        if (m_pendingDistroboxOpen == identifier)
            m_pendingDistroboxOpen.clear();
        m_operation = Operation::None;
        emit operationStateChanged();
        setBusy(false);
        emitDistroboxOperationResult(Operation::DistroboxStart, identifier, false, failure);
        setStatusMessage(failure);
        return;
    }

    if (operation == Operation::DistroboxRepair
        && m_distroboxRepairStep != DistroboxRepairStep::None
        && continueDistroboxRepair(exitCode, exitStatus)) {
        return;
    }
    if (operation == Operation::DistroboxRepair)
        m_distroboxRepairStep = DistroboxRepairStep::None;
    if ((operation == Operation::FlatpakInstall || operation == Operation::FlatpakUpdate || operation == Operation::AppHubInstall)
        && exitStatus == QProcess::NormalExit
        && exitCode == 0
        && m_flatpakUpdateProgress != 100) {
        m_flatpakUpdateProgress = 100;
        emit flatpakUpdateStateChanged();
        emit operationStateChanged();
    }
    const bool finishingFlatpakUpdate = (operation == Operation::FlatpakUpdate || operation == Operation::FlatpakRollback)
        && exitStatus == QProcess::NormalExit && exitCode == 0 && !m_processOutputTooLarge;
    const bool finishingInstalledAppBox = (operation == Operation::AppHubRemove || operation == Operation::AppHubRestore)
        && exitStatus == QProcess::NormalExit && exitCode == 0 && !m_processOutputTooLarge;
    if (!finishingFlatpakUpdate && !finishingInstalledAppBox) {
        m_operation = Operation::None;
        emit operationStateChanged();
        clearFlatpakUpdateState();
        if (!m_flatpakUpdateAllActive)
            setBusy(false);
    }

    if (supersededFlatpakSearch) {
        if (m_currentSection == Flathub)
            search(m_query);
        return;
    }

    QString failure;
    if (m_processOutputTooLarge) {
        failure = QStringLiteral("The operation produced too much output.");
    } else if (exitStatus != QProcess::NormalExit || exitCode != 0) {
        failure = QString::fromLocal8Bit(processErrorOutput).trimmed();
        if (failure.isEmpty())
            failure = QStringLiteral("The operation failed.");
    }
    if (!failure.isEmpty()) {
        if (operation == Operation::FlatpakInstall)
            m_flatpakInstallNeedsRemote = false;
        if (operation == Operation::DistroboxRootfulList)
            emit rootfulDistroboxesLoadFinished(false, failure);
        if (operation == Operation::DistroboxStopAll || operation == Operation::DistroboxRemoveAll)
            m_pendingDistroboxBulkNames.clear();
        if (openDistroboxAfterStart)
            m_pendingDistroboxOpen.clear();
        if (operation == Operation::UserBundleGenerate) {
            m_userBundleGenerationDirectory.reset();
            emit userBundleGenerated(identifier, false, failure);
        } else if (operation == Operation::UserBundleBuild) {
            restoreUserBundleArtifact();
            m_userBundleOutputPath.clear();
            emit userBundleBuilt(identifier, false, {}, failure);
        }
        emitFlatpakOperationResult(operation, identifier, false, failure);
        if (operation == Operation::AppHubRemove || operation == Operation::AppHubRestore)
            refreshAppHubCatalog();
        emitAppHubOperationResult(operation, identifier, false, failure);
        emitDistroboxOperationResult(operation, identifier, false, failure);
        if (operation == Operation::FlatpakSearch && !m_query.isEmpty() && m_flatpakSearchRetryAttempt < MaxNetworkRetries) {
            const QString retryQuery = m_query;
            const int retryAttempt = m_flatpakSearchRetryAttempt++;
            QTimer::singleShot(networkRetryDelay(retryAttempt), this, [this, retryQuery] {
                if (m_currentSection != Flathub || m_query != retryQuery || m_operation != Operation::None)
                    return;

                startOperation(QStringLiteral("flatpak"),
                               {QStringLiteral("search"), QStringLiteral("--columns=application,name,description,version,remotes"), QStringLiteral("--arch=%1").arg(architecture()), QStringLiteral("--"), retryQuery},
                               Operation::FlatpakSearch);
            });
        }
        setStatusMessage(failure);
        if (m_flatpakUpdateAllActive && operation == Operation::FlatpakUpdate)
            startNextFlatpakUpdate();
        return;
    }

    if (operation == Operation::FlatpakInstall && m_flatpakInstallNeedsRemote) {
        m_flatpakInstallNeedsRemote = false;
        if (!startOperation(QStringLiteral("flatpak"),
                            {QStringLiteral("install"), QStringLiteral("--user"), QStringLiteral("-y"), QStringLiteral("--app"), QStringLiteral("flathub"), identifier},
                            Operation::FlatpakInstall,
                            identifier)) {
            emitFlatpakOperationResult(Operation::FlatpakInstall, identifier, false, statusMessage());
            return;
        }
        setStatusMessage(QStringLiteral("Installing %1 from Flathub…").arg(identifier));
        return;
    }

    switch (operation) {
    case Operation::FlatpakSearch:
        m_flatpakSearchRetryAttempt = 0;
        m_flathubLoadedQuery = m_flatpakSearchQuery;
        m_flathubSearchLoaded = true;
        parseFlatpakSearch(processOutput);
        setStatusMessage(QStringLiteral("Flathub search completed."));
        break;
    case Operation::AppHubSync:
        refreshAppHubCatalog();
        setStatusMessage(QStringLiteral("NX AppHub metadata refreshed."));
        break;
    case Operation::FlatpakCatalog: {
        const bool systemWide = m_process->arguments().at(1) == QLatin1String("--system");
        const QString arch = architecture();
        const QDir active(remoteAppStreamPath(identifier, systemWide, arch) + QStringLiteral("/active"));
        const QDir icons(active.filePath(QStringLiteral("icons")));
        const QString catalog = active.filePath(QStringLiteral("appstream.xml.gz"));
        QMap<QString, QVariantMap> metadata;
        if (isSafeIdentifier(identifier) && QFileInfo(catalog).isFile()) {
            constexpr qsizetype maxCatalogBytes = 64 * 1024 * 1024;
            metadata = remoteCatalogMetadata(runCommand(QStringLiteral("gzip"),
                {QStringLiteral("-dc"), QStringLiteral("--"), catalog}, 10000, maxCatalogBytes));
        }
        const bool hasIcons = isSafeIdentifier(identifier) && icons.exists();
        QVariantList apps;
        for (const QByteArray &line : processOutput.split('\n')) {
            const auto fields = QString::fromUtf8(line).split(QLatin1Char('\t'));
            if (fields.size() < 4 || !isSafeIdentifier(fields.first()) || !isSafeIdentifier(fields.at(2).trimmed()))
                continue;
            const QString ref = fields.first() + QStringLiteral("//") + fields.at(2).trimmed();
            const QString id = fields.first();
            const QString bundle = QStringLiteral("app/%1/%2/%3").arg(id, arch, fields.at(2).trimmed());
            QVariantMap app = metadata.value(bundle, metadata.value(id));
            app.insert(QStringLiteral("identifier"), ref);
            app.insert(QStringLiteral("name"), fields.at(1).isEmpty() ? id : fields.at(1));
            app.insert(QStringLiteral("iconUrl"), hasIcons ? remoteAppIcon(icons, id) : QString());
            app.insert(QStringLiteral("icon"), QStringLiteral("application-x-flatpak"));
            app.insert(QStringLiteral("commit"), fields.at(3).trimmed());
            app.insert(QStringLiteral("architecture"), arch);
            if (!fields.value(4).trimmed().isEmpty())
                app.insert(QStringLiteral("runtime"), fields.at(4).trimmed());
            app.insert(QStringLiteral("size"), fields.value(5).trimmed());
            if (!fields.value(6).trimmed().isEmpty())
                app.insert(QStringLiteral("version"), fields.at(6).trimmed());
            if (!app.contains(QStringLiteral("summary")))
                app.insert(QStringLiteral("summary"), ref);
            apps.append(app);
        }
        emit remoteCatalogReady(identifier, apps, {});
        break;
    }
    case Operation::FlatpakRollbackInfo: {
        const QStringList fields = QString::fromUtf8(processOutput).trimmed().split(QRegularExpression(QStringLiteral("\\s+")));
        const QStringList ref = fields.value(0).split(QLatin1Char('/'));
        if (fields.size() != 3 || ref.size() != 4 || ref.value(0) != QLatin1String("app")
            || ref.value(1) != identifier || !isSafeIdentifier(ref.value(2)) || !isSafeIdentifier(ref.value(3))
            || !isSafeIdentifier(fields.value(1)) || !isFlatpakCommit(fields.value(2))) {
            emitFlatpakOperationResult(operation, identifier, false, tr("Could not read the installed Flatpak build."));
            break;
        }
        m_flatpakRollbackRef = fields.at(0);
        m_flatpakRollbackCurrentCommit = fields.at(2);
        if (!startOperation(QStringLiteral("flatpak"),
                            {QStringLiteral("remote-info"), m_flatpakRollbackSystemWide ? QStringLiteral("--system") : QStringLiteral("--user"),
                             QStringLiteral("--commit=%1").arg(m_flatpakRollbackCurrentCommit), QStringLiteral("--show-parent"),
                             QStringLiteral("--"), fields.at(1), m_flatpakRollbackRef},
                            Operation::FlatpakRollbackParent, identifier))
            emitFlatpakOperationResult(Operation::FlatpakRollbackParent, identifier, false, statusMessage());
        return;
    }
    case Operation::FlatpakRollbackParent: {
        const QString parent = QString::fromUtf8(processOutput).trimmed();
        if (!isFlatpakCommit(parent) || parent == m_flatpakRollbackCurrentCommit) {
            m_flatpakRollbackCommit.clear();
            emitFlatpakOperationResult(operation, identifier, false, tr("No previous build is available for this Flatpak."));
            break;
        }
        m_flatpakRollbackCommit = parent;
        setStatusMessage(tr("Previous Flatpak build found."));
        emit flatpakRollbackReady(identifier, m_flatpakRollbackSystemWide);
        break;
    }
    case Operation::FlatpakRepositoryRemove:
        refreshOtherRemotes();
        emitFlatpakOperationResult(operation, identifier, true);
        break;
    case Operation::FlatpakRepositoryAdd:
        refreshOtherRemotes();
        setStatusMessage(tr("Repository added."));
        emitFlatpakOperationResult(operation, identifier, true);
        break;
    case Operation::FlatpakInstall:
    case Operation::FlatpakRemove:
        refreshFlatpakInstalled();
        setStatusMessage(QStringLiteral("Flatpak operation completed."));
        emitFlatpakOperationResult(operation, identifier, true);
        break;
    case Operation::FlatpakUpdate:
    case Operation::FlatpakRollback:
        refreshFlatpakAfterUpdate([this, operation] {
            m_operation = Operation::None;
            emit operationStateChanged();
            clearFlatpakUpdateState();
            setStatusMessage(operation == Operation::FlatpakRollback
                                 ? tr("Flatpak rollback completed.") : QStringLiteral("Flathub operation completed."));
            if (m_flatpakUpdateAllActive)
                startNextFlatpakUpdate();
            else
                setBusy(false);
        });
        return;
    case Operation::FlatpakAddonInstall:
    case Operation::FlatpakAddonRemove:
        refreshFlatpakAddons();
        setStatusMessage(QStringLiteral("Flatpak add-ons updated."));
        showOperationNotification(operation, identifier);
        break;
    case Operation::AppHubInstall:
        refreshAppHubCatalog();
        setStatusMessage(QStringLiteral("NX AppHub operation completed."));
        emitAppHubOperationResult(operation, identifier, true);
        break;
    case Operation::AppHubRemove:
    case Operation::AppHubRestore:
        finishInstalledAppBoxOperation(operation, identifier);
        return;
    case Operation::DistroboxRootfulList: {
        QString error;
        if (!applyRootfulDistroboxSnapshot(processOutput, &error)) {
            setStatusMessage(error);
            emit rootfulDistroboxesLoadFinished(false, error);
            break;
        }
        setStatusMessage(QStringLiteral("Rootful containers loaded."));
        emit rootfulDistroboxesLoadFinished(true, {});

        break;
    }
    case Operation::UserBundleGenerate: {
        const QString staging = m_userBundleGenerationDirectory ? m_userBundleGenerationDirectory->path() : QString();
        const QFileInfo generatedRecipe(QDir(staging).filePath(QStringLiteral("app.yml")));
        const QFileInfo generatedMetadata(QDir(staging).filePath(QStringLiteral("metadata/app_description.md")));
        if (!m_userBundleGenerationDirectory || !generatedRecipe.isFile() || generatedRecipe.isSymbolicLink()
            || !generatedMetadata.isFile() || generatedMetadata.isSymbolicLink()) {
            const QString error = QStringLiteral("The CLI did not produce a complete project.");
            m_userBundleGenerationDirectory.reset();
            setStatusMessage(error);
            emit userBundleGenerated(identifier, false, error);
            break;
        }
        const QString target = QDir(m_userBundleStore.rootPath()).filePath(identifier);
        if (QFileInfo::exists(target) || !QDir().rename(staging, target)) {
            const QString error = QStringLiteral("The generated project could not be moved into its final directory.");
            m_userBundleGenerationDirectory.reset();
            setStatusMessage(error);
            emit userBundleGenerated(identifier, false, error);
            break;
        }
        m_userBundleGenerationDirectory.reset();
        refreshUserBundles();
        setStatusMessage(QStringLiteral("Generated the %1 personal-bundle project.").arg(identifier));
        showOperationNotification(Operation::UserBundleGenerate, identifier);
        emit userBundleGenerated(identifier, true, {});
        break;
    }
    case Operation::UserBundleBuild: {
        const QFileInfo outputInfo(m_userBundleOutputPath);
        const bool currentOutput = outputInfo.isFile() && !outputInfo.isSymbolicLink();
        const bool changedOutput = currentOutput
            && (!m_userBundleOutputPreviouslyExisted
                || outputInfo.size() != m_userBundlePreviousOutputSize
                || outputInfo.lastModified() != m_userBundlePreviousOutputModified);
        if (!changedOutput) {
            const QString error = QStringLiteral("The CLI completed but the expected bundle was not created or updated.");
            restoreUserBundleArtifact();
            m_userBundleOutputPath.clear();
            setStatusMessage(error);
            emit userBundleBuilt(identifier, false, {}, error);
            break;
        }
        m_userBundleArtifactBackupDirectory.reset();
        m_userBundleOutputUrl = QUrl::fromLocalFile(m_userBundleOutputPath);
        emit userBundleOutputUrlChanged();
        refreshUserBundles();
        setStatusMessage(QStringLiteral("Built the %1 personal bundle.").arg(identifier));
        showOperationNotification(Operation::UserBundleBuild, identifier);
        emit userBundleBuilt(identifier, true, m_userBundleOutputUrl, {});
        break;
    }
    case Operation::DistroboxMount:
        break;
    case Operation::DistroboxStart:
        refreshDistrobox();
        setStatusMessage(QStringLiteral("Started %1.").arg(identifier));
        emitDistroboxOperationResult(Operation::DistroboxStart, identifier, true);
        if (openDistroboxAfterStart) {
            m_pendingDistroboxOpen.clear();
            openDistroboxInStation(identifier);
        }
        if (rootfulDistroboxOperation) {
            loadRootfulDistroboxes();
            return;
        }
        break;
    case Operation::DistroboxRepair:
        refreshDistrobox();
        setStatusMessage(QStringLiteral("Repaired %1.").arg(identifier));
        emitDistroboxOperationResult(Operation::DistroboxRepair, identifier, true);
        if (rootfulDistroboxOperation) {
            loadRootfulDistroboxes();
            return;
        }
        break;
    case Operation::DistroboxStopAll:
        if (!m_pendingDistroboxBulkNames.isEmpty()) {
            const QStringList names = m_pendingDistroboxBulkNames;
            m_pendingDistroboxBulkNames.clear();
            m_pendingRootfulDistroboxOperation = rootfulDistroboxOperation;
            QStringList arguments {QStringLiteral("container"), QStringLiteral("stop")};
            arguments.append(names);
            if (!startOperation(QStringLiteral("podman"), arguments, Operation::DistroboxStopAll)) {
                emitDistroboxOperationResult(operation, identifier, false, statusMessage());
                break;
            }
            setStatusMessage(QStringLiteral("Stopping containers…"));
            return;
        }
        refreshDistrobox();
        emitDistroboxOperationResult(operation, identifier, true);
        if (rootfulDistroboxOperation) {
            loadRootfulDistroboxes();
            return;
        }
        break;
    case Operation::DistroboxRemoveAll:
        if (!m_pendingDistroboxBulkNames.isEmpty()) {
            const QStringList names = m_pendingDistroboxBulkNames;
            m_pendingDistroboxBulkNames.clear();
            m_pendingRootfulDistroboxOperation = rootfulDistroboxOperation;
            QStringList arguments {QStringLiteral("container"), QStringLiteral("rm"), QStringLiteral("--force")};
            arguments.append(names);
            if (!startOperation(QStringLiteral("podman"), arguments, Operation::DistroboxRemoveAll)) {
                emitDistroboxOperationResult(operation, identifier, false, statusMessage());
                break;
            }
            setStatusMessage(QStringLiteral("Deleting containers…"));
            return;
        }
        for (const AppModel::Item &item : m_allDistroboxItems)
            removeDistroboxLauncher(item.identifier);
        refreshDistrobox();
        emitDistroboxOperationResult(operation, identifier, true);
        if (rootfulDistroboxOperation) {
            loadRootfulDistroboxes();
            return;
        }
        break;
    case Operation::DistroboxCreate:
    case Operation::DistroboxStop:
    case Operation::DistroboxClone:
        refreshDistrobox();
        setStatusMessage(QStringLiteral("Distrobox operation completed."));
        emitDistroboxOperationResult(operation, identifier, true);
        if (rootfulDistroboxOperation) {
            loadRootfulDistroboxes();
            return;
        }
        break;
    case Operation::DistroboxImageRemove:
        setStatusMessage(QStringLiteral("Container image removed."));
        emitDistroboxOperationResult(operation, identifier, true);
        if (rootfulDistroboxOperation) {
            loadRootfulDistroboxes();
            return;
        }
        refreshDistrobox();
        break;
    case Operation::DistroboxRemove:
        removeDistroboxLauncher(identifier);
        refreshDistrobox();
        setStatusMessage(QStringLiteral("Distrobox operation completed."));
        emitDistroboxOperationResult(operation, identifier, true);
        if (rootfulDistroboxOperation) {
            loadRootfulDistroboxes();
            return;
        }
        break;
    case Operation::None:
        break;
    }
    if (m_flatpakUpdateAllActive && operation == Operation::FlatpakUpdate)
        startNextFlatpakUpdate();
}
