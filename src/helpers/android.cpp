// SPDX-License-Identifier: BSD-3-Clause
#include "android.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>

#include <archive.h>
#include <archive_entry.h>
#include <openssl/cms.h>
#include <openssl/x509.h>

#include <algorithm>
#include <memory>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace Android
{
namespace
{
const Source sources[] = {
    {u"F-Droid"_s, u"https://f-droid.org/repo"_s,
     "43238D512C1E5EB2D6569F4A3AFBF5523418B82E0A3ED1552770ABB9A9C9CCAB"},
    {u"IzzyOnDroid"_s, u"https://apt.izzysoft.de/fdroid/repo"_s,
     "3BF0D6ABFEAE2F401707B6D966BE743BF0EEE49C2561B9BA39073711F628937A"}
};

const QString waydroid = u"/usr/bin/waydroid"_s;
const QRegularExpression packageName(u"^[A-Za-z0-9_.]+$"_s);

void require(bool valid, const QString &message)
{
    if (!valid)
        throw message;
}

QByteArray sha256(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

QJsonObject object(const QByteArray &bytes)
{
    const auto doc = QJsonDocument::fromJson(bytes);
    require(doc.isObject(), u"Invalid JSON document"_s);
    return doc.object();
}

QByteArray read(const QString &path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), file.errorString());
    return file.readAll();
}

void save(const QString &path, const QByteArray &bytes)
{
    QSaveFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit(),
            file.errorString());
}

QMap<QString, QByteArray> entries(const QByteArray &jar)
{
    std::unique_ptr<archive, decltype(&archive_read_free)> input(archive_read_new(), archive_read_free);
    archive_read_support_format_zip(input.get());
    const auto invalid = u"Invalid repository signature archive"_s;
    require(archive_read_open_memory(input.get(), jar.constData(), jar.size()) == ARCHIVE_OK, invalid);
    QMap<QString, QByteArray> files;
    archive_entry *item = nullptr;
    int status;
    while ((status = archive_read_next_header(input.get(), &item)) == ARCHIVE_OK) {
        const QString name = QString::fromUtf8(archive_entry_pathname(item));
        const auto size = archive_entry_size(item);
        require(files.size() < 16 && !files.contains(name) && size >= 0 && size <= 1024 * 1024, invalid);
        QByteArray data(size, Qt::Uninitialized);
        require(archive_read_data(input.get(), data.data(), size) == size, invalid);
        files.insert(name, data);
    }
    require(status == ARCHIVE_EOF, invalid);
    return files;
}
}

QJsonObject signedEntry(const QString &source, const QByteArray &jar)
{
    const auto files = entries(jar);
    const auto blocks = files.keys().filter(QRegularExpression(u"^META-INF/[A-Za-z0-9_-]+[.]RSA$"_s));
    require(blocks.size() == 1, u"Expected one repository signature"_s);
    const auto signature = files.value(blocks.first());
    const auto content = files.value(blocks.first().chopped(3) + u"SF"_s);
    const auto manifest = files.value(u"META-INF/MANIFEST.MF"_s);
    const auto entry = files.value(u"entry.json"_s);
    const auto *der = reinterpret_cast<const unsigned char *>(signature.constData());
    std::unique_ptr<CMS_ContentInfo, decltype(&CMS_ContentInfo_free)> cms(
        d2i_CMS_ContentInfo(nullptr, &der, signature.size()), CMS_ContentInfo_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> data(BIO_new_mem_buf(content.constData(), content.size()), BIO_free);
    // Authenticate the actual signer against the repository pin instead of the system CA set.
    require(cms && data && CMS_is_detached(cms.get())
            && CMS_verify(cms.get(), nullptr, nullptr, data.get(), nullptr, CMS_BINARY | CMS_NO_SIGNER_CERT_VERIFY) == 1,
            u"Repository signature verification failed"_s);
    auto *signers = CMS_get0_signers(cms.get());
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    const bool valid = signers && sk_X509_num(signers) == 1
        && X509_digest(sk_X509_value(signers, 0), EVP_sha256(), digest, &length) == 1;
    sk_X509_free(signers);
    const auto fingerprint = QByteArray(reinterpret_cast<const char *>(digest), length).toHex().toUpper();
    require(valid && std::any_of(std::begin(sources), std::end(sources), [&](const Source &repo) {
        return repo.name == source && repo.fingerprint == fingerprint;
    }), u"Unexpected repository signing certificate"_s);

    auto normalized = manifest;
    normalized.replace("\r\n", "\n");
    require(content.split('\n').contains("SHA-256-Digest-Manifest: " + sha256(manifest).toBase64() + '\r')
            && normalized.contains("\n\nName: entry.json\nSHA-256-Digest: " + sha256(entry).toBase64() + "\n\n"),
            u"Invalid signed repository entry"_s);
    return object(entry);
}

namespace
{
QUrl address(const Source &source, const QString &name)
{
    require(name.startsWith(u'/') && !name.contains(u'\\') && !name.split(u'/').contains(u".."_s),
            u"Invalid repository path"_s);
    return QUrl::fromEncoded(source.url.toUtf8() + QUrl::toPercentEncoding(name, "/"));
}

void download(const QUrl &url, QIODevice &output, qint64 limit, const QByteArray &expected = {})
{
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setTransferTimeout(60000);
    auto *reply = manager.get(request);
    QEventLoop loop;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 size = 0;
    bool writeFailed = false;
    const auto consume = [&] {
        const auto bytes = reply->readAll();
        size += bytes.size();
        if (size > limit || output.write(bytes) != bytes.size()) {
            writeFailed = true;
            reply->abort();
            return;
        }
        hash.addData(bytes);
    };
    QObject::connect(reply, &QNetworkReply::readyRead, &loop, consume);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (QThread::currentThread()->isInterruptionRequested())
            reply->abort();
    });
    timer.start(250);
    if (!reply->isFinished())
        loop.exec();
    require(reply->error() == QNetworkReply::NoError, reply->errorString());
    if (reply->bytesAvailable())
        consume();
    require(!writeFailed && size <= limit && (expected.isEmpty() || (size == limit && hash.result().toHex() == expected)),
            u"SHA-256 or download size mismatch"_s);
}
}

