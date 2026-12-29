// SPDX-License-Identifier: BSD-3-Clause
#include "../src/helpers/android.h"

#include <QJsonArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QUrl>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

static QJsonObject version(int code, QString abi = {}, int sdk = 23)
{
    const QJsonObject manifest{{"versionCode", code}, {"usesSdk", QJsonObject{{"minSdkVersion", sdk}}},
                               {"nativecode", abi.isEmpty() ? QJsonArray{} : QJsonArray{abi}}};
    return {{"manifest", manifest}, {"file", QJsonObject{{"name", "/example.apk"}, {"sha256", "digest"}}}};
}

class FakeWorker final : public Android::Worker
{
public:
    QStringList calls;
    QStringList stages;
    QJsonObject metadata;
    QJsonObject releases{{"stable", version(2, u"x86_64"_s)}};
    bool configured = false;
    bool running = false;
    bool frozen = false;
    int bootChecksBeforeReady = 0;
    int launchFailures = 0;
    int ignoredLaunches = 0;
    int missingWindows = 0;
    int delayedWindowChecks = 0;

    std::optional<bool> hasWindow(const QString &) override
    {
        if (calls.count("app launch net.example") <= missingWindows)
            return false;
        if (delayedWindowChecks > 0) {
            --delayedWindowChecks;
            return false;
        }
        return true;
    }

    int launcherChecksBeforeReady = 0;
    bool authorized = true;
    bool trusted = true;
    int installed = 0;
    int requested = 2;
    int versionChecks = 0;
    bool systemApp = false;
    QString versionInfo;
    QString uninstallReply = u"Success"_s;

    Android::Result request(const QString &action, bool izzy = false, const QString &source = u"F-Droid"_s,
                            const QString &digest = u"digest"_s)
    {
        return execute(action, izzy, {{"source", source}, {"identifier", "net.example"}, {"digest", digest}},
                       [this](const QString &stage) { stages << stage; });
    }

    QJsonObject repository(const Android::Source &source, bool) override
    {
        calls << source.name;
        if (!trusted)
            throw u"Bad signature"_s;
        return {{"net.example", QJsonObject{{"metadata", metadata}, {"versions", releases}}}};
    }

    void downloadFile(const Android::Source &, const QJsonObject &, const QString &) override
    {
        calls << u"download"_s;
    }

    QString variant = u"VANILLA"_s;
    QString imageType() const override { return variant; }
    bool initialized() override { return configured; }
    void startSession() override { running = true; calls << u"session start"_s; }

