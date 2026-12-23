/*
 * SPDX-License-Identifier: BSD-3-Clause
 * Copyright 2025-2026 Nitrux Latinoamericana S.C.
 */

#pragma once

#include <QObject>
#include <QImage>
#include <QByteArray>
#include <QDateTime>
#include <QUrl>
#include <QVariantMap>

#include <memory>
#include <functional>
#include <QHash>
#include <QMap>
#include <QList>
#include <QProcess>
#include <QSet>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QString>
#include <QStringList>

#include "../models/appmodel.h"
#include "userbundlestore.h"

class QFileSystemWatcher;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

class AppHubBackend final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(AppModel *flathubModel READ flathubModel CONSTANT)
    Q_PROPERTY(bool flatpakInstalledLoading MEMBER m_flatpakInstalledLoading NOTIFY flatpakInstalledLoadingChanged)
    Q_PROPERTY(bool flatpakRefreshing MEMBER m_flatpakRefreshActive NOTIFY flatpakRefreshStateChanged)
    Q_PROPERTY(bool distroboxLoading MEMBER m_distroboxRefreshActive NOTIFY distroboxLoadingChanged)
    Q_PROPERTY(AppModel *flathubUpdatesModel READ flathubUpdatesModel CONSTANT)
    Q_PROPERTY(AppModel *flathubRuntimeUpdatesModel READ flathubRuntimeUpdatesModel CONSTANT)
    Q_PROPERTY(QVariantList flatpakRepositories MEMBER m_flatpakRepositories NOTIFY flatpakRepositoriesChanged)
    Q_PROPERTY(AppModel *otherFlatpakModel MEMBER m_otherFlatpakModel CONSTANT)
    Q_PROPERTY(AppModel *systemFlatpakModel READ systemFlatpakModel CONSTANT)
    Q_PROPERTY(AppModel *flatpakAddonsModel READ flatpakAddonsModel CONSTANT)
    Q_PROPERTY(AppModel *flathubFeaturedModel READ flathubFeaturedModel CONSTANT)
    Q_PROPERTY(AppModel *flathubBrowseModel READ flathubBrowseModel CONSTANT)
    Q_PROPERTY(AppModel *flathubBrowseFeaturedModel READ flathubBrowseFeaturedModel CONSTANT)
    Q_PROPERTY(bool flathubBrowseLoading READ flathubBrowseLoading NOTIFY flathubBrowseStateChanged)
    Q_PROPERTY(bool flathubBrowseHasMore READ flathubBrowseHasMore NOTIFY flathubBrowseStateChanged)
    Q_PROPERTY(AppModel *flathubCollectionModel READ flathubCollectionModel CONSTANT)
    Q_PROPERTY(QString flatpakSortMode READ flatpakSortMode WRITE setFlatpakSortMode NOTIFY flatpakSortModeChanged)
    Q_PROPERTY(QString flatpakUpdateIdentifier READ flatpakUpdateIdentifier NOTIFY flatpakUpdateStateChanged)
    Q_PROPERTY(bool flatpakUpdateSystemWide READ flatpakUpdateSystemWide NOTIFY flatpakUpdateStateChanged)
    Q_PROPERTY(int flatpakUpdateProgress READ flatpakUpdateProgress NOTIFY flatpakUpdateStateChanged)
    Q_PROPERTY(int flatpakUpdateRemovalDuration MEMBER m_flatpakUpdateRemovalDuration)
    Q_PROPERTY(int appHubRemovalDuration MEMBER m_appHubRemovalDuration)
    Q_PROPERTY(AppModel *appHubModel READ appHubModel CONSTANT)
    Q_PROPERTY(AppModel *appHubFeaturedModel READ appHubFeaturedModel CONSTANT)
    Q_PROPERTY(AppModel *appHubBackupsModel READ appHubBackupsModel CONSTANT)
    Q_PROPERTY(AppModel *userBundleModel READ userBundleModel CONSTANT)
    Q_PROPERTY(AppModel *userBundleRecipesModel READ userBundleRecipesModel CONSTANT)
    Q_PROPERTY(AppModel *userBundleBuildsModel READ userBundleBuildsModel CONSTANT)
    Q_PROPERTY(QUrl userBundleRoot READ userBundleRoot CONSTANT)
    Q_PROPERTY(QUrl userBundleOutputUrl READ userBundleOutputUrl NOTIFY userBundleOutputUrlChanged)
    Q_PROPERTY(QString userBundleArchitecture READ userBundleArchitecture CONSTANT)
    Q_PROPERTY(QStringList appHubCategories READ appHubCategories NOTIFY appHubCategoriesChanged)
    Q_PROPERTY(QString appHubCategory READ appHubCategory WRITE setAppHubCategory NOTIFY appHubCategoryChanged)
    Q_PROPERTY(bool appHubInstalledOnly READ appHubInstalledOnly WRITE setAppHubInstalledOnly NOTIFY appHubInstalledOnlyChanged)
    Q_PROPERTY(AppModel *distroboxModel READ distroboxModel CONSTANT)
    Q_PROPERTY(AppModel *distroboxImagesModel READ distroboxImagesModel CONSTANT)
    Q_PROPERTY(bool rootfulDistroboxesLoaded READ rootfulDistroboxesLoaded NOTIFY rootfulDistroboxesLoadedChanged)
    Q_PROPERTY(int flathubCollection READ flathubCollection WRITE setFlathubCollection NOTIFY flathubCollectionChanged)
    Q_PROPERTY(bool flathubCollectionLoading READ flathubCollectionLoading NOTIFY flathubCollectionLoadingChanged)
    Q_PROPERTY(bool flathubCollectionHasMore READ flathubCollectionHasMore NOTIFY flathubCollectionHasMoreChanged)
    Q_PROPERTY(int flathubCategoryRevision READ flathubCategoryRevision NOTIFY flathubCategoryRevisionChanged)
    Q_PROPERTY(int currentSection READ currentSection WRITE setCurrentSection NOTIFY currentSectionChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString operationAction READ operationAction NOTIFY operationStateChanged)
    Q_PROPERTY(QString operationIdentifier READ operationIdentifier NOTIFY operationStateChanged)
    Q_PROPERTY(QString operationLabel READ operationLabel NOTIFY operationStateChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(QString operationLog READ operationLog NOTIFY operationLogChanged)

public:
    enum Section
    {
        Flathub = 0,
        AppHub = 1,
        Distrobox = 2
    };
    Q_ENUM(Section)

    enum FlathubCollection
    {
        TrendingCollection = 0,
        PopularCollection,
        RecentlyAddedCollection,
        RecentlyUpdatedCollection
    };
    Q_ENUM(FlathubCollection)

    explicit AppHubBackend(QObject *parent = nullptr);

    AppModel *flathubModel();
    AppModel *flathubUpdatesModel();
    AppModel *flathubRuntimeUpdatesModel();
    AppModel *systemFlatpakModel();
    AppModel *flatpakAddonsModel();
    AppModel *flathubFeaturedModel();
    static QString featuredIconAccent(const QImage &image);
    AppModel *flathubBrowseModel();
    AppModel *flathubBrowseFeaturedModel();
    AppModel *flathubCollectionModel();
    AppModel *appHubModel();
    AppModel *appHubFeaturedModel();
    AppModel *userBundleModel();
    AppModel *userBundleRecipesModel();
    AppModel *userBundleBuildsModel();
    QUrl userBundleRoot() const;
    QUrl userBundleOutputUrl() const;
    QString userBundleArchitecture() const;
    AppModel *appHubBackupsModel();
    AppModel *distroboxModel();
    AppModel *distroboxImagesModel();
    bool rootfulDistroboxesLoaded() const;

    int flathubCollection() const;
    void setFlathubCollection(int collection);
    bool flathubCollectionLoading() const;
    bool flathubCollectionHasMore() const;
    int flathubCategoryRevision() const;
    bool flathubBrowseLoading() const;
    bool flathubBrowseHasMore() const;
    QString flatpakSortMode() const;
    void setFlatpakSortMode(const QString &mode);
    QString flatpakUpdateIdentifier() const;
    bool flatpakUpdateSystemWide() const;
    int flatpakUpdateProgress() const;

    QStringList appHubCategories() const;
    QString appHubCategory() const;
    void setAppHubCategory(const QString &category);
    bool appHubInstalledOnly() const;
    void setAppHubInstalledOnly(bool installedOnly);

    int currentSection() const;
    void setCurrentSection(int section);

    bool busy() const;
    QString operationAction() const;
    QString operationIdentifier() const;
    QString operationLabel() const;
    QString statusMessage() const;
    QString operationLog() const;

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void loadMoreFlathubCollection();
    Q_INVOKABLE AppModel *flathubCategoryModel(const QString &category) const;
    Q_INVOKABLE bool flathubCategoryLoading(const QString &category) const;
    Q_INVOKABLE bool flathubCategoryHasMore(const QString &category) const;
    Q_INVOKABLE void loadMoreFlathubCategory(const QString &category);
    Q_INVOKABLE void browseFlathubCategory(const QString &category, const QString &subcategory);
    Q_INVOKABLE void loadMoreFlathubBrowseCategory();
    Q_INVOKABLE void refreshAppHubRepository();
    Q_INVOKABLE void search(const QString &query);
    Q_INVOKABLE QVariantMap appHubItemDetails(const QString &identifier) const;
    Q_INVOKABLE bool appHubOsTargetMatches(const QString &target) const;
    Q_INVOKABLE void loadFlathubAppDetails(const QString &identifier);
    Q_INVOKABLE QVariantMap prepareFlatpakFile(const QUrl &url);
    Q_INVOKABLE void applyFlatpakFile();
    Q_INVOKABLE void refreshOtherRemotes();
    Q_INVOKABLE void removeRemote(const QString &name, bool systemWide);
    Q_INVOKABLE void refreshOtherInstalledApps();
    Q_INVOKABLE void browseRemote(const QString &name, bool systemWide);
    Q_INVOKABLE QVariantMap installedRemoteApps(bool systemWide) const;
    Q_INVOKABLE void applyRemoteAppAction(const QString &name, bool systemWide, const QString &ref,
                                          const QString &displayName, const QString &action);
    Q_INVOKABLE void installFlatpak(const QString &identifier);
    Q_INVOKABLE void launchFlatpak(const QString &identifier);
    Q_INVOKABLE void prepareFlatpakRollback(const QString &identifier, bool systemWide);
    Q_INVOKABLE void rollbackFlatpak(const QString &identifier, bool systemWide);
    Q_INVOKABLE void updateFlatpak(const QString &identifier);
    Q_INVOKABLE void updateFlatpakRuntime(const QString &identifier, bool systemWide);
    Q_INVOKABLE void updateAllFlatpaks();
    Q_INVOKABLE void removeFlatpak(const QString &identifier);
    Q_INVOKABLE void removeInstalledFlatpak(const QString &identifier, bool systemWide);
    Q_INVOKABLE void loadFlatpakAddons(const QString &identifier, bool systemWide, bool useInstalledOrigin = false);
    Q_INVOKABLE void installFlatpakAddon(const QString &ref);
    Q_INVOKABLE void removeFlatpakAddon(const QString &ref);
    Q_INVOKABLE void appHubAction(const QString &identifier);
    Q_INVOKABLE void launchAppHub(const QString &identifier);
    Q_INVOKABLE void initializeUserBundles();
    Q_INVOKABLE void refreshUserBundles();
    Q_INVOKABLE void generateUserBundle(const QString &projectId, const QVariantMap &options);
    Q_INVOKABLE QVariantMap loadUserBundle(const QString &projectId) const;
    Q_INVOKABLE void launchUserBundle(const QString &projectId);
    Q_INVOKABLE bool createUserBundle(const QString &projectId, const QVariantMap &recipe, const QVariantMap &metadata);
    Q_INVOKABLE bool saveUserBundle(const QString &projectId, const QVariantMap &recipe, const QVariantMap &metadata);
    Q_INVOKABLE bool removeUserBundle(const QString &projectId);
    Q_INVOKABLE void buildUserBundle(const QString &projectId);
    Q_INVOKABLE void cancelUserBundleBuild();
    Q_INVOKABLE bool userBundleApplicationConflict(const QString &projectId) const;
    Q_INVOKABLE bool moveUserBundleToApplications(const QString &projectId);
    Q_INVOKABLE bool replaceUserBundleInApplications(const QString &projectId);
    Q_INVOKABLE bool removeUserBundleArtifact(const QString &projectId);
    Q_INVOKABLE bool appHubHasBackups(const QString &identifier) const;
    Q_INVOKABLE void loadAppHubBackups(const QString &identifier);
    Q_INVOKABLE void restoreAppHubBackup(const QString &identifier, const QString &backup);
    Q_INVOKABLE void openDistrobox(const QString &name);
    Q_INVOKABLE void removeDistroboxImage(const QString &identifier, bool rootful);
    Q_INVOKABLE void createDistrobox(const QString &name, const QString &image, const QString &home = {}, bool rootful = false, const QVariantMap &options = {});
    Q_INVOKABLE void startDistrobox(const QString &name);
    Q_INVOKABLE void stopDistrobox(const QString &name);
    Q_INVOKABLE void stopAllDistroboxes();
    Q_INVOKABLE void cloneDistrobox(const QString &source, const QString &name);
    Q_INVOKABLE void repairDistrobox(const QString &name);
    Q_INVOKABLE void removeDistrobox(const QString &name);
    Q_INVOKABLE void removeAllDistroboxes();
    Q_INVOKABLE void loadRootfulDistroboxes();
    Q_INVOKABLE void refreshDistroboxes();
    Q_INVOKABLE bool isFlatpakInstalled(const QString &identifier) const;

signals:
    void currentSectionChanged();
    void flathubCollectionChanged();
    void flathubCollectionLoadingChanged();
    void flathubCollectionHasMoreChanged();
    void flathubCategoryRevisionChanged();
    void flathubBrowseStateChanged();
    void flatpakRepositoriesChanged();
    void remoteRemovalFinished(const QString &name, bool systemWide, const QString &error);
    void flatpakInstalledLoadingChanged();
    void flatpakRefreshStateChanged();
    void distroboxLoadingChanged();
    void remoteCatalogReady(const QString &name, const QVariantList &apps, const QString &error);
    void flatpakSortModeChanged();
    void flatpakUpdateStateChanged();
    void flatpakRollbackReady(const QString &identifier, bool systemWide);
    void flathubAppDetailsReady(const QVariantMap &details);
    void flatpakOperationFinished(const QString &identifier, const QString &action, bool success, const QString &error);
    void appHubOperationFinished(const QString &identifier, const QString &action, bool success, const QString &error);
    void distroboxOperationFinished(const QString &identifier, const QString &action, bool success, const QString &error);
    void rootfulDistroboxesLoadedChanged();
    void rootfulDistroboxesLoadFinished(bool success, const QString &error);
    void userBundleOutputUrlChanged();
    void userBundleGenerated(const QString &projectId, bool success, const QString &error);
    void userBundleSaved(const QString &projectId, bool success, const QString &error);
    void userBundleBuilt(const QString &projectId, bool success, const QUrl &artifactUrl, const QString &error);
    void appHubCategoriesChanged();
    void appHubCategoryChanged();
    void appHubInstalledOnlyChanged();
    void busyChanged();
    void operationStateChanged();
    void statusMessageChanged();
    void operationLogChanged();

private slots:
    void processFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void processErrorOccurred(QProcess::ProcessError error);
    void processOutputReady();

private:
    enum class Operation
    {
        None,
        FlatpakSearch,
        AppHubSync,
        FlatpakRepositoryAdd,
        FlatpakRepositoryRemove,
        FlatpakCatalog,
        FlatpakInstall,
        FlatpakUpdate,
        FlatpakRollbackInfo,
        FlatpakRollbackParent,
        FlatpakRollback,
        FlatpakRemove,
        FlatpakAddonInstall,
        FlatpakAddonRemove,
        AppHubInstall,
        AppHubRemove,
        AppHubRestore,
        UserBundleGenerate,
        UserBundleBuild,
        DistroboxCreate,
        DistroboxMount,
        DistroboxStart,
        DistroboxStop,
        DistroboxStopAll,
        DistroboxClone,
        DistroboxRepair,
        DistroboxRemove,
        DistroboxRemoveAll,
        DistroboxRootfulList,
        DistroboxImageRemove
    };

    struct FlatpakUpdateRequest
    {
        QString identifier;
        bool runtime = false;
        bool systemWide = false;
    };

    enum class DistroboxRepairStep
    {
        None,
        Inspect,
        Start,
        Chown,
        Chmod,
        ManCacheInspect,
        ManCacheOwner,
        ManCacheMode,
        Stop
    };

    QByteArray runCommand(const QString &program, const QStringList &arguments, int timeout = 10000, qsizetype outputLimit = 0) const;
    bool rootMountIsShared() const;
    bool startOperation(const QString &program,
                        const QStringList &arguments,
                        Operation operation,
                        const QString &identifier = {},
                        const QString &workingDirectory = {},
                        bool usePseudoTerminal = false);
    bool startDistroboxContainer(const QString &name);
    void startDistroboxRepairStep(const QStringList &arguments);
    bool continueDistroboxRepair(int exitCode, QProcess::ExitStatus exitStatus);
    void emitFlatpakOperationResult(Operation operation,
                                    const QString &identifier,
                                    bool success,
                                    const QString &error = {});
    void emitAppHubOperationResult(Operation operation,
                                  const QString &identifier,
                                  bool success,
                                  const QString &error = {});
    void emitDistroboxOperationResult(Operation operation, const QString &identifier, bool success, const QString &error = {});
    QString notificationName(const QString &identifier) const;
    void showOperationNotification(Operation operation, const QString &identifier) const;

    void listRemoteApps(const QString &name, const QString &scope);
    QMap<QString, QUrl> flatpakRemotes(bool systemWide, QMap<QString, QString> *titles = nullptr) const;
    void refreshFlatpakInstalled(bool otherSourcesOnly = false);
    void refreshFlatpakAfterUpdate(const std::function<void()> &finished, bool afterOperation = true);
    void runFlatpakRefreshCommands(QList<QStringList> commands, QList<QByteArray> outputs,
                                   const std::function<void()> &finished, bool afterOperation);
    void runRefreshCommands(const QString &program, QList<QStringList> commands, QList<QByteArray> outputs,
                            const std::function<void(const QList<QByteArray> &)> &finished);
    void applyFlatpakInstalled(const QByteArray &userOutput, const QByteArray &systemOutput,
                              const QMap<QString, QUrl> &userRemotes, const QMap<QString, QUrl> &systemRemotes,
                              bool otherSourcesOnly);
    void applyFlatpakUpdates(const QByteArray &output, const QByteArray &userRuntimeOutput,
                            const QByteArray &systemRuntimeOutput);
    void refreshFlatpakAddons();
    void refreshFlathubFeatured();
    void cancelFlathubFeaturedRequests();
    void parseFlathubFeaturedCollection(const QByteArray &output);
    void parseFlathubFeaturedAppstream(const QByteArray &output, int index);
    void finalizeFlathubFeatured();
    void cancelFlathubSearchRequests();
    void requestFlathubSearchDetails();
    void parseFlathubSearchAppstream(const QByteArray &output, const QString &identifier);
    void refreshFlathubCollection();
    void requestFlathubCollectionPage(int page);
    void cancelFlathubCollectionRequest();
    void parseFlathubCollection(const QByteArray &output, int collection, int page);
    void setFlathubCollectionLoading(bool loading);
    void refreshFlathubCategories();
    void requestFlathubCategoryPage(const QString &category, int page);
    void cancelFlathubCategoryRequests();
    void parseFlathubCategory(const QByteArray &output, const QString &category, int page);
    void requestFlathubBrowseCategoryPage(int page);
    void parseFlathubBrowseCategory(const QByteArray &output, int page);
    void requestFlathubBrowseFeatured(const AppModel::Item &item);
    void parseFlathubBrowseFeatured(const QByteArray &output);
    void cancelFlathubBrowseRequests(bool cancelFeatured);
    void initializeFlathub();
    void refreshAppHubCatalog();
    void applyAppHubCatalog(const QList<AppModel::Item> &items);
    void finishInstalledAppBoxOperation(Operation operation, const QString &identifier);
    void refreshDistrobox();
    QString distroboxHelper() const;
    bool isRootfulDistrobox(const QString &name) const;
    void mergeDistroboxItems();
    void mergeDistroboxImageItems();
    bool applyRootfulDistroboxSnapshot(const QByteArray &output, QString *error = nullptr);
    void openDistroboxInStation(const QString &name);
    void parseFlatpakSearch(const QByteArray &output);

    QList<AppModel::Item> filterItems(const QList<AppModel::Item> &items) const;
    QList<AppModel::Item> sortedInstalledFlatpaks(const QList<AppModel::Item> &items) const;
    QList<AppModel::Item> filterAppHubItems(const QList<AppModel::Item> &items) const;
    QString normalizedAppHubCategory(const AppModel::Item &item) const;
    void refreshAppHubCategories();
    void watchAppHubInstallDirectory();
    void watchUserBundleDirectory();
    QString appHubInstallDirectory() const;
    QList<AppModel::Item> loadAppHubItems() const;
    static QList<AppModel::Item> loadAppHubItems(const QString &repositoryPath, const QString &installPath,
                                               const QString &appArchitecture);
    QList<AppModel::Item> appHubBackupItems(const QString &identifier) const;
    QList<AppModel::Item> loadDistroboxItems(const QByteArray &output) const;
    QList<AppModel::Item> loadDistroboxImageItems(const QByteArray &output, const QString &containerMode) const;
    void enrichDistroboxItems(QList<AppModel::Item> &items, const QByteArray &inspectOutput, const QByteArray &infoOutput) const;

    QString appHubRepositoryPath() const;
    QString architecture() const;
    static QString appHubValue(const QString &yaml, const QString &key);
    static QString integrationType(const QString &yaml);
    static QString markdownSection(const QString &markdown, const QString &heading);
    bool appHubItemInstalled(const QString &name) const;
    bool matches(const AppModel::Item &item) const;
    QString findExecutable(const QString &program) const;
    QString containerEngine() const;
    void appendOperationLog(const QByteArray &output);
    void clearFlatpakUpdateState();
    void startNextFlatpakUpdate();
    void restoreUserBundleArtifact();

    bool moveUserBundleToApplicationsImpl(const QString &projectId, bool replaceExisting);
    void setBusy(bool busy);
    void setStatusMessage(const QString &message);

    AppModel *m_flathubModel;
    AppModel *m_flathubUpdatesModel;
    AppModel *m_flathubRuntimeUpdatesModel;
    AppModel *m_otherFlatpakModel;
    AppModel *m_systemFlatpakModel;
    AppModel *m_flatpakAddonsModel;
    AppModel *m_flathubFeaturedModel;
    AppModel *m_flathubBrowseModel;
    AppModel *m_flathubBrowseFeaturedModel;
    AppModel *m_flathubCollectionModel;
    AppModel *m_appHubModel;
    AppModel *m_appHubFeaturedModel;
    AppModel *m_userBundleModel;
    AppModel *m_userBundleRecipesModel;
    AppModel *m_userBundleBuildsModel;
    AppModel *m_appHubBackupsModel;
    AppModel *m_distroboxModel;
    AppModel *m_distroboxImagesModel;
    QProcess *m_process;
    QFileSystemWatcher *m_appHubInstallWatcher;
    QFileSystemWatcher *m_userBundleWatcher;
    QNetworkAccessManager *m_network;
    QNetworkReply *m_featuredCollectionReply = nullptr;
    QHash<QNetworkReply *, int> m_featuredDetailReplies;
    QHash<QNetworkReply *, int> m_featuredIconReplies;
    QHash<QNetworkReply *, QString> m_flathubSearchDetailReplies;
    QNetworkReply *m_flathubCollectionReply = nullptr;
    QNetworkReply *m_flathubBrowseReply = nullptr;
    QNetworkReply *m_flathubBrowseFeaturedReply = nullptr;
    QByteArray m_processOutput;
    QByteArray m_processErrorOutput;
    bool m_processOutputTooLarge = false;

    QList<AppModel::Item> m_allAppHubItems;
    QList<AppModel::Item> m_featuredItems;
    QHash<int, QList<AppModel::Item>> m_flathubCollectionCache;
    QHash<int, int> m_flathubCollectionNextPage;
    QHash<int, int> m_flathubCollectionTotalPages;
    QHash<QString, AppModel *> m_flathubCategoryModels;
    QHash<QString, QNetworkReply *> m_flathubCategoryReplies;
    QSet<QString> m_flathubCategoryRequests;
    QHash<QString, int> m_flathubCategoryNextPage;
    QHash<QString, int> m_flathubCategoryTotalPages;
    QHash<QString, QList<AppModel::Item>> m_flathubBrowseCache;
    QHash<QString, int> m_flathubBrowseNextPageCache;
    QHash<QString, int> m_flathubBrowseTotalPagesCache;
    QHash<QString, AppModel::Item> m_flathubBrowseFeaturedCache;
    QList<AppModel::Item> m_allDistroboxItems;
    QList<AppModel::Item> m_rootfulDistroboxItems;
    QList<AppModel::Item> m_allDistroboxImageItems;
    QList<AppModel::Item> m_rootfulDistroboxImageItems;
    QSet<QString> m_installedFlatpaks;
    QSet<QString> m_userInstalledFlatpaks;
    QSet<QString> m_systemInstalledFlatpaks;
    QString m_query;
    QString m_flatpakSearchQuery;
    QString m_operationIdentifier;
    QString m_operationDisplayName;
    QString m_pendingDistroboxOpen;
    QString m_flatpakAddonsApplication;
    QString m_flatpakAddonsOrigin;
    bool m_flatpakAddonsSystemWide = false;
    std::unique_ptr<QTemporaryFile> m_flatpakRef;
    QString m_flatpakRefId;
    bool m_repositoryFile = false;
    QVariantList m_flatpakRepositories;
    bool m_flatpakInstallNeedsRemote = false;
    QString m_flatpakRollbackIdentifier;
    QString m_flatpakRollbackRef;
    QString m_flatpakRollbackCurrentCommit;
    QString m_flatpakRollbackCommit;
    bool m_flatpakRollbackSystemWide = false;
    QString m_flatpakUpdateIdentifier;
    bool m_flatpakUpdateSystemWide = false;
    QList<FlatpakUpdateRequest> m_pendingFlatpakUpdates;
    bool m_flatpakUpdateAllActive = false;
    bool m_flatpakRefreshActive = false;
    bool m_flatpakInstalledLoading = false;
    bool m_distroboxRefreshActive = false;
    bool m_appHubRefreshActive = false;
    int m_appHubRemovalDuration = 0;
    int m_flatpakUpdateProgress = -1;
    int m_flatpakUpdateRemovalDuration = 0;
    Operation m_operation = Operation::None;
    DistroboxRepairStep m_distroboxRepairStep = DistroboxRepairStep::None;
    bool m_distroboxRepairWasRunning = false;
    bool m_rootfulDistroboxesLoaded = false;
    bool m_pendingRootfulDistroboxOperation = false;
    QStringList m_pendingDistroboxBulkNames;
    int m_currentSection = AppHub;
    int m_flathubCollection = TrendingCollection;
    QString m_flatpakSortMode = QStringLiteral("name");
    AppModel::Item m_flathubBrowseFeaturedItem;
    QString m_flathubBrowseFeaturedCategory;
    QString m_flathubBrowseCategory;
    QString m_flathubBrowseSubcategory;
    int m_flathubBrowseNextPage = 1;
    int m_flathubBrowseTotalPages = 0;
    bool m_flathubBrowseLoading = false;
    UserBundleStore m_userBundleStore;
    std::unique_ptr<QTemporaryDir> m_userBundleGenerationDirectory;
    QString m_userBundleOutputPath;
    QUrl m_userBundleOutputUrl;
    std::unique_ptr<QTemporaryDir> m_userBundleArtifactBackupDirectory;
    QDateTime m_userBundlePreviousOutputModified;
    qint64 m_userBundlePreviousOutputSize = -1;
    bool m_userBundleOutputPreviouslyExisted = false;
    QStringList m_appHubCategories;
    QString m_appHubCategory;
    bool m_appHubInstalledOnly = false;
    int m_flathubCategoryRevision = 0;
    bool m_flathubCollectionLoading = false;
    bool m_flathubInitialized = false;
    bool m_flathubSearchLoaded = false;
    QString m_flathubLoadedQuery;
    bool m_userBundlesInitialized = false;
    quint64 m_flathubFeaturedGeneration = 0;
    int m_featuredDetailPending = 0;
    quint64 m_flathubSearchGeneration = 0;
    quint64 m_flathubCollectionGeneration = 0;
    quint64 m_flathubBrowseGeneration = 0;
    quint64 m_flathubCategoryGeneration = 0;
    int m_flatpakSearchRetryAttempt = 0;
    bool m_busy = false;
    QString m_statusMessage;
    QString m_operationLog;
};