void Worker::downloadFile(const Source &source, const QJsonObject &info, const QString &path)
{
    const auto digest = info.value("sha256").toString().toLatin1();
    require(digest.size() == 64, u"Missing SHA-256 checksum"_s);
    QSaveFile file(path);
    require(file.open(QIODevice::WriteOnly), file.errorString());
    download(address(source, info.value("name").toString()), file, info.value("size").toInteger(), digest);
    require(file.commit(), file.errorString());
}

namespace
{
QString catalogFolder(const Source &source)
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/appfinder/android/"_s + source.name;
}

bool fresh(const QFileInfo &jar)
{
    return jar.exists() && jar.lastModified().secsTo(QDateTime::currentDateTime()) <= 86400;
}
}

bool Worker::cacheFresh(bool izzy)
{
    const auto folder = catalogFolder(sources[izzy ? 1 : 0]);
    return fresh(QFileInfo(folder + u"/entry.jar"_s)) && QFileInfo::exists(folder + u"/index-v2.json"_s);
}

Result Worker::cachedCatalog(bool izzy)
{
    m_cacheOnly = true;
    auto result = execute(u"browse"_s, izzy, {}, [](const QString &) {});
    m_cacheOnly = false;
    return result;
}

QJsonObject Worker::repository(const Source &source, bool refresh)
{
    const auto folder = catalogFolder(source);
    require(QDir().mkpath(folder), u"Cannot create Android catalog cache"_s);
    const auto jar = folder + u"/entry.jar"_s;
    const auto index = folder + u"/index-v2.json"_s;
    const QFileInfo cached(jar);
    QByteArray candidate;
    QJsonObject entry;
    if (cached.exists())
        entry = signedEntry(source.name, read(jar));
    if (m_cacheOnly)
        require(cached.exists(), u"No cached repository entry"_s);
    else if (refresh || !fresh(cached)) {
        QBuffer buffer(&candidate);
        buffer.open(QIODevice::WriteOnly);
        download(address(source, u"/entry.jar"_s), buffer, 1024 * 1024);
        const auto fresh = signedEntry(source.name, candidate);
        require(fresh.value("timestamp").toInteger() >= entry.value("timestamp").toInteger(), u"Repository rollback"_s);
        entry = fresh;
    }
    const auto info = entry.value("index").toObject();
    const auto checksum = info.value("sha256").toString().toLatin1();
    QByteArray raw;
    if (QFileInfo::exists(index))
        raw = read(index);
    if (sha256(raw).toHex() != checksum) {
        require(!m_cacheOnly, u"Index checksum mismatch"_s);
        raw.clear();
        downloadFile(source, info, index);
        raw = read(index);
        require(sha256(raw).toHex() == checksum, u"Index checksum mismatch"_s);
    }
    const auto indexData = object(raw);
    const auto names = indexData["repo"]["categories"].toObject();
    for (auto it = names.constBegin(); it != names.constEnd(); ++it) {
        if (!m_categoryNames.contains(it.key()))
            m_categoryNames.insert(it.key(), it.value());
    }
    const auto packages = indexData.value("packages");
    require(packages.isObject(), u"Missing repository packages"_s);
    if (!candidate.isEmpty())
        save(jar, candidate);
    return packages.toObject();
}

QJsonObject release(const QJsonObject &package, int sdk, const QStringList &abis)
{
    const auto preferred = package["metadata"]["preferredSigner"].toString();
    QJsonObject selected;
    qint64 best = -1;
    for (const auto &value : package["versions"].toObject()) {
        const auto version = value.toObject();
        const auto manifest = version["manifest"].toObject();
        const auto limits = manifest["usesSdk"].toObject();
        const auto native = manifest["nativecode"].toArray();
        if (!version["file"]["name"].toString().endsWith(u".apk"_s, Qt::CaseInsensitive)
            || !version["releaseChannels"].toArray().isEmpty()
            || version["antiFeatures"].toObject().contains("KnownVuln")
            || (sdk && (sdk < limits["minSdkVersion"].toInt(1) || sdk > limits["maxSdkVersion"].toInt(999)))
            || (!abis.isEmpty() && !native.isEmpty()
                && std::none_of(abis.begin(), abis.end(), [&](const QString &abi) { return native.contains(abi); })))
            continue;
        const auto code = manifest["versionCode"].toInteger();
        if (code > best || (code == best && manifest["signer"]["sha256"].toArray().contains(preferred))) {
            selected = version;
            best = code;
        }
    }
    return selected;
}

static QJsonObject parsePackages(const QString &output)
{
    QJsonObject installed;
    static const QRegularExpression pattern(u"^package:([^\\s]+)\\s+versionCode:(\\d+)"_s,
                                           QRegularExpression::MultilineOption);
    auto matches = pattern.globalMatch(output);
    while (matches.hasNext()) {
        const auto match = matches.next();
        installed.insert(match.captured(1), match.captured(2).toLongLong());
    }
    return installed;
}

QJsonObject versions(const QString &output)
{
    const auto installed = parsePackages(output);
    require(installed.contains("android"), u"Could not read installed Android versions"_s);
    return installed;
}