    QString run(QStringList args, bool privileged, int, const Android::Progress &progress,
                const Android::Progress &onSystemInventory) override
    {
        const auto command = args.join(u' ');
        calls << command;
        if (privileged && command == u"init -s "_s + variant) {
            if (!authorized)
                throw u"Authorization cancelled"_s;
            progress(u"init:25"_s);
            configured = true;
        } else if (command == u"status"_s)
            return frozen ? u"Session:\tRUNNING\nContainer:\tFROZEN"_s
                          : running ? u"Session: RUNNING"_s : u"Session: STOPPED"_s;
        else if (command == u"prop get sys.boot_completed"_s) {
            if (bootChecksBeforeReady > 0) {
                --bootChecksBeforeReady;
                return u"0"_s;
            }
            return u"1"_s;
        } else if (command == u"prop get ro.build.version.sdk"_s)
            return u"33"_s;
        else if (command == u"prop get ro.product.cpu.abilist"_s)
            return u"x86_64,x86"_s;
        else if (privileged && command == u"shell -- pm list packages -s --show-versioncode"_s)
            return u"package:android versionCode:33\n"_s + (systemApp ? u"package:net.example versionCode:1"_s : QString());
        else if (privileged && (command.startsWith(u"shell -- sh -c pm list packages -3 --show-versioncode"_s)
                               || (args.value(3).contains(u"remaining=30"_s) && args.value(5) == u"net.example"_s
                                   && args.value(6) == QString::number(releases.contains("new") ? 3 : 2)))) {
            ++versionChecks;
            if (!authorized)
                throw u"Authorization cancelled"_s;
            if (onSystemInventory)
                onSystemInventory(u"package:android versionCode:33\n"_s + (systemApp ? u"package:net.example versionCode:1"_s : QString()));
            return (installed && !systemApp ? u"package:net.example versionCode:%1\n"_s.arg(installed) : QString())
                + versionInfo + u"complete"_s;
        } else if (privileged && command == u"shell -- pm list packages --show-versioncode"_s) {
            if (!authorized)
                throw u"Authorization cancelled"_s;
            return u"package:android versionCode:33\n"_s
                + (installed ? u"package:net.example versionCode:%1"_s.arg(installed) : QString());
        } else if (!privileged && command.startsWith(u"app install "_s))
            installed = requested;
        else if (privileged && command == u"shell -- pm uninstall net.example"_s) {
            if (!authorized)
                throw u"Authorization cancelled"_s;
            if (uninstallReply.trimmed() == u"Success"_s)
                installed = 0;
            return uninstallReply;
        } else if (!privileged && command == u"app list"_s) {
            if (launcherChecksBeforeReady > 0) {
                if (--launcherChecksBeforeReady == 2)
                    throw u"Failed to access IPlatform service"_s;
                return u"packageName: net.example\ncategories:\n\tandroid.intent.category.DEFAULT\n"
                       "Name: Other\npackageName: net.example.other\ncategories:\n\tandroid.intent.category.LAUNCHER"_s;
            }
            return u"packageName: net.example\ncategories:\n\tandroid.intent.category.LAUNCHER"_s;
        } else if (!privileged && command == u"app launch net.example"_s) {
            if (launchFailures > 0) {
                --launchFailures;
                throw u"[00:09:33] Sending reply failed"_s;
            }
            frozen = ignoredLaunches > 0;
            if (frozen)
                --ignoredLaunches;
        } else
            throw u"Unexpected command: "_s + command;
        return {};
    }
};

class AndroidTest : public QObject
{
    Q_OBJECT
private:
    QTemporaryDir data;

private slots:
    void initTestCase()
    {
        QVERIFY(data.isValid());
        qputenv("XDG_DATA_HOME", data.path().toUtf8());
    }

    void init()
    {
        QVERIFY(QDir().mkpath(data.filePath(u"waydroid/data"_s)));
        QFile::remove(data.filePath(u"appfinder/android.json"_s));
    }

    void artworkIdentity()
    {
        FakeWorker worker;
        const auto first = QString(64, u'a');
        const auto second = QString(64, u'b');
        QJsonObject file{{"name", "/net.example/en-US/icon.png"}, {"size", 123}, {"sha256", first}};
        worker.metadata.insert("icon", QJsonObject{{"en-US", file}});
        worker.metadata.insert("screenshots", QJsonObject{{"phone", QJsonObject{{"en-US", QJsonArray{file}}}}});
        const auto app = worker.request(u"browse"_s).rows.value(0).toMap();
        const auto icon = app["iconUrl"].toString();
        QVERIFY(icon.startsWith(u"image://android/icon/"_s + first + u"/123/"_s));
        QVERIFY(app["screenshots"].toStringList().value(0).startsWith(u"image://android/shot/"_s + first + u"/123/"_s));
        QCOMPARE(worker.request(u"browse"_s).rows.value(0).toMap()["iconUrl"].toString(), icon);

        file.insert("sha256", second);
        worker.metadata.insert("icon", QJsonObject{{"en-US", file}});
        QVERIFY(worker.request(u"browse"_s).rows.value(0).toMap()["iconUrl"].toString().contains(second));
        file.remove("sha256");
        worker.metadata.insert("icon", QJsonObject{{"en-US", file}});
        QVERIFY(worker.request(u"browse"_s).rows.value(0).toMap()["iconUrl"].toString().isEmpty());
    }

