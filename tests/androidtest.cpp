// SPDX-License-Identifier: BSD-3-Clause
#include "../src/helpers/android.h"

#include <QJsonArray>
#include <QCryptographicHash>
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
    QJsonObject metadata;
    QJsonObject releases{{"stable", version(2, u"x86_64"_s)}};
    bool configured = false;
    bool running = false;
    bool frozen = false;
    bool authorized = true;
    bool trusted = true;
    int installed = 0;
    int requested = 2;
    bool delayVersion = false;

    Android::Result request(const QString &action, bool izzy = false, const QString &source = u"F-Droid"_s,
                            const QString &digest = u"digest"_s)
    {
        return execute(action, izzy, {{"source", source}, {"identifier", "net.example"}, {"digest", digest}},
                       [](const QString &) {});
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

    void launchDetached(const QStringList &command) override
    {
        calls << u"detached "_s + command.join(u' ');
    }

    bool initialized() override { return configured; }
    void startSession() override { running = true; calls << u"session start"_s; }

    QString run(QStringList args, bool privileged, int) override
    {
        const auto command = args.join(u' ');
        calls << command;
        if (privileged && command == u"init -s VANILLA"_s)
            configured = true;
        else if (command == u"status"_s)
            return frozen ? u"Session:\tRUNNING\nContainer:\tFROZEN"_s
                          : running ? u"Session: RUNNING"_s : u"Session: STOPPED"_s;
        else if (command == u"prop get sys.boot_completed"_s)
            return u"1"_s;
        else if (command == u"prop get ro.build.version.sdk"_s)
            return u"33"_s;
        else if (command == u"prop get ro.product.cpu.abilist"_s)
            return u"x86_64,x86"_s;
        else if (privileged && command == u"shell -- pm list packages --show-versioncode"_s) {
            if (!authorized)
                throw u"Authorization cancelled"_s;
            if (delayVersion) {
                delayVersion = false;
                return u"package:android versionCode:33"_s;
            }
            return u"package:android versionCode:33\n"_s
                + (installed ? u"package:net.example versionCode:%1"_s.arg(installed) : QString());
        } else if (!privileged && command.startsWith(u"app install "_s))
            installed = requested;
        else if (!privileged && command == u"app remove net.example"_s)
            installed = 0;
        else if (privileged || command != u"app launch net.example"_s)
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

    void sourcePriority()
    {
        FakeWorker worker;
        QCOMPARE(worker.request("browse").rows.size(), 1);
        QCOMPARE(worker.calls, QStringList{"F-Droid"});
        QCOMPARE(worker.request("browse", true).rows.first().toMap().value("source").toString(), "F-Droid");
        QVERIFY(!worker.request("install", false, "IzzyOnDroid").error.isEmpty());
        const auto result = worker.request("install", true, "IzzyOnDroid");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.rows.first().toMap().value("source").toString(), "IzzyOnDroid");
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

    void launchSessionStates()
    {
        FakeWorker worker;
        QVERIFY(worker.request("launch").error.isEmpty());
        QCOMPARE(worker.calls, QStringList({u"status"_s, u"detached app launch net.example"_s}));
        worker.running = true;
        for (bool frozen : {false, true}) {
            worker.frozen = frozen;
            worker.calls.clear();
            QVERIFY(worker.request("launch").error.isEmpty());
            QCOMPARE(worker.calls, QStringList({u"status"_s, u"app launch net.example"_s}));
        }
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
        QVERIFY(row["update"].toBool());
        worker.releases.remove("older");
        QVERIFY(worker.request("browse").rows.value(0).toMap()["installedVersion"].toString().isEmpty());
    }

    void firstUseAndManagement()
    {
        FakeWorker worker;
        worker.installed = 1;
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

    void delayedVersion()
    {
        FakeWorker worker;
        worker.delayVersion = true;
        const auto result = worker.request("install");
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.rows.first().toMap().value("installedCode").toInt(), 2);
        QCOMPARE(worker.calls.count("shell -- pm list packages --show-versioncode"), 2);
        QCOMPARE(worker.calls.count("download"), 1);
    }

    void unconfirmedVersion()
    {
        FakeWorker worker;
        worker.requested = 1;
        QVERIFY(worker.request("install").error.contains("did not confirm"));
        QCOMPARE(worker.calls.count("shell -- pm list packages --show-versioncode"), 3);
        worker.authorized = false;
        QVERIFY(worker.request("install").error.contains("Request sent"));
        QCOMPARE(worker.calls.count("shell -- pm list packages --show-versioncode"), 4);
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