namespace
{
QJsonValue localized(const QJsonValue &value)
{
    const auto translations = value.toObject();
    static const auto locale = QLocale().name().replace(u'_', u'-');
    for (const auto &key : {locale, locale.section(u'-', 0, 0), u"en-US"_s, u"en"_s}) {
        if (translations.contains(key))
            return translations.value(key);
    }
    return translations.isEmpty() ? QJsonValue() : translations.constBegin().value();
}

QString formattedText(QString text)
{
    // Keep structural markup, but never pass repository attributes or embedded resources to Qt.
    static const QRegularExpression tag(uR"(<(/?)([a-zA-Z][a-zA-Z0-9]*)\b[^>]*>)"_s);
    static const QSet<QString> allowed{u"p"_s, u"ul"_s, u"ol"_s, u"li"_s, u"br"_s, u"b"_s, u"i"_s,
                                       u"strong"_s, u"em"_s, u"u"_s, u"code"_s, u"tt"_s, u"blockquote"_s};
    static const QRegularExpression entity(uR"(&amp;((?:[a-zA-Z]+|#[0-9]+|#x[0-9a-fA-F]+);))"_s);
    QString html;
    qsizetype offset = 0;
    bool structured = false;
    auto tags = tag.globalMatch(text);
    while (tags.hasNext()) {
        const auto match = tags.next();
        html += text.mid(offset, match.capturedStart() - offset).toHtmlEscaped();
        const auto name = match.captured(2).toLower();
        if (allowed.contains(name)) {
            html += u'<' + match.captured(1) + name + u'>';
            structured |= name == u"p"_s || name == u"ul"_s || name == u"ol"_s;
        }
        offset = match.capturedEnd();
    }
    html += text.mid(offset).toHtmlEscaped();
    html.replace(entity, u"&\\1"_s);
    if (structured)
        return html;

    static const QRegularExpression bullet(uR"(^[-*•]\s+)"_s);
    QString result;
    QString block;
    for (auto line : html.split(u'\n')) {
        line = line.trimmed();
        const bool list = line.contains(bullet);
        const QString next = line.isEmpty() ? QString() : list ? u"ul"_s : u"p"_s;
        if (block != next) {
            if (!block.isEmpty())
                result += u"</"_s + block + u'>';
            if (!next.isEmpty())
                result += u'<' + next + u'>';
            block = next;
        } else if (!list && !line.isEmpty() && !result.endsWith(u"<br>"_s)) {
            result += u"<br>"_s;
        }
        if (list)
            result += u"<li>"_s + line.remove(bullet) + u"</li>"_s;
        else if (line != line.toLower() && line == line.toUpper())
            result += u"<b>"_s + line + u"</b>"_s;
        else
            result += line;
    }
    if (!block.isEmpty())
        result += u"</"_s + block + u'>';
    return result;
}

QVariantList releaseNotes(const QJsonObject &pkg, qint64 selectedCode)
{
    QMap<qint64, QVariantMap> byCode;
    for (const auto &entry : pkg["versions"].toObject()) {
        const auto version = entry.toObject();
        const auto manifest = version["manifest"].toObject();
        const auto code = manifest["versionCode"].toInteger();
        if (code > selectedCode || !version["releaseChannels"].toArray().isEmpty())
            continue;
        const auto notes = localized(version["whatsNew"]).toString().trimmed();
        if (notes.isEmpty())
            continue;
        const auto name = manifest["versionName"].toString();
        byCode.insert(code, {{u"version"_s, name.isEmpty() ? QString::number(code) : name},
                             {u"timestamp"_s, version["added"].toInteger() / 1000},
                             {u"description"_s, formattedText(notes)}});
    }
    QVariantList releases;
    QSet<QString> seen;
    for (auto it = byCode.cend(); it != byCode.cbegin();) {
        const auto &item = *(--it);
        const auto name = item.value(u"version"_s).toString();
        if (!seen.contains(name)) {
            releases.append(item);
            seen.insert(name);
        }
    }
    return releases;
}

QString artwork(const Source &source, const QJsonObject &info, bool icon)
{
    const auto name = info["name"].toString();
    const auto hash = info["sha256"].toString().toLower();
    static const QRegularExpression digest(u"^[0-9a-f]{64}$"_s);
    if (name.isEmpty() || !digest.match(hash).hasMatch())
        return {};
    const auto url = address(source, name).toEncoded().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    return u"image://android/%1/%2/%3/%4"_s.arg(icon ? u"icon"_s : u"shot"_s, hash)
        .arg(info["size"].toInteger()).arg(QString::fromLatin1(url));
}

QVariantMap describe(const Source &source, const QString &key, const QJsonObject &pkg,
                     const QJsonObject &version, const QJsonObject &installed, const QJsonObject &categoryNames,
                     bool ownsUpdates)
{
    const auto meta = pkg["metadata"].toObject();
    const auto manifest = version["manifest"].toObject();
    const auto file = version["file"].toObject();
    const auto icon = artwork(source, localized(meta["icon"]).toObject(), true);
    auto categories = meta["categories"].toVariant().toStringList();
    for (auto &category : categories)
        category = localized(categoryNames[category]["name"]).toString(category);
    categories.removeDuplicates();
    const auto native = manifest["nativecode"].toVariant().toStringList();
    const auto code = manifest["versionCode"].toInteger();
    const auto current = installed.value(key).toInteger();
    const bool update = ownsUpdates && current > 0 && current < code;
    QString installedVersion;
    if (current > 0) {
        for (const auto &build : pkg["versions"].toObject()) {
            const auto manifestInfo = build.toObject()["manifest"].toObject();
            if (manifestInfo["versionCode"].toInteger() == current) {
                installedVersion = manifestInfo["versionName"].toString();
                break;
            }
        }
    }
    QStringList permissions, screenshots;
    for (const auto &field : {u"usesPermission"_s, u"usesPermissionSdk23"_s}) {
        for (const auto &permission : manifest[field].toArray())
            permissions.append(permission.toObject()["name"].toString());
    }
    for (const auto &shot : localized(meta["screenshots"]["phone"]).toArray()) {
        const auto url = artwork(source, shot.toObject(), false);
        if (!url.isEmpty())
            screenshots.append(url);
    }
    const QUrl changelog(meta["changelog"].toString(), QUrl::StrictMode);
    const bool webLink = changelog.isValid() && !changelog.host().isEmpty()
        && (changelog.scheme() == u"https"_s || changelog.scheme() == u"http"_s);
    return {
        {u"identifier"_s, key}, {u"source"_s, source.name}, {u"runtime"_s, u"Waydroid"_s},
        {u"name"_s, localized(meta["name"]).toString(key)}, {u"developer"_s, meta["authorName"].toString()},
        {u"summary"_s, localized(meta["summary"]).toString()}, {u"description"_s, formattedText(localized(meta["description"]).toString())},
        {u"releases"_s, releaseNotes(pkg, code)}, {u"changelog"_s, webLink ? changelog.toString() : QString()},
        {u"category"_s, categories.join(u", "_s)}, {u"categories"_s, categories},
        {u"license"_s, meta["license"].toString()}, {u"icon"_s, u"application-vnd.android.package-archive"_s},
        {u"iconUrl"_s, icon},
        {u"lastUpdated"_s, meta["lastUpdated"].toInteger()}, {u"screenshots"_s, screenshots}, {u"permissions"_s, permissions},
        {u"warnings"_s, version["antiFeatures"].toObject().keys()},
        {u"osTarget"_s, u"Android API ≥ %1"_s.arg(manifest["usesSdk"]["minSdkVersion"].toInt(1))},
        {u"architecture"_s, native.isEmpty() ? u"Universal"_s : native.join(u", "_s)},
        {u"size"_s, QLocale().formattedDataSize(file["size"].toInteger())},
        {u"version"_s, manifest["versionName"].toString()}, {u"code"_s, code},
        {u"digest"_s, file["sha256"].toString()}, {u"installed"_s, installed.contains(key)},
        {u"actionText"_s, !installed.contains(key) ? u"Install"_s : update ? u"Update"_s : u"Remove"_s},
        {u"installedVersion"_s, installedVersion}, {u"installedCode"_s, current}, {u"update"_s, update}
    };
}
}