    void catalogText()
    {
        FakeWorker worker;
        worker.metadata = {{"description", QJsonObject{{"en-US", "Intro & text\n\nFEATURES\n- One\n- Two"}}},
                           {"changelog", "https://example.org/changes"}};
        auto latest = version(2);
        latest.insert("added", 1700000000000LL);
        latest.insert("whatsNew", QJsonObject{{"en-US", "<p><b>Fix</b> &amp; test<img src='file:///test'></p>"}});
        auto older = version(1);
        older.insert("whatsNew", QJsonObject{{"en-US", "Previous"}});
        worker.releases = {{"stable", latest}, {"duplicate", latest}, {"old", older}};
        const auto app = worker.request(u"browse"_s).rows.value(0).toMap();
        QCOMPARE(app["description"].toString(), u"<p>Intro &amp; text</p><p><b>FEATURES</b></p><ul><li>One</li><li>Two</li></ul>"_s);
        QCOMPARE(app["changelog"].toString(), u"https://example.org/changes"_s);
        const auto releases = app["releases"].toList();
        QCOMPARE(releases.size(), 2);
        const auto first = releases.first().toMap();
        QCOMPARE(first["timestamp"].toLongLong(), 1700000000LL);
        QCOMPARE(first["description"].toString(), u"<p><b>Fix</b> &amp; test</p>"_s);
        worker.metadata.insert("changelog", "file:///test");
        QVERIFY(worker.request(u"browse"_s).rows.value(0).toMap()["changelog"].toString().isEmpty());
    }

    void stableCompatibleRelease()
    {
        auto beta = version(5);
        beta.insert("releaseChannels", QJsonArray{"Beta"});
        auto vulnerable = version(6);
        vulnerable.insert("antiFeatures", QJsonObject{{"KnownVuln", QJsonObject{}}});
        auto split = version(7);
        split.insert("file", QJsonObject{{"name", "/bundle.apks"}});
        const QJsonObject options{{"universal", version(1)}, {"native", version(2, u"x86_64"_s)},
                                  {"arm", version(3, u"arm64-v8a"_s)}, {"new", version(4, {}, 35)},
                                  {"beta", beta}, {"unsafe", vulnerable}, {"bundle", split}};
        const auto selected = Android::release({{"versions", options}}, 33, {u"x86_64"_s});
        QCOMPARE(selected["manifest"]["versionCode"].toInt(), 2);
    }

