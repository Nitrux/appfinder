/*
 * SPDX-License-Identifier: BSD-3-Clause
 * Copyright 2025-2026 Nitrux Latinoamericana S.C.
 */

#include <QApplication>
#include <cstdlib>
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QNetworkRequest>
#include <QQmlApplicationEngine>
#include <QQmlNetworkAccessManagerFactory>
#include <QSurfaceFormat>
#include <QStandardPaths>
#include <QUrl>
#include <QQmlContext>

#include <MauiKit4/Core/mauiapp.h>
#include <KAboutData>
#include <KLocalizedString>
#include <KLocalizedQmlContext>

#include "controllers/androidbackend.h"
#include "helpers/androidartwork.h"
#include "controllers/apphubbackend.h"

namespace {

class CachedNetworkAccessManager final : public QNetworkAccessManager
{
public:
    explicit CachedNetworkAccessManager(QObject *parent = nullptr)
        : QNetworkAccessManager(parent)
    {
        auto *diskCache = new QNetworkDiskCache(this);
        diskCache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                     + QStringLiteral("/qml-network"));
        setCache(diskCache);
    }

protected:
    QNetworkReply *createRequest(Operation operation,
                                 const QNetworkRequest &request,
                                 QIODevice *outgoingData = nullptr) override
    {
        QNetworkRequest cachedRequest(request);
        const QUrl url = cachedRequest.url();
        if (operation == GetOperation
            && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"))
            && url.path().contains(QLatin1String("/screenshots/"))) {
            cachedRequest.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                                       QNetworkRequest::PreferCache);
            cachedRequest.setAttribute(QNetworkRequest::CacheSaveControlAttribute, true);
        }

        return QNetworkAccessManager::createRequest(operation, cachedRequest, outgoingData);
    }
};

class CachedNetworkAccessManagerFactory final : public QQmlNetworkAccessManagerFactory
{
public:
    QNetworkAccessManager *create(QObject *parent) override
    {
        return new CachedNetworkAccessManager(parent);
    }
};

bool portalDesktopFileIsAvailable()
{
    return !QStandardPaths::locate(QStandardPaths::ApplicationsLocation,
                                   QStringLiteral("org.nitrux.appfinder.desktop"))
                .isEmpty();
}

static bool isLiveSession()
{
    QFile commandLine(QStringLiteral("/proc/cmdline"));
    if (commandLine.open(QIODevice::ReadOnly)
        && commandLine.readAll().simplified().split(' ').contains(QByteArrayLiteral("boot=casper")))
        return true;

    const QStringList directories {
        QStringLiteral("/cdrom/casper"),
        QStringLiteral("/run/live/medium/casper"),
        QStringLiteral("/run/initramfs/live/casper")
    };
    for (const QString &directory : directories) {
        const QDir dir(directory);
        if (!dir.entryList({QStringLiteral("*.squashfs"), QStringLiteral("*.dwarfs")},
                           QDir::Files).isEmpty())
            return true;
    }
    return false;
}

} // namespace

int main(int argc, char *argv[])
{
    // The host portal requires the matching installed desktop entry.
    if (!portalDesktopFileIsAvailable())
        qputenv("QT_NO_XDG_DESKTOP_PORTAL", "1");

    QSurfaceFormat format;
    format.setAlphaBufferSize(8);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("appfinder"));
    application.setDesktopFileName(QStringLiteral("org.nitrux.appfinder"));
    application.setOrganizationName(QStringLiteral("Nitrux"));
    application.setWindowIcon(QIcon::fromTheme(QStringLiteral("nx-software-center")));

    KLocalizedString::setApplicationDomain(QByteArrayLiteral("appfinder"));

    KAboutData about(QStringLiteral("appfinder"),
                     i18n("AppFinder"),
                     QStringLiteral("0.0.2"),
                     i18n("Software management for Nitrux."),
                     KAboutLicense::BSD_3_Clause,
                     i18n("© %1 Made by Nitrux | Built with MauiKit", QString::number(QDate::currentDate().year())),
                     QString::fromUtf8(GIT_BRANCH) + QStringLiteral("/") + QString::fromUtf8(GIT_COMMIT_HASH));
    about.addAuthor(QStringLiteral("Uri Herrera"), i18n("Developer"), QStringLiteral("uri_herrera@nxos.org"));
    about.setHomepage(QStringLiteral("https://nxos.org"));
    about.setProductName(QByteArrayLiteral("nitrux/appfinder"));
    about.setBugAddress(QByteArrayLiteral("https://github.com/Nitrux/appfinder/issues"));
    about.setOrganizationDomain(QByteArrayLiteral("org.nitrux.appfinder"));
    about.setDesktopFileName(QByteArrayLiteral("org.nitrux.appfinder"));
    about.setProgramLogo(application.windowIcon());
    KAboutData::setApplicationData(about);

    MauiApp::instance()->setIconName(QStringLiteral("nx-software-center"));

    AndroidBackend android;
    AppHubBackend backend;
    CachedNetworkAccessManagerFactory networkAccessManagerFactory;
    QQmlApplicationEngine engine;
    auto *artwork = new AndroidArtwork(AppHubBackend::featuredIconAccent);
    engine.addImageProvider(QStringLiteral("android"), artwork);
    engine.rootContext()->setContextProperty(QStringLiteral("androidArtwork"), artwork);
    engine.setNetworkAccessManagerFactory(&networkAccessManagerFactory);
    engine.rootContext()->setContextObject(new KLocalizedQmlContext(&engine));
    engine.rootContext()->setContextProperty(QStringLiteral("appHub"), &backend);
    engine.rootContext()->setContextProperty(QStringLiteral("liveSession"), isLiveSession());
    engine.rootContext()->setContextProperty(QStringLiteral("androidApps"), &android);
    const QStringList arguments = application.arguments();
    engine.rootContext()->setContextProperty(QStringLiteral("openDistroboxView"),
                                             arguments.size() == 2 && arguments.at(1) == QLatin1String("--distrobox"));
    QVariantMap flatpakRef;
    if (arguments.size() == 2 && (arguments.at(1).endsWith(QLatin1String(".flatpakref"), Qt::CaseInsensitive)
                                  || arguments.at(1).endsWith(QLatin1String(".flatpakrepo"), Qt::CaseInsensitive)))
        flatpakRef = backend.prepareFlatpakFile(QUrl::fromLocalFile(arguments.at(1)));
    engine.rootContext()->setContextProperty(QStringLiteral("openedFlatpakRef"), flatpakRef);
    const QUrl url(QStringLiteral("qrc:/org/nitrux/appfinder/main.qml"));
    engine.load(url);

    if (engine.rootObjects().isEmpty())
        return EXIT_FAILURE;

    return application.exec();
}