QStringList Worker::exportedLaunchers()
{
    const QDir apps(QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation));
    return apps.entryList({u"waydroid.*.desktop"_s}, QDir::Files, QDir::Name);
}

static QVariantMap installedApp(const QString &key, qint64 code, const QString &version)
{
    // Launch by verified package ID. The desktop entry supplies display metadata only.
    const auto path = QStandardPaths::writableLocation(QStandardPaths::ApplicationsLocation)
        + u"/waydroid."_s + key + u".desktop"_s;
    QSettings entry(path, QSettings::IniFormat);
    entry.beginGroup(u"Desktop Entry"_s);
    const auto name = entry.value(u"Name"_s).toString().trimmed();
    auto icon = entry.value(u"Icon"_s).toString();
    if (!QDir::isAbsolutePath(icon) || !QFileInfo(icon).isFile())
        icon = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/waydroid/data/icons/"_s + key + u".png"_s;
    const auto displayVersion = version.isEmpty() ? QString::number(code) : version;
    return {
        {u"identifier"_s, key}, {u"name"_s, name.isEmpty() ? key : name}, {u"summary"_s, key},
        {u"source"_s, u"Waydroid"_s}, {u"runtime"_s, u"Waydroid"_s}, {u"installedOnly"_s, true},
        {u"icon"_s, u"application-vnd.android.package-archive"_s}, {u"screenshots"_s, QStringList{}},
        {u"iconUrl"_s, QFileInfo(icon).isFile() ? QUrl::fromLocalFile(icon).toString() : QString()},
        {u"installed"_s, true}, {u"installedCode"_s, code}, {u"installedVersion"_s, displayVersion},
        {u"version"_s, displayVersion}, {u"update"_s, false}, {u"actionText"_s, u"Remove"_s}
    };
}

Result Worker::catalog(bool izzy, bool refresh, const QJsonObject &state, const Progress &progress)
{
    Result result;
    m_categoryNames = {};
    result.catalog = true;
    result.lastSync = state["lastSync"].toInteger();
    result.launchers = state["launchers"].toVariant().toStringList();
    const auto installed = state["installed"].toObject();
    auto remaining = installed;
    const auto owners = state["sources"].toObject();
    const auto pending = state["pendingLaunchers"].toObject();
    const auto system = state["system"].toObject();
    const auto abis = state["abis"].toVariant().toStringList();
    const auto &source = sources[izzy ? 1 : 0];
    progress(source.name);
    try {
        const auto packages = repository(source, refresh);
        for (auto it = packages.constBegin(); it != packages.constEnd(); ++it) {
            if (QThread::currentThread()->isInterruptionRequested())
                break;
            const auto key = it.key();
            // Legacy snapshots mixed preinstalled and user apps. Keep unclassified
            // entries hidden until the next package inventory.
            if (!packageName.match(key).hasMatch() || system.contains(key)
                || (system.isEmpty() && installed.contains(key) && !owners.contains(key)))
                continue;
            const auto pkg = it.value().toObject();
            const auto selected = release(pkg, state["sdk"].toInt(), abis);
            if (!selected.isEmpty()) {
                const bool ownsUpdates = owners.value(key).toString() == source.name;
                auto row = describe(source, key, pkg, selected, installed, m_categoryNames, ownsUpdates);
                if (pending.contains(key)) {
                    row.insert(u"launcherPending"_s, true);
                    if (!row.value(u"update"_s).toBool())
                        row.insert(u"actionText"_s, QString());
                }
                if (installed.contains(key) && !owners.contains(key) && row.value(u"installedVersion"_s).toString().isEmpty()) {
                    const auto version = state["versionNames"][key].toString();
                    if (!version.isEmpty())
                        row.insert(u"installedVersion"_s, version);
                }
                remaining.remove(key);
                result.rows.append(row);
            }
        }
    } catch (const QString &error) {
        result.error = source.name + u": "_s + error;
    }
    // Only a classified inventory distinguishes user packages from system packages.
    if (!system.isEmpty()) {
        for (auto it = remaining.constBegin(); it != remaining.constEnd(); ++it) {
            const auto key = it.key();
            if (packageName.match(key).hasMatch() && !system.contains(key))
                result.rows.append(installedApp(key, it.value().toInteger(), state["versionNames"][key].toString()));
        }
    }
    std::sort(result.rows.begin(), result.rows.end(), [](const QVariant &left, const QVariant &right) {
        return left.toMap().value(u"name"_s).toString().compare(right.toMap().value(u"name"_s).toString(),
                                                               Qt::CaseInsensitive) < 0;
    });
    return result;
}