    void separateRepositories()
    {
        FakeWorker worker;
        QCOMPARE(worker.request("browse").rows.size(), 1);
        QCOMPARE(worker.calls, QStringList{"F-Droid"});
        worker.calls.clear();
        QCOMPARE(worker.request("browse", true).rows.first().toMap().value("source").toString(), "IzzyOnDroid");
        QCOMPARE(worker.calls, QStringList{"IzzyOnDroid"});
        QVERIFY(!worker.request("install", true, "F-Droid").error.isEmpty());
        QVERIFY(!worker.request("install", false, "IzzyOnDroid").error.isEmpty());
        const auto result = worker.request("install", true, "IzzyOnDroid");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.rows.first().toMap().value("source").toString(), "IzzyOnDroid");
    }

    void sharedInstallation()
    {
        for (const bool izzy : {false, true}) {
            FakeWorker worker;
            const auto owner = izzy ? u"IzzyOnDroid"_s : u"F-Droid"_s;
            const auto other = izzy ? u"F-Droid"_s : u"IzzyOnDroid"_s;
            QVERIFY(worker.request("install", izzy, owner).error.isEmpty());
            worker.releases.insert("new", version(3));
            const auto alternate = worker.request("browse", !izzy).rows.value(0).toMap();
            QCOMPARE(alternate["source"].toString(), other);
            QVERIFY(alternate["installed"].toBool());
            QVERIFY(!alternate["update"].toBool());
            QCOMPARE(alternate["actionText"].toString(), "Remove");
            QVERIFY(!worker.request("update", !izzy, other).error.isEmpty());
            QVERIFY(!worker.request("install", !izzy, other).error.isEmpty());
            QCOMPARE(worker.calls.count("download"), 1);
            const auto original = worker.request("browse", izzy).rows.value(0).toMap();
            QVERIFY(original["update"].toBool());
            worker.requested = 3;
            QVERIFY(worker.request("update", izzy, owner).error.isEmpty());
            QCOMPARE(worker.request("browse", !izzy).rows.first().toMap()["installedCode"].toInt(), 3);
            QVERIFY(worker.request("remove", !izzy, other).error.isEmpty());
            QVERIFY(!worker.request("browse", izzy).rows.first().toMap()["installed"].toBool());
        }
    }

    void rejectUnverifiedCatalog()
    {
        FakeWorker worker;
        worker.trusted = false;
        const auto result = worker.request("refresh");
        QVERIFY(!result.error.isEmpty());
        QVERIFY(result.rows.isEmpty());
        QVERIFY_EXCEPTION_THROWN(Android::signedEntry("F-Droid", "invalid"), QString);
    }

    void verifyDownload()
    {
        class Fixture : public Android::Worker {
        public:
            using Worker::downloadFile;
        } worker;
        QFile input(data.filePath("source.apk"));
        QVERIFY(input.open(QIODevice::WriteOnly));
        input.write("apk");
        input.close();
        const Android::Source repo{"fixture", QUrl::fromLocalFile(data.path()).toString(), {}};
        const auto target = data.filePath("verified.apk");
        QJsonObject info{{"name", "/source.apk"}, {"size", 3}, {"sha256", QString(64, u'0')}};
        QVERIFY_EXCEPTION_THROWN(worker.downloadFile(repo, info, target), QString);
        QVERIFY(!QFileInfo::exists(target));
        info["sha256"] = QString::fromLatin1(QCryptographicHash::hash("apk", QCryptographicHash::Sha256).toHex());
        worker.downloadFile(repo, info, target);
        QCOMPARE(QFileInfo(target).size(), 3);
        info["size"] = 2;
        QVERIFY_EXCEPTION_THROWN(worker.downloadFile(repo, info, target), QString);
    }

    void changedRelease()
    {
        FakeWorker worker;
        QVERIFY(!worker.request("install", false, "F-Droid", "changed").error.isEmpty());
        QVERIFY(!worker.calls.contains("download"));
    }

    void resetAndRemoveImages()
    {
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        worker.configured = worker.running = false;
        QVERIFY(worker.request("browse").rows.first().toMap()["installed"].toBool());
        QVERIFY(QDir().rmdir(data.filePath(u"waydroid/data"_s)));
        worker.calls.clear();
        const auto result = worker.cachedCatalog(false);
        QCOMPARE(result.lastSync, 0);
        QCOMPARE(result.rows.value(0).toMap()["actionText"].toString(), u"Install"_s);
        QVERIFY(!worker.request("refresh", true).rows.first().toMap()["installed"].toBool());
        QVERIFY(!worker.calls.contains("init -s VANILLA"));
    }

    void recoverMissingImages()
    {
        FakeWorker worker;
        worker.installed = 1;
        QVERIFY(worker.request("launch").error.isEmpty());
        QVERIFY(worker.stages.contains("setup-ready"));
        QVERIFY(worker.calls.contains("app launch net.example"));

        worker.configured = worker.running = false;
        worker.installed = 0;
        worker.calls.clear();
        const auto missing = worker.request("launch");
        QVERIFY(!missing.error.isEmpty());
        QCOMPARE(missing.rows.size(), 1);
        QVERIFY(!missing.rows.value(0).toMap()["installed"].toBool());
        QVERIFY(!worker.calls.contains("app launch net.example"));

        worker.configured = worker.running = false;
        worker.calls.clear();
        QVERIFY(worker.request("refresh").error.isEmpty());
        QVERIFY(worker.calls.contains("init -s VANILLA"));
    }

    void selectedImageSetup()
    {
        FakeWorker worker;
        worker.variant = u"GAPPS"_s;
        QVERIFY(worker.request("install").error.isEmpty());
        QVERIFY(worker.calls.contains("init -s GAPPS"));
    }

    void cancelledLaunchSetup()
    {
        FakeWorker worker;
        worker.authorized = false;
        QCOMPARE(worker.request("launch").error, u"Authorization cancelled"_s);
        QCOMPARE(worker.calls, QStringList({"init -s VANILLA"}));
    }

    void launchSessionStates()
    {
        FakeWorker worker;
        worker.configured = true;
        QVERIFY(worker.request("launch").error.isEmpty());
        QCOMPARE(worker.calls, QStringList({"status", "session start", "prop get sys.boot_completed",
                                            "app launch net.example", "status"}));
        worker.running = true;
        for (bool frozen : {false, true}) {
            worker.frozen = frozen;
            worker.calls.clear();
            QVERIFY(worker.request("launch").error.isEmpty());
            QCOMPARE(worker.calls, QStringList({u"status"_s, u"prop get sys.boot_completed"_s,
                                                u"app launch net.example"_s, u"status"_s}));
        }
    }

    void launchWhileAndroidIsBooting()
    {
        FakeWorker worker;
        worker.configured = worker.running = true;
        worker.bootChecksBeforeReady = 1;
        QVERIFY(worker.request("launch").error.isEmpty());
        QCOMPARE(worker.calls, QStringList({"status", "prop get sys.boot_completed", "prop get sys.boot_completed",
                                            "app launch net.example", "status"}));
    }

    void launchRecovery()
    {
        FakeWorker worker;
        worker.configured = true;
        worker.running = true;
        worker.launchFailures = 1;
        QVERIFY(worker.request("launch").error.isEmpty());
        QCOMPARE(worker.calls.count("app launch net.example"), 2);
        worker.calls.clear();
        worker.launchFailures = 3;
        QVERIFY(worker.request("launch").error.contains("Sending reply failed"));
        QCOMPARE(worker.calls.count("app launch net.example"), 3);
        QVERIFY(!worker.stages.contains("launch-unconfirmed"));
    }

    void launcherValidationAfterInstall()
    {
        FakeWorker worker;
        worker.launcherChecksBeforeReady = 100;
        const auto result = worker.request("install");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        const auto pending = result.rows.first().toMap();
        QVERIFY(pending["installed"].toBool());
        QVERIFY(pending["launcherPending"].toBool());
        QVERIFY(pending["actionText"].toString().isEmpty());
        QVERIFY(worker.request("browse").rows.first().toMap()["launcherPending"].toBool());
        worker.launcherChecksBeforeReady = 0;
        const auto ready = worker.request("refresh").rows.first().toMap();
        QVERIFY(!ready["launcherPending"].toBool());
        QCOMPARE(ready["actionText"].toString(), u"Remove"_s);
        QCOMPARE(worker.calls.count("download"), 1);
    }

    void delayedLauncherOnFirstOpen()
    {
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        worker.calls.clear();
        worker.launcherChecksBeforeReady = 3;
        const auto result = worker.request("launch");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(worker.calls.count("app list"), 4);
        QCOMPARE(worker.calls.count("app launch net.example"), 1);
        QVERIFY(worker.calls.lastIndexOf("app list") < worker.calls.indexOf("app launch net.example"));
    }

    void missingWindowAfterInstall()
    {
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        worker.missingWindows = 1;
        QVERIFY(worker.request("launch").error.isEmpty());
        QCOMPARE(worker.calls.count("app launch net.example"), 2);
        QVERIFY(!worker.frozen);
    }

    void unconfirmedLaunch()
    {
        FakeWorker worker;
        worker.configured = worker.running = true;
        worker.missingWindows = 2;
        QVERIFY(worker.request("launch").error.isEmpty());
        QCOMPARE(worker.calls.count("app launch net.example"), 2);
        QCOMPARE(worker.stages.count("launch-unconfirmed"), 1);
    }

    void slowWindowAfterInstall()
    {
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        worker.delayedWindowChecks = 2;
        QVERIFY(worker.request("launch").error.isEmpty());
        QVERIFY(!worker.stages.contains("launch-unconfirmed"));
        QCOMPARE(worker.delayedWindowChecks, 0);
        QCOMPARE(worker.calls.count("app launch net.example"), 1);
    }

    void openAfterInstall()
    {
        FakeWorker worker;
        worker.launcherChecksBeforeReady = 3;
        QVERIFY(worker.request("install").error.isEmpty());
        QCOMPARE(worker.calls.count("app list"), 4);
        worker.ignoredLaunches = 1;
        QVERIFY(worker.request("launch").error.isEmpty());
        QCOMPARE(worker.calls.count("app launch net.example"), 2);
        QVERIFY(!worker.frozen);
    }

    void legacyPackageInventory()
    {
        FakeWorker worker;
        worker.configured = true;
        worker.installed = 1;
        QFile state(data.filePath("appfinder/android.json"));
        QVERIFY(QDir().mkpath(QFileInfo(state).absolutePath()));
        QVERIFY(state.open(QIODevice::WriteOnly));
        state.write(R"({"installed":{"android":33,"net.example":1},"sources":{}})");
        state.close();
        QVERIFY(worker.request("browse").rows.isEmpty());
        QVERIFY(worker.request("browse", true).rows.isEmpty());
        QCOMPARE(worker.calls, QStringList({"F-Droid", "IzzyOnDroid"}));
        const auto refreshed = worker.request("refresh");
        QVERIFY2(refreshed.error.isEmpty(), qPrintable(refreshed.error));
        QVERIFY(refreshed.rows.value(0).toMap()["installed"].toBool());
    }

    void systemPackages()
    {
        FakeWorker worker;
        worker.systemApp = true;
        worker.installed = 1;
        worker.configured = true;
        const auto refresh = worker.request("refresh");
        QVERIFY2(refresh.error.isEmpty(), qPrintable(refresh.error));
        QVERIFY(refresh.rows.isEmpty());
        worker.calls.clear();
        for (const bool izzy : {false, true}) {
            QVERIFY(worker.request("browse", izzy).rows.isEmpty());
            for (const auto action : {"install", "update", "remove"})
                QVERIFY(!worker.request(action, izzy, izzy ? "IzzyOnDroid" : "F-Droid").error.isEmpty());
        }
        QVERIFY(!worker.calls.contains("download"));
        QVERIFY(!worker.calls.contains("shell -- pm uninstall net.example"));
        worker.systemApp = false;
        QVERIFY(worker.request("refresh").rows.first().toMap()["installed"].toBool());
    }

    void externalInstallation()
    {
        FakeWorker worker;
        worker.configured = true;
        worker.releases = QJsonObject();
        worker.installed = 42;
        worker.versionInfo = u"  Package [net.example] (123):\n    versionName=4.2\n"_s;
        QVERIFY(QDir().mkpath(data.filePath("applications")));
        QFile launcher(data.filePath("applications/waydroid.net.example.desktop"));
        QFile icon(data.filePath("external.png"));
        QVERIFY(icon.open(QIODevice::WriteOnly));
        icon.close();
        QVERIFY(launcher.open(QIODevice::WriteOnly));
        launcher.write("[Desktop Entry]\nName=External App\nIcon=" + icon.fileName().toUtf8() + "\n");
        launcher.close();

        const auto result = worker.request("installed");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.rows.size(), 1);
        const auto row = result.rows.first().toMap();
        QCOMPARE(row["name"].toString(), "External App");
        QCOMPARE(row["iconUrl"].toString(), QUrl::fromLocalFile(icon.fileName()).toString());
        QCOMPARE(row["installedVersion"].toString(), "4.2");
        QVERIFY(row["installedOnly"].toBool());
        QVERIFY(!row["update"].toBool());
        QCOMPARE(worker.request("browse", true).rows.size(), 1);
        QVERIFY(worker.request("launch", true, "Waydroid").error.isEmpty());
        QVERIFY(worker.calls.contains("app launch net.example"));

        worker.releases.insert("stable", version(43));
        const auto overlap = worker.request("browse");
        QCOMPARE(overlap.rows.size(), 1);
        QVERIFY(!overlap.rows.first().toMap()["update"].toBool());
        worker.releases = QJsonObject();
        QVERIFY(worker.request("remove", false, "Waydroid").rows.isEmpty());
        QVERIFY(worker.calls.contains("shell -- pm uninstall net.example"));
        QVERIFY(launcher.remove());
    }

    void externalUninstall()
    {
        FakeWorker worker;
        worker.configured = true;
        worker.installed = 1;
        worker.releases = QJsonObject();
        QVERIFY(QDir().mkpath(data.filePath("applications")));
        QFile launcher(data.filePath("applications/waydroid.net.example.desktop"));
        QVERIFY(launcher.open(QIODevice::WriteOnly));
        launcher.close();
        QCOMPARE(worker.request("installed").rows.size(), 1);
        worker.installed = 0;
        QVERIFY(launcher.remove());
        const auto result = worker.request("installed");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(result.rows.isEmpty());
        QVERIFY(worker.request("browse", true).rows.isEmpty());
    }

    void installedVersion()
    {
        FakeWorker worker;
        worker.installed = 1;
        auto older = version(1);
        auto manifest = older["manifest"].toObject();
        manifest.insert("versionName", "1.0");
        older.insert("manifest", manifest);
        worker.releases.insert("older", older);
        const auto row = worker.request("sync").rows.value(0).toMap();
        QCOMPARE(row["installedVersion"].toString(), u"1.0"_s);
        QVERIFY(!row["update"].toBool());
        QCOMPARE(row["actionText"].toString(), "Remove");
        QVERIFY(!worker.request("update").error.isEmpty());
        QVERIFY(!worker.calls.contains("download"));
        worker.releases.remove("older");
        QVERIFY(worker.request("browse").rows.value(0).toMap()["installedVersion"].toString().isEmpty());
    }

    void setupProgress()
    {
        QCOMPARE(Android::imageDownloadPercent("[Downloading]  12.5 MB/50.0 MB  1.0 MB/s"), 25);
        QCOMPARE(Android::imageDownloadPercent("[Downloading] 0 MB/0 MB"), -1);
        QCOMPARE(Android::imageDownloadPercent("[Downloading] 2.5 MB/"), -1);
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        QCOMPARE(worker.stages.mid(0, 6), QStringList({"init", "init:25", "setup-start", "setup-ready", "download", "install"}));
        worker.stages.clear();
        QVERIFY(worker.request("install").error.isEmpty());
        QCOMPARE(worker.stages.first(), "start");
        QVERIFY(!worker.stages.contains("setup-ready"));
        QCOMPARE(worker.calls.count("init -s VANILLA"), 1);
    }

    void firstUseAndManagement()
    {
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        worker.releases.insert("new", version(3));
        worker.requested = 3;
        const auto sync = worker.request("sync");
        QVERIFY2(sync.error.isEmpty(), qPrintable(sync.error));
        QVERIFY(sync.rows.first().toMap().value("update").toBool());
        QCOMPARE(sync.rows.first().toMap().value("actionText").toString(), u"Update"_s);
        auto result = worker.request("update");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(!result.rows.first().toMap().value("update").toBool());
        QCOMPARE(result.rows.first().toMap().value("actionText").toString(), u"Remove"_s);
        QVERIFY(worker.request("launch").error.isEmpty());
        QVERIFY(worker.calls.contains("app launch net.example"));
        result = worker.request("remove");
        QVERIFY(result.error.isEmpty());
        QVERIFY(!result.rows.first().toMap().value("installed").toBool());
        QCOMPARE(result.rows.first().toMap().value("actionText").toString(), u"Install"_s);
        QCOMPARE(worker.calls.count("init -s VANILLA"), 1);
        QCOMPARE(worker.calls.count("session start"), 1);
    }

    void packageManagerRemoval()
    {
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        worker.calls.clear();
        worker.authorized = false;
        QCOMPARE(worker.request("remove").error, u"Authorization cancelled"_s);
        QVERIFY(worker.request("browse").rows.first().toMap()["installed"].toBool());
        worker.authorized = true;
        worker.uninstallReply = u"Failure [DELETE_FAILED_INTERNAL_ERROR]"_s;
        QCOMPARE(worker.request("remove").error, worker.uninstallReply);
        QVERIFY(worker.request("browse").rows.first().toMap()["installed"].toBool());
        worker.uninstallReply.clear();
        QVERIFY(worker.request("remove").error.contains("did not confirm"));
        QVERIFY(worker.request("browse").rows.first().toMap()["installed"].toBool());
        worker.uninstallReply = u"Success\r\n"_s;
        const auto result = worker.request("remove");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(!result.rows.first().toMap()["installed"].toBool());
        QCOMPARE(worker.calls.count("shell -- pm list packages --show-versioncode"), 1);
        QVERIFY(!worker.calls.contains("init -s VANILLA"));
    }

    void alreadyRemovedOutsideAppFinder()
    {
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        worker.installed = 0;
        worker.uninstallReply = u"Failure [DELETE_FAILED_INTERNAL_ERROR]"_s;
        const auto result = worker.request("remove");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(!result.rows.first().toMap()["installed"].toBool());
        QVERIFY(!worker.request("browse").rows.first().toMap()["installed"].toBool());
        QCOMPARE(worker.calls.count("shell -- pm uninstall net.example"), 1);
        QVERIFY(worker.request("install", true, "IzzyOnDroid").error.isEmpty());
    }

    void uncachedInstallAuthorization()
    {
        FakeWorker worker;
        worker.configured = true;
        QVERIFY(worker.request("install").error.isEmpty());
        QCOMPARE(worker.calls.filter("shell --").size(), 1);
        QVERIFY(worker.calls.join(u' ').contains("inventory-ready"));
        QCOMPARE(worker.calls.count("download"), 1);
    }

    void singleInstallAuthorization()
    {
        FakeWorker worker;
        QVERIFY(worker.request("sync").error.isEmpty());
        worker.versionChecks = 0;
        worker.calls.clear();
        const auto result = worker.request("install");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.rows.first().toMap().value("installedCode").toInt(), 2);
        QCOMPARE(worker.versionChecks, 1);
        QCOMPARE(worker.calls.filter("shell --").size(), 1);
        QVERIFY(worker.calls.join(u' ').contains("shell -- sh -c remaining="));
        QCOMPARE(worker.calls.count("download"), 1);
    }

    void unconfirmedUpdate()
    {
        FakeWorker worker;
        QVERIFY(worker.request("install").error.isEmpty());
        worker.releases.insert("new", version(3));
        worker.calls.clear();
        const auto result = worker.request("update");
        QVERIFY(result.error.contains("expected 3, reported 2"));
        QVERIFY(worker.request("browse").rows.first().toMap()["update"].toBool());
        QCOMPARE(worker.calls.count("download"), 1);
    }

    void unconfirmedVersion()
    {
        FakeWorker worker;
        worker.requested = 1;
        QVERIFY(worker.request("install").error.contains("did not confirm"));
        QCOMPARE(worker.versionChecks, 1);
        worker.authorized = false;
        QCOMPARE(worker.request("install").error, u"Authorization cancelled"_s);
        QCOMPARE(worker.calls.count("download"), 1);
        QCOMPARE(worker.versionChecks, 2);
        QVERIFY(!QFileInfo::exists(data.filePath("appfinder/android.json")));
    }

    void parseVersions()
    {
        const auto result = Android::versions("package:android versionCode:33\npackage:net.example versionCode:123");
        QCOMPARE(result.value("net.example").toInt(), 123);
        QVERIFY_EXCEPTION_THROWN(Android::versions(""), QString);
    }
};

QTEST_GUILESS_MAIN(AndroidTest)
#include "androidtest.moc"