int imageDownloadPercent(const QByteArray &output)
{
    static const QRegularExpression sizes(QStringLiteral(R"(\[Downloading\]\s+([0-9.]+) MB/([0-9.]+) MB)"));
    const auto match = sizes.match(QString::fromLatin1(output));
    const auto total = match.captured(2).toDouble();
    bool ok = false;
    const auto downloaded = match.captured(1).toDouble(&ok);
    return ok && total > 0 ? qBound(0, qRound(100 * downloaded / total), 100) : -1;
}

QString Worker::run(QStringList arguments, bool privileged, int timeout, const Progress &downloadProgress, const Progress &onSystemInventory)
{
    require(QFileInfo(waydroid).isExecutable(), u"Install Waydroid and waydroid-openrc first."_s);
    QProcess process;
    // Waydroid prints carriage-return progress without flushing when stdout is a pipe.
    QFile terminal;
    if (downloadProgress) {
        const int fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) {
            if (!terminal.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
                ::close(fd);
            } else {
                char path[128];
                if (!grantpt(fd) && !unlockpt(fd) && !ptsname_r(fd, path, sizeof(path)))
                    process.setStandardOutputFile(QString::fromLocal8Bit(path), QIODevice::Append);
            }
        }
    }
    if (privileged) {
        const auto helper = u"/usr/libexec/maui-settings-waydroid"_s;
        if (arguments.value(0) == u"init"_s && QFileInfo::exists(u"/var/lib/waydroid/waydroid.cfg"_s)
            && QFileInfo(helper).isExecutable())
            arguments = QStringList{helper, u"install"_s, arguments.last()};
        else
            arguments.prepend(waydroid);
    }
    process.start(privileged ? u"/usr/bin/pkexec"_s : waydroid, arguments);
    QElapsedTimer timer;
    timer.start();
    if (onSystemInventory) {
        QByteArray inventory;
        while (!inventory.endsWith("inventory-ready\n")) {
            if (QThread::currentThread()->isInterruptionRequested() || timer.elapsed() >= timeout
                || process.state() == QProcess::NotRunning)
                throw u"Could not read Android system packages"_s;
            process.waitForReadyRead(250);
            inventory += process.readAllStandardOutput();
        }
        onSystemInventory(QString::fromUtf8(inventory));
        process.write("verify\n");
        process.closeWriteChannel();
        timer.restart();
    }
    QByteArray diagnosticsBuffer;
    QByteArray line;
    int previous = -1;
    while (!process.waitForFinished(250)) {
        if (downloadProgress) {
            const auto log = process.readAllStandardError();
            diagnosticsBuffer.append(log);
            if (log.contains("Validating ") || log.contains("Extracting to ")) {
                previous = -1;
                line.clear();
                downloadProgress(u"init"_s);
            }
            QByteArray chunk = process.readAllStandardOutput();
            char buffer[4096];
            while (terminal.isOpen()) {
                const auto n = ::read(terminal.handle(), buffer, sizeof(buffer));
                if (n <= 0)
                    break;
                chunk.append(buffer, n);
            }
            if (!chunk.isEmpty()) {
                line.append(chunk);
                line = line.mid(line.lastIndexOf('\r') + 1).right(512);
                const int percent = imageDownloadPercent(line);
                if (percent >= 0 && percent != previous) {
                    previous = percent;
                    downloadProgress(u"init:"_s + QString::number(percent));
                }
            }
        }
        if (process.error() != QProcess::Timedout || timer.elapsed() >= timeout
            || QThread::currentThread()->isInterruptionRequested()) {
            process.kill();
            throw process.errorString();
        }
    }
    const auto diagnostics = QString::fromUtf8(diagnosticsBuffer + process.readAllStandardError()).trimmed();
    static const QRegularExpression failure(u"Failed to|session is stopped|Failed with code"_s);
    require(process.exitStatus() == QProcess::NormalExit && !process.exitCode()
            && !failure.match(diagnostics).hasMatch(),
            diagnostics.isEmpty() ? u"Waydroid command failed"_s : diagnostics);
    const auto output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    if (arguments.value(0) == u"app"_s && arguments.value(1) == u"launch"_s) {
        const auto log = (diagnostics + u'\n' + output).trimmed();
        static const QRegularExpression launchError(
            u"Sending reply failed|Failed with code|Failed to access IPlatform|Service Manager never appeared|container is not listening"_s,
            QRegularExpression::CaseInsensitiveOption);
        require(!launchError.match(log).hasMatch(), log);
    }
    return output;
}

QString Worker::imageType() const
{
    const QSettings config(u"/var/lib/waydroid/waydroid.cfg"_s, QSettings::IniFormat);
    const auto ota = config.value(u"waydroid/system_ota"_s).toString();
    const QSettings channels(u"/usr/share/waydroid-extra/channels.cfg"_s, QSettings::IniFormat);
    const QSettings preference(u"/etc/maui-settings/waydroid.conf"_s, QSettings::IniFormat);
    const auto fallback = preference.value(u"waydroid/image"_s, channels.value(u"channels/system_type"_s));
    const auto type = ota.isEmpty() ? fallback.toString() : QFileInfo(ota).baseName();
    return type == u"GAPPS"_s || type == u"FOSS"_s ? type : u"VANILLA"_s;
}

bool Worker::hasData()
{
    return QFileInfo(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/waydroid/data"_s).isDir();
}

bool Worker::initialized()
{
    const auto config = u"/var/lib/waydroid/waydroid.cfg"_s;
    if (!QFileInfo(config).isFile() || !QFileInfo(u"/var/lib/waydroid/rootfs"_s).isDir())
        return false;
    const QSettings settings(config, QSettings::IniFormat);
    const QDir images(settings.value(u"waydroid/images_path"_s, u"/var/lib/waydroid/images"_s).toString());
    return QFileInfo(images, u"system.img"_s).size() > 0 && QFileInfo(images, u"vendor.img"_s).size() > 0;
}

void Worker::startSession()
{
    QProcess session;
    session.setProgram(waydroid);
    session.setArguments({u"session"_s, u"start"_s});
    session.setStandardInputFile(QProcess::nullDevice());
    session.setStandardOutputFile(QProcess::nullDevice());
    session.setStandardErrorFile(QProcess::nullDevice());
    require(session.startDetached(), u"Cannot start the Waydroid session"_s);
}

void Worker::ready(const Progress &progress)
{
    const bool setup = !initialized();
    if (setup) {
        progress(u"init"_s);
        run({u"init"_s, u"-s"_s, imageType()}, true, 3600000, progress);
        require(initialized(), u"Waydroid image initialization failed"_s);
    }
    progress(setup ? u"setup-start"_s : u"start"_s);
    if (!run({u"status"_s}).contains(QRegularExpression(u"Session:\\s+RUNNING"_s))) {
        startSession();
    }
    for (int attempt = 0; attempt < 60 && !QThread::currentThread()->isInterruptionRequested(); ++attempt) {
        try {
            if (run({u"prop"_s, u"get"_s, u"sys.boot_completed"_s}, false, 5000) == u"1"_s) {
                if (setup)
                    progress(u"setup-ready"_s);
                return;
            }
        } catch (const QString &) {
            // The Android property service may still be starting.
        }
        QThread::sleep(1);
    }
    throw u"Android did not start. Check waydroid-openrc and your Wayland session."_s;
}

static QSet<QString> launcherPackages(const QString &apps)
{
    QSet<QString> packages;
    const auto prefix = u"packageName: "_s;
    QString package;
    for (const auto &line : apps.split(u'\n')) {
        if (line.startsWith(prefix))
            package = line.mid(prefix.size()).trimmed();
        else if (!package.isEmpty() && line.trimmed() == u"android.intent.category.LAUNCHER"_s)
            packages.insert(package);
    }
    return packages;
}

bool Worker::waitForLauncher(const QString &key)
{
    QDeadlineTimer deadline(10000);
    while (!deadline.hasExpired() && !QThread::currentThread()->isInterruptionRequested()) {
        try {
            const auto apps = run({u"app"_s, u"list"_s}, false, qMin<qint64>(3000, deadline.remainingTime()));
            if (launcherPackages(apps).contains(key))
                return true;
        } catch (const QString &) {
            // The platform service may still be registering the launcher.
        }
        QThread::msleep(qMin<qint64>(500, deadline.remainingTime()));
    }
    return false;
}

std::optional<bool> Worker::hasWindow(const QString &key)
{
    if (qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
        return std::nullopt;

    QProcess clients;
    clients.start(u"/usr/bin/hyprctl"_s, {u"-j"_s, u"clients"_s});
    if (!clients.waitForFinished(1000) || clients.exitStatus() != QProcess::NormalExit || clients.exitCode())
        return std::nullopt;

    const auto windows = QJsonDocument::fromJson(clients.readAllStandardOutput());
    if (!windows.isArray())
        return std::nullopt;

    const auto desktopId = u"waydroid."_s + key;
    bool sharedWindow = false;
    for (const auto &value : windows.array()) {
        const auto window = value.toObject();
        if (!window["mapped"].toBool())
            continue;
        for (const auto &field : {"class", "initialClass"}) {
            const auto id = window[field].toString();
            if (id == desktopId || id == key)
                return true;
            if (id.compare(u"waydroid"_s, Qt::CaseInsensitive) == 0)
                sharedWindow = true;
        }
    }
    // A shared Android window cannot tell us which activity is visible.
    if (sharedWindow)
        return std::nullopt;
    return false;
}

void Worker::manage(const QString &action, const Source &source, const QVariantMap &app,
            const QString &statePath, QJsonObject &state, const Progress &progress)
{
    const QString key = app.value(u"identifier"_s).toString();
    require(action == u"sync"_s || packageName.match(key).hasMatch(), u"Invalid application"_s);
    auto system = state["system"].toObject();
    if (action != u"sync"_s)
        require(!system.contains(key), u"Waydroid system applications cannot be managed."_s);
    const auto owner = state["sources"][key].toString();
    if (action == u"update"_s || action == u"install"_s)
        require(owner.isEmpty() ? action == u"install"_s && !state["installed"].toObject().contains(key) : owner == source.name,
                u"Use the original repository to update this application."_s);
    if (action == u"launch"_s) {
        const QStringList command{u"app"_s, u"launch"_s, key};
        static const QRegularExpression stopped(u"Session:\\s+STOPPED"_s);
        static const QRegularExpression frozen(u"Container:\\s+FROZEN"_s);
        static const QRegularExpression transient(
            u"Sending reply failed|Failed to access IPlatform|Service Manager never appeared|container is not listening|session is stopped"_s,
            QRegularExpression::CaseInsensitiveOption);
        bool retriedMissingWindow = false;
        for (int attempt = 0; attempt < 3; ++attempt) {
            // A running Waydroid session can still be booting Android.
            ready(progress);
            if (!owner.isEmpty())
                require(waitForLauncher(key), u"Waydroid did not publish a launcher for "_s + key);
            // The first window may have appeared during the retry's readiness checks.
            if (retriedMissingWindow && hasWindow(key).value_or(true))
                return;
            try {
                run(command);
            } catch (const QString &error) {
                if (attempt == 2 || !transient.match(error).hasMatch())
                    throw;
                QThread::msleep(500);
                continue;
            }
            // A successful CLI exit can still leave the container suspended.
            QThread::msleep(500);
            const auto status = run({u"status"_s});
            if (frozen.match(status).hasMatch() || stopped.match(status).hasMatch())
                continue;

            // A running container does not confirm that Android opened the activity.
            QDeadlineTimer deadline(4000);
            while (!QThread::currentThread()->isInterruptionRequested()) {
                const auto mapped = hasWindow(key);
                if (!mapped.has_value() || *mapped)
                    return;
                if (deadline.hasExpired())
                    break;
                QThread::msleep(qMin<qint64>(250, deadline.remainingTime()));
            }
            if (QThread::currentThread()->isInterruptionRequested())
                throw u"No Waydroid window appeared for "_s + key;
            if (retriedMissingWindow || attempt == 2) {
                progress(u"launch-unconfirmed"_s);
                return;
            }
            retriedMissingWindow = true;
        }
        throw u"Waydroid stayed suspended after launching "_s + key;
    }
    if (action == u"remove"_s)
        require(initialized(), u"Waydroid is not initialized"_s);
    ready(progress);
    const bool installing = action == u"install"_s || action == u"update"_s;
    const bool checkSystem = installing && system.isEmpty();
    if (!installing && (system.isEmpty() || action == u"sync"_s)) {
        system = versions(run({u"shell"_s, u"--"_s, u"pm"_s, u"list"_s, u"packages"_s,
                               u"-s"_s, u"--show-versioncode"_s}, true));
        if (action != u"sync"_s && system.contains(key)) {
            state.insert("system", system);
            require(QDir().mkpath(QFileInfo(statePath).absolutePath()), u"Cannot create Android state directory"_s);
            save(statePath, QJsonDocument(state).toJson(QJsonDocument::Compact));
            return;
        }
    }
    if (action == u"remove"_s) {
        progress(action);
        try {
            const auto reply = run({u"shell"_s, u"--"_s, u"pm"_s, u"uninstall"_s, key}, true).trimmed();
            require(reply == u"Success"_s, reply.isEmpty() ? u"Android did not confirm removal."_s : reply);
        } catch (const QString &error) {
            // An app removed outside AppFinder can still be present in our cache.
            if (!error.contains(u"Failure [DELETE_FAILED_INTERNAL_ERROR]"_s))
                throw;
            const auto packages = versions(run({u"shell"_s, u"--"_s, u"pm"_s, u"list"_s, u"packages"_s,
                                                u"--show-versioncode"_s}, true));
            if (packages.contains(key))
                throw;
        }
        for (const auto &field : {u"installed"_s, u"sources"_s, u"pendingLaunchers"_s, u"versionNames"_s}) {
            auto entries = state.value(field).toObject();
            entries.remove(key);
            state.insert(field, entries);
        }
        auto launchers = state.value("launchers").toVariant().toStringList();
        launchers.removeAll(u"waydroid."_s + key + u".desktop"_s);
        state.insert("launchers", QJsonArray::fromStringList(launchers));
        save(statePath, QJsonDocument(state).toJson(QJsonDocument::Compact));
        return;
    }
    const int sdk = run({u"prop"_s, u"get"_s, u"ro.build.version.sdk"_s}).toInt();
    const auto abis = run({u"prop"_s, u"get"_s, u"ro.product.cpu.abilist"_s}).split(u',', Qt::SkipEmptyParts);
    require(sdk > 0 && !abis.isEmpty(), u"Could not identify Waydroid's Android version and CPU"_s);
    Progress onSystemInventory;
    bool submitted = false;
    qint64 code = 0;
    if (installing) {
        const auto pkg = repository(source, false).value(key).toObject();
        const auto selected = release(pkg, sdk, abis);
        const auto file = selected["file"].toObject();
        require(!selected.isEmpty() && file["sha256"].toString() == app.value(u"digest"_s).toString(),
                u"The compatible release changed."_s);
        code = selected["manifest"]["versionCode"].toInteger();
        const auto install = [&, file] {
            QTemporaryDir temp;
            require(temp.isValid(), temp.errorString());
            const auto apk = temp.filePath(u"base.apk"_s);
            progress(u"download"_s);
            downloadFile(source, file, apk);
            progress(u"install"_s);
            run({u"app"_s, u"install"_s, apk}, false, 180000);
            submitted = true;
            progress(u"versions"_s);
        };
        if (checkSystem) {
            onSystemInventory = [&, install](const QString &inventory) {
                system = versions(inventory);
                require(!system.contains(key), u"Waydroid system applications cannot be managed."_s);
                install();
            };
        } else {
            install();
        }
    } else {
        progress(u"versions"_s);
    }

    QJsonObject installed;
    auto versionNames = state.value("versionNames").toObject();
    try {
        // Poll inside one authorized shell while Android publishes the installed version.
        QStringList query{u"shell"_s, u"--"_s, u"sh"_s, u"-c"_s};
        if (installing) {
            // Keep the same authorization across the inventory and the unprivileged install.
            const auto preflight = checkSystem ? uR"(pm list packages -s --show-versioncode || exit 1
echo inventory-ready
read -r phase && [ "$phase" = verify ] || exit 1
)"_s : QString();
            query << preflight + uR"(remaining=30
while true; do
    packages=$(pm list packages -3 --show-versioncode) || exit 1
    printf '%s\n' "$packages" | grep -Fxq "package:$1 versionCode:$2" && break
    [ "$remaining" -gt 0 ] || break
    sleep 1
    remaining=$((remaining - 1))
done
printf '%s\n' "$packages" && echo complete)"_s << u"sh"_s << key << QString::number(code);
        } else {
            query << uR"(pm list packages -3 --show-versioncode || exit 1
dumpsys package packages | sed -n '/^  Package \[/p; /^    versionName=/p'
echo complete)"_s;
        }
        // Waydroid does not forward the shell exit code, and the list may be empty.
        const auto output = run(query, true, 90000, {}, onSystemInventory);
        require(output.endsWith(u"complete"_s), u"Could not read installed Android versions"_s);
        installed = parsePackages(output);
        if (!installing) {
            versionNames = QJsonObject();
            static const QRegularExpression names(uR"(^  Package \[([^\]]+)\][^\n]*\n    versionName=([^\n]+))"_s,
                                                  QRegularExpression::MultilineOption);
            auto matches = names.globalMatch(output);
            while (matches.hasNext()) {
                const auto match = matches.next();
                if (installed.contains(match.captured(1)) && match.captured(2) != u"null"_s)
                    versionNames.insert(match.captured(1), match.captured(2).trimmed());
            }
        }
    } catch (const QString &) {
        if (!submitted)
            throw;
        throw u"Request sent to Android. Could not verify the result."_s;
    }
    auto owners = state.value("sources").toObject();
    auto pending = state.value("pendingLaunchers").toObject();
    if (installing) {
        if (action == u"update"_s && installed.value(key).toInteger(-1) != code)
            throw u"Android did not confirm the requested version for %1 (expected %2, reported %3)."_s
                .arg(key).arg(code).arg(installed.contains(key) ? QString::number(installed.value(key).toInteger()) : u"missing"_s);
        require(installed.value(key).toInteger(-1) == code, u"Android did not confirm the requested version."_s);
        versionNames.remove(key);
        owners.insert(key, source.name);
        // Package Manager can see a new APK before Waydroid publishes its launcher.
        // Apps without a launcher are still valid installations.
        if (action == u"install"_s || pending.contains(key)) {
            if (waitForLauncher(key))
                pending.remove(key);
            else
                pending.insert(key, true);
        }
    } else if (action == u"sync"_s && !pending.isEmpty()) {
        try {
            const auto launchers = launcherPackages(run({u"app"_s, u"list"_s}, false, 3000));
            for (const auto &name : launchers)
                pending.remove(name);
        } catch (const QString &) {
            // Keep unverified launchers pending until the next refresh.
        }
    }
    for (const auto &name : pending.keys()) {
        if (!installed.contains(name))
            pending.remove(name);
    }
    for (const auto &name : owners.keys()) {
        if (!installed.contains(name))
            owners.remove(name);
    }
    for (const auto &name : versionNames.keys()) {
        if (!installed.contains(name) || (installing && installed.value(name) != state.value("installed").toObject().value(name)))
            versionNames.remove(name);
    }
    state = {{"versionNames", versionNames}, {"launchers", QJsonArray::fromStringList(exportedLaunchers())},
             {"installed", installed}, {"system", system}, {"sdk", sdk}, {"abis", QJsonArray::fromStringList(abis)},
             {"lastSync", QDateTime::currentSecsSinceEpoch()}, {"sources", owners}, {"pendingLaunchers", pending}};
    require(QDir().mkpath(QFileInfo(statePath).absolutePath()), u"Cannot create Android state directory"_s);
    save(statePath, QJsonDocument(state).toJson(QJsonDocument::Compact));
}

Result Worker::execute(const QString &action, bool izzy, const QVariantMap &app, const Progress &progress)
{
    try {
        const auto path = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/appfinder/android.json"_s;
        auto state = QFileInfo::exists(path) ? object(read(path)) : QJsonObject();
        // Removing images preserves apps, but resetting Android removes the user data directory.
        if (!state.isEmpty() && !hasData()) {
            state = QJsonObject();
            save(path, QByteArrayLiteral("{}"));
        }
        if (action == u"installed"_s) {
            if (initialized() && state.value("launchers").toArray() != QJsonArray::fromStringList(exportedLaunchers()))
                manage(u"sync"_s, sources[izzy ? 1 : 0], {}, path, state, progress);
            return catalog(izzy, false, state, progress);
        }
        if (action == u"refresh"_s && (initialized() || state["lastSync"].toInteger() > 0))
            manage(u"sync"_s, sources[izzy ? 1 : 0], {}, path, state, progress);
        if (action != u"browse"_s && action != u"refresh"_s) {
            require(QStringList{u"sync"_s, u"launch"_s, u"install"_s, u"update"_s, u"remove"_s}.contains(action),
                    u"Unknown Android action"_s);
            const auto name = app.value(u"source"_s).toString();
            const auto &source = sources[izzy ? 1 : 0];
            const bool installedAction = (action == u"launch"_s || action == u"remove"_s)
                && name == u"Waydroid"_s && state["installed"].toObject().contains(app.value(u"identifier"_s).toString())
                && !state["system"].toObject().isEmpty();
            require(action == u"sync"_s || name == source.name || installedAction,
                    u"Invalid application source"_s);
            if (action == u"launch"_s && !initialized()) {
                manage(u"sync"_s, source, {}, path, state, progress);
                if (!state["installed"].toObject().contains(app.value(u"identifier"_s).toString())) {
                    auto result = catalog(izzy, false, state, progress);
                    if (!result.error.isEmpty())
                        return {{}, result.error};
                    result.error = u"Application is no longer installed after Waydroid setup."_s;
                    return result;
                }
            }
            manage(action, source, app, path, state, progress);
            if (action == u"launch"_s)
                return {};
        }
        return catalog(izzy, action == u"refresh"_s, state, progress);
    } catch (const QString &error) {
        return {{}, error};
    }
}
}
