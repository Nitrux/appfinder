/*
 * SPDX-License-Identifier: BSD-3-Clause
 * Copyright 2025-2026 Nitrux Latinoamericana S.C.
 */

import QtQuick
import QtCore
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import org.mauikit.controls as Maui
import org.mauikit.filebrowsing as FB

import "widgets"
import "widgets/views"

Maui.ApplicationWindow {
    id: root

    function logInstalledRows(source, view, event) {
        console.info("[installed-rows]", source, event, "count", view.count, "contentY", view.contentY)
        for (const row of view.contentItem.children) {
            if (!row.label1 || !row.label2)
                continue
            const position = row.mapToItem(view, 0, 0)
            console.info("[installed-rows]", row, "index", row.diagnosticIndex,
                         "y", position.y, "height", row.height, "visible", row.visible,
                         "opacity", row.opacity, "hovered", row.hovered, row.label1.text, row.label2.text)
        }
    }

    onActiveChanged: {
        if (active && currentSection === 2)
            appHub.refreshDistroboxes()
        if (active && androidSection && !liveSession && androidApps.inventoryReset())
            androidApps.request("browse", currentSection === 6, {})
        else if (active && androidSection && !liveSession && androidMode === 1 && !androidApps.busy)
            androidApps.request("installed", currentSection === 6, {})
    }

    title: currentTitle
    color: "transparent"
    background: null

    property var requestedRemote: null
    property bool otherInstalledView: false
    readonly property bool androidSection: currentSection === 5 || currentSection === 6
    readonly property string androidRepository: currentSection === 6 ? "IzzyOnDroid" : "F-Droid"
    readonly property var sectionState: ({})
    property int androidCategoryLimit: 12
    property int androidMode: 0
    property string androidCategory: ""
    property int androidCategoryOrigin: 0
    property int currentSection: 1
    property string searchText: ""
    property string submittedQuery: ""
    property bool closeApproved: false
    readonly property bool searchAvailable: (androidSection && !liveSession) || currentSection <= 2 && !(currentSection === 1 && contentLoader.item && contentLoader.item.viewMode === AppHubPage.Builder)
    readonly property alias appSettings: settings

    Settings {
        id: settings
        category: "AppFinder"
        property bool izzyEnabled: false
        onIzzyEnabledChanged: {
            if (!izzyEnabled && root.currentSection === 6)
                root.applySection(5)
        }
        property bool showOtherRemotes: false
        onShowOtherRemotesChanged: {
            if (!showOtherRemotes) {
                root.requestedRemote = null
                if (root.currentSection === 3)
                    root.applySection(0)
            }
        }
        property bool sidebarVisible: true
        property bool refreshOnStartup: true
        property bool startInInstalledView: false
        property string flatpakSortMode: "name"
    }

    readonly property string currentTitle: androidSection ? androidRepository
                                           : currentSection === 0 ? qsTr("Flathub")
                                           : currentSection === 1 ? qsTr("NX AppHub")
                                                                  : currentSection === 3 ? qsTr("Other Remotes") : qsTr("Distrobox")

    readonly property var actionBarActions: [
        flathubExploreAction,
        flathubCategoriesAction,
        flathubInstalledAction,
        flathubUpdateAllAction,
        appHubExploreAction,
        appHubBuilderAction,
        appHubInstalledAction,
        appHubWikiAction,
        appHubRefreshAction,
        appHubRevealAction,
        distroboxCreateAction,
        distroboxLoadRootfulAction,
        distroboxStopAllAction,
        distroboxDeleteAllAction
    ]

    Action {
        id: distroboxCreateAction
        property bool actionVisible: root.currentSection === 2 && contentLoader.item !== null

        text: qsTr("Add Container")
        icon.name: "list-add"
        enabled: root.currentSection === 2 && contentLoader.item !== null && !appHub.busy
        onTriggered: contentLoader.item.createContainerRequested()
    }

    Action {
        id: distroboxLoadRootfulAction
        property bool actionVisible: root.currentSection === 2 && contentLoader.item !== null

        text: appHub.rootfulDistroboxesLoaded ? qsTr("Refresh Rootful Containers") : qsTr("Load Rootful Containers")
        icon.name: "lock"
        enabled: actionVisible && !appHub.busy
        onTriggered: appHub.loadRootfulDistroboxes()
    }

    Action {
        id: distroboxStopAllAction
        property bool actionVisible: root.currentSection === 2 && contentLoader.item !== null

        text: qsTr("Stop All Containers")
        icon.name: "media-playback-stop"
        enabled: actionVisible && appHub.distroboxModel.count > 0 && !appHub.busy
        onTriggered: appHub.stopAllDistroboxes()
    }

    Action {
        id: distroboxDeleteAllAction
        property bool actionVisible: root.currentSection === 2 && contentLoader.item !== null

        text: qsTr("Delete All Containers")
        icon.name: "edit-delete"
        Maui.Controls.status: Maui.Controls.Negative
        enabled: actionVisible && appHub.distroboxModel.count > 0 && !appHub.busy
        onTriggered: contentLoader.item.openDeleteAllContainersDialog()
    }

    Action {
        id: otherRemotesExploreAction
        text: qsTr("Explore Other Remotes")
        icon.name: "go-home"
        checkable: true
        checked: !root.otherInstalledView
        onTriggered: root.otherInstalledView = false
    }

    Action {
        id: otherRemotesInstalledAction
        text: qsTr("Applications from Other Sources")
        icon.name: "appfinder-library"
        checkable: true
        checked: root.otherInstalledView
        onTriggered: root.otherInstalledView = true
    }

    Action {
        id: browseFlatpakRefAction
        text: qsTr("Open Flatpak File")
        icon.name: "document-open"
        enabled: settings.showOtherRemotes && !appHub.busy
        onTriggered: flatpakRefPicker.createObject(root).open()
    }

    Component {
        id: flatpakRefPicker

        FB.FileDialog {
            mode: FB.FileDialog.Modes.Open
            singleSelection: true
            browser.settings.filters: ["*.flatpakref", "*.flatpakrepo"]
            onUrlsSelected: function(urls) {
                if (urls.length)
                    refDialog.showReference(appHub.prepareFlatpakFile(urls[0]))
            }
            onClosed: destroy()
        }
    }

    Action {
        id: flathubUpdateAllAction
        property bool actionVisible: root.currentSection === 0 && contentLoader.item !== null && contentLoader.item.installedView === true

        text: qsTr("Update All Flatpaks")
        icon.name: "appfinder-update-all"
        Maui.Controls.status: Maui.Controls.Positive
        enabled: actionVisible && !appHub.busy
                 && (appHub.flathubUpdatesModel.count > 0 || appHub.flathubRuntimeUpdatesModel.count > 0)
        onTriggered: appHub.updateAllFlatpaks()
    }

    Action {
        id: flathubExploreAction
        property bool actionVisible: root.currentSection === 0 && contentLoader.item !== null && typeof contentLoader.item.installedView !== "undefined"

        text: qsTr("Explore Flathub")
        icon.name: "go-home"
        checkable: true
        checked: root.currentSection === 0 && contentLoader.item !== null && contentLoader.item.installedView === false && contentLoader.item.categoriesView === false
        onTriggered: {
            root.searchText = ""
            if (contentLoader.item) {
                contentLoader.item.installedView = false
                contentLoader.item.categoriesView = false
                settings.startInInstalledView = false
            }
        }
    }

    Action {
        id: flathubCategoriesAction
        property bool actionVisible: root.currentSection === 0 && contentLoader.item !== null && typeof contentLoader.item.categoriesView !== "undefined"

        text: qsTr("Browse Categories")
        icon.name: "appfinder-flathub-store"
        checkable: true
        checked: root.currentSection === 0 && contentLoader.item !== null && contentLoader.item.categoriesView === true
        onTriggered: {
            root.searchText = ""
            if (contentLoader.item) {
                contentLoader.item.installedView = false
                contentLoader.item.categoriesView = true
                contentLoader.item.selectedCategory = ""
                settings.startInInstalledView = false
            }
        }
    }

    Action {
        id: flathubInstalledAction
        property bool actionVisible: root.currentSection === 0 && contentLoader.item !== null && typeof contentLoader.item.installedView !== "undefined"

        text: qsTr("Installed Flatpaks")
        icon.name: "appfinder-library"
        checkable: true
        checked: root.currentSection === 0 && contentLoader.item !== null && contentLoader.item.installedView === true
        onTriggered: {
            root.searchText = ""
            if (contentLoader.item) {
                contentLoader.item.installedView = true
                contentLoader.item.categoriesView = false
                settings.startInInstalledView = true
            }
        }
    }

    Action {
        id: appHubExploreAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined"

        text: qsTr("Explore NX AppHub")
        icon.name: "go-home"
        checkable: true
        checked: root.currentSection === 1 && contentLoader.item !== null && contentLoader.item.viewMode === AppHubPage.Recipes
        onTriggered: {
            root.searchText = ""
            if (contentLoader.item)
                contentLoader.item.requestViewMode(AppHubPage.Recipes)
        }
    }

    Action {
        id: appHubBuilderAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined" && contentLoader.item.viewMode !== AppHubPage.Installed

        text: qsTr("Personal Bundle Builder")
        icon.name: "run-build"
        checkable: true
        checked: root.currentSection === 1 && contentLoader.item !== null && contentLoader.item.viewMode === AppHubPage.Builder
        onTriggered: {
            root.searchText = ""
            appHub.search("")
            if (contentLoader.item)
                contentLoader.item.requestViewMode(AppHubPage.Builder)
        }
    }

    Action {
        id: appHubInstalledAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined" && contentLoader.item.viewMode !== AppHubPage.Builder

        text: qsTr("Installed AppBoxes")
        icon.name: "appfinder-appboxes"
        checkable: true
        checked: root.currentSection === 1 && contentLoader.item !== null && contentLoader.item.viewMode === AppHubPage.Installed
        onTriggered: {
            root.searchText = ""
            if (contentLoader.item)
                contentLoader.item.requestViewMode(AppHubPage.Installed)
        }
    }

    Action {
        id: appHubWikiAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined" && contentLoader.item.viewMode === AppHubPage.Builder

        text: qsTr("NX AppHub Wiki")
        icon.name: "help-contents"
        onTriggered: Qt.openUrlExternally("https://github.com/Nitrux/nx-apphub/wiki")
    }

    Action {
        id: appHubRefreshAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined" && contentLoader.item.viewMode === AppHubPage.Recipes

        text: qsTr("Refresh Apps Repo")
        icon.name: "appfinder-repo-apphub"
        enabled: root.currentSection === 1 && contentLoader.item !== null && contentLoader.item.viewMode === AppHubPage.Recipes && !appHub.busy
        onTriggered: appHub.refreshAppHubRepository()
    }

    Action {
        id: appHubBackAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined" && contentLoader.item.viewMode === AppHubPage.Builder && contentLoader.item.editingProject.length > 0

        text: qsTr("Back to NX AppHub")
        icon.name: "go-previous"
        enabled: root.currentSection === 1 && contentLoader.item !== null && contentLoader.item.viewMode === AppHubPage.Builder && contentLoader.item.editingProject.length > 0 && !appHub.busy
        onTriggered: contentLoader.item.closeEditor()
    }

    Action {
        id: appHubSaveAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined" && contentLoader.item.viewMode === AppHubPage.Builder && contentLoader.item.editingProject.length > 0

        text: qsTr("Save Bundle")
        icon.name: "document-save"
        enabled: root.currentSection === 1 && contentLoader.item !== null && contentLoader.item.viewMode === AppHubPage.Builder && contentLoader.item.projectIdValid && (contentLoader.item.editingProject.length === 0 || contentLoader.item.editorDirty) && !appHub.busy
        onTriggered: contentLoader.item.saveEditor()
    }

    Action {
        id: appHubBuildAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined" && contentLoader.item.viewMode === AppHubPage.Builder && contentLoader.item.editingProject.length > 0

        text: qsTr("Build Bundle")
        icon.name: "run-build"
        enabled: root.currentSection === 1 && contentLoader.item !== null && contentLoader.item.viewMode === AppHubPage.Builder && contentLoader.item.projectIdValid && !appHub.busy
        onTriggered: contentLoader.item.buildEditor()
    }

    Action {
        id: appHubRevealAction
        property bool actionVisible: root.currentSection === 1 && contentLoader.item !== null && typeof contentLoader.item.viewMode !== "undefined" && contentLoader.item.viewMode === AppHubPage.Builder && contentLoader.item.editingProject.length > 0 && contentLoader.item.artifactUrl.length > 0

        text: qsTr("Reveal Output")
        icon.name: "folder-open"
        enabled: root.currentSection === 1 && contentLoader.item !== null && contentLoader.item.viewMode === AppHubPage.Builder && contentLoader.item.editingProject.length > 0 && contentLoader.item.artifactUrl.length > 0 && !appHub.busy
        onTriggered: contentLoader.item.revealEditorOutput()
    }

    function applySection(section) {
        if ((section === 3 && !settings.showOtherRemotes) || (section === 6 && !settings.izzyEnabled))
            return
        if (section !== 3)
            otherInstalledView = false
        // The desktop catalogs share a search backend. Each Android source has its own view.
        const previous = androidSection ? currentSection : 0
        const next = section === 5 || section === 6 ? section : 0
        if (previous !== next) {
            searchTimer.stop()
            sectionState[previous] = { text: searchText, query: submittedQuery, mode: androidMode,
                                       category: androidCategory, origin: androidCategoryOrigin, limit: androidCategoryLimit }
            const saved = sectionState[next] || {}
            submittedQuery = saved.query || ""
            searchText = saved.text || ""
            if (next) {
                androidMode = saved.mode || 0
                androidCategory = saved.category || ""
                androidCategoryOrigin = saved.origin || 0
                androidCategoryLimit = saved.limit || 12
            }
        }
        currentSection = section
        if (section <= 2)
            appHub.currentSection = section
        if (sidebar.sideBar.collapsed)
            sidebar.sideBar.close()
    }

    function selectSection(section) {
        if (section === 4) {
            openSettingsDialog()
            return
        }
        if (section === 1 && currentSection === section && contentLoader.item) {
            root.searchText = ""
            contentLoader.item.requestViewMode(AppHubPage.Recipes)
            return
        }
        if (currentSection === 1 && section !== 1 && contentLoader.item) {
            contentLoader.item.requestSectionLeave(section)
            return
        }
        applySection(section)
    }

    Connections {
        target: appHub
        function onRemoteRemovalFinished(name, systemWide, error) {
            if (error) {
                Maui.App.rootComponent.notify("dialog-error", qsTr("Removal failed"), error)
                return
            }
            if (appHub.flatpakRepositories.length === 0)
                settings.showOtherRemotes = false
            const page = root.currentSection === 3 ? contentLoader.item : null
            if (page && page.selected && page.selected.name === name && page.selected.systemWide === systemWide)
                page.selected = null
        }
    }

    function openSettingsDialog() {
        const dialog = settingsDialogComponent.createObject(root)
        dialog.open()
    }

    function submitSearch() {
        root.submittedQuery = root.searchText.trim()
        if (root.androidSection) {
            if (contentLoader.item)
                contentLoader.item.updateList()
        } else if (root.searchAvailable)
            appHub.search(root.submittedQuery)
    }

    onClosing: function(close) {
        if (!root.closeApproved && root.currentSection === 1 && contentLoader.item && contentLoader.item.hasUnsavedChanges) {
            close.accepted = false
            contentLoader.item.requestClose()
        }
    }

    Component.onCompleted: {
        if (settings.showOtherRemotes)
            appHub.refreshOtherRemotes()
        if (openDistroboxView)
            root.applySection(2)
        if (openedFlatpakRef.identifier || openedFlatpakRef.error)
            refDialog.showReference(openedFlatpakRef)
        appHub.flatpakSortMode = settings.flatpakSortMode
        if (settings.refreshOnStartup)
            appHub.refresh()
    }

    Maui.InfoDialog {
        id: refDialog
        Binding {
            target: refDialog.footer.contentItem
            property: "layoutDirection"
            value: Qt.RightToLeft
        }
        template.iconSource: phase === "error" ? "emblem-error" : phase === "success" ? "emblem-success" : ""
        padding: 0
        spacing: Maui.Style.space.small
        width: parent ? Math.min(implicitWidth, parent.width - leftMargin - rightMargin) : implicitWidth
        height: parent ? Math.min(implicitHeight, parent.height - topMargin - bottomMargin) : implicitHeight
        Binding {
            target: refDialog.contentItem
            property: "rightPadding"
            value: Maui.Style.contentMargins + refDialog.contentItem.effectiveScrollBarWidth
        }
        Binding {
            target: refDialog.footer
            property: "padding"
            value: Maui.Style.contentMargins
        }
        property var reference: ({})
        property string phase: "confirm"
        property string failure: ""

        function showReference(details) {
            reference = details
            failure = details.error || ""
            phase = failure ? "error" : details.repository && details.knownRemote ? "success" : "confirm"
            open()
        }

        readonly property bool repository: reference.repository === true
        title: repository ? qsTr("Add Flatpak Remote") : qsTr("Install Flatpak")
        modal: true
        template.label2.textFormat: Text.PlainText
        message: {
            if (phase === "error")
                return failure
            if (phase === "success") {
                if (repository)
                    return reference.knownRemote ? qsTr("This remote is already configured.") : qsTr("Remote added.")
                return qsTr("%1 was installed.").arg(reference.name)
            }
            return ""
        }
        closePolicy: phase === "installing" ? Popup.NoAutoClose : Popup.CloseOnEscape
        standardButtons: Dialog.Cancel | Dialog.Apply

        Component.onCompleted: {
            const apply = standardButton(Dialog.Apply)
            apply.text = Qt.binding(() => {
                if (phase === "success")
                    return repository ? qsTr("View Remote") : qsTr("View in Manage Flatpaks")
                if (phase === "installing")
                    return repository ? qsTr("Adding…") : qsTr("Installing…")
                return repository ? qsTr("Add Remote") : qsTr("Install")
            })
            apply.visible = Qt.binding(() => phase !== "error"
                && (phase !== "success" || reference.flathub || settings.showOtherRemotes))
            apply.enabled = Qt.binding(() => phase === "success" || (phase === "confirm" && !appHub.busy))
            const cancel = standardButton(Dialog.Cancel)
            cancel.text = Qt.binding(() => phase === "confirm" ? qsTr("Cancel") : qsTr("Close"))
            cancel.visible = Qt.binding(() => phase !== "installing")
        }

        onApplied: {
            if (refDialog.phase === "success") {
                refDialog.close()
                root.searchText = ""
                if (refDialog.repository) {
                    const official = refDialog.reference.flathub === true
                    if (!official)
                        root.requestedRemote = { name: refDialog.reference.identifier, systemWide: false }
                    root.selectSection(official ? 0 : 3)
                    if (!official && root.currentSection === 3 && root.requestedRemote)
                        contentLoader.item.openRequestedRemote()
                    return
                }
                if (!refDialog.reference.flathub) {
                    root.otherInstalledView = true
                    root.selectSection(3)
                    return
                }
                settings.startInInstalledView = true
                root.selectSection(0)
                if (root.currentSection === 0)
                    flathubInstalledAction.trigger()
            } else {
                refDialog.phase = "installing"
                appHub.applyFlatpakFile()
            }
        }

        Maui.FlexSectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            visible: refDialog.phase === "confirm" || refDialog.phase === "installing"
            Layout.fillWidth: true
            iconSource: refDialog.repository ? "folder-remote" : "application-x-flatpak"
            label1.text: refDialog.reference.name || ""
            label1.textFormat: Text.PlainText
            label1.wrapMode: Text.Wrap
            label2.text: refDialog.repository ? qsTr("Add for the current user • %1").arg(refDialog.reference.identifier || "")
                                              : qsTr("Install for the current user • %1").arg(refDialog.reference.identifier || "")
            label2.textFormat: Text.PlainText
            label2.wrapMode: Text.Wrap
        }

        Maui.FlexSectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            visible: refDialog.phase === "confirm" || refDialog.phase === "installing"
            Layout.fillWidth: true
            label1.text: !refDialog.repository && !refDialog.reference.knownRemote
                         ? qsTr("Remote that Flatpak may add") : qsTr("Remote")
            label2.text: refDialog.reference.url || ""
            label2.textFormat: Text.PlainText
            label2.wrapMode: Text.Wrap
        }

        Maui.FlexSectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            visible: (refDialog.phase === "confirm" || refDialog.phase === "installing") && (!refDialog.repository && !!refDialog.reference.runtimeRepo)
            label1.text: qsTr("Runtime remote that Flatpak may add")
            label2.text: refDialog.reference.runtimeRepo || ""
            label2.textFormat: Text.PlainText
            label2.wrapMode: Text.Wrap
        }

        Maui.FlexSectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            visible: (refDialog.phase === "confirm" || refDialog.phase === "installing") && (refDialog.repository)
            iconSource: "emblem-warning"
            label1.text: qsTr("Outside Nitrux support")
            label2.text: qsTr("Nitrux does not vet or support third-party remotes or their applications.")
            label2.wrapMode: Text.Wrap
        }

        RowLayout {
            visible: (refDialog.phase === "confirm" || refDialog.phase === "installing") && (refDialog.phase === "installing")
            ActionBusyIndicator { running: refDialog.phase === "installing" }
            Label {
                text: refDialog.repository ? qsTr("Adding remote…") : appHub.flatpakUpdateProgress >= 0
                      ? qsTr("Installing… %1%").arg(appHub.flatpakUpdateProgress) : qsTr("Installing…")
            }
        }


        Connections {
            target: appHub
            function onFlatpakOperationFinished(identifier, action, success, error) {
                if (refDialog.phase === "installing" && identifier === refDialog.reference.identifier && action === (refDialog.repository ? "add-repository" : "install")) {
                    refDialog.failure = error
                    refDialog.phase = success ? "success" : "error"
                }
            }
        }
    }

    Maui.WindowBlur {
        view: root
        geometry: Qt.rect(0, 0, root.width, root.height)
        windowRadius: Maui.Style.radiusV
        enabled: true
    }

    Rectangle {
        anchors.fill: parent
        color: Maui.Theme.backgroundColor
        opacity: 0.76
        radius: Maui.Style.radiusV
    }

    Maui.SideBarView {
        id: sidebar
        anchors.fill: parent
        sideBar.preferredWidth: Maui.Style.units.gridUnit * 12
        sideBar.minimumWidth: Maui.Style.units.gridUnit * 12
        sideBar.animationDuration: Maui.Style.units.longDuration
        sideBar.autoShow: settings.sidebarVisible
        sideBar.autoHide: true
        sideBar.floats: sideBar.collapsed
        background: null
        Maui.Theme.colorSet: Maui.Theme.View

        sideBarContent: Item {
            anchors.fill: parent
            anchors.margins: Maui.Style.contentMargins
            anchors.rightMargin: 0

            NavigationSidebar {
                anchors.fill: parent
                anchors.rightMargin: 0
                currentSection: root.currentSection
                showIzzy: settings.izzyEnabled
                showOtherRemotes: settings.showOtherRemotes
                remoteBusy: appHub.busy
                repositories: appHub.flatpakRepositories
                selectedRemote: root.currentSection === 3 && contentLoader.item ? contentLoader.item.selected : null
                onRemoteSelected: function(remote) {
                    root.requestedRemote = remote
                    root.selectSection(3)
                    if (root.currentSection === 3 && root.requestedRemote && contentLoader.item)
                        contentLoader.item.openRequestedRemote()
                }
                onSectionSelected: function(section) { root.selectSection(section) }
            }
        }

        Connections {
            target: sidebar.sideBar
            function onOpened() { settings.sidebarVisible = true }
            function onClosed() { settings.sidebarVisible = false }
        }

        Maui.PageLayout {
            id: page
            anchors.fill: parent
            clip: true
            background: null

            readonly property bool compactSearch: width < Maui.Style.units.gridUnit * 42
            readonly property bool detailsVisible: contentLoader.item !== null
                                                   && typeof contentLoader.item.detailVisible !== "undefined"
                                                   && contentLoader.item.detailVisible

            readonly property Item toolbarFlickable: {
                let item = headBar.layout
                while (item && item !== headBar) {
                    if (typeof item.contentX === "number" && typeof item.contentWidth === "number")
                        return item
                    item = item.parent
                }
                return null
            }

            altHeader: Maui.Handy.isMobile
            Maui.Controls.showCSD: true

            headBar.visible: true
            headBar.forceCenterMiddleContent: root.searchAvailable && !page.detailsVisible && !page.compactSearch

            // The empty middle section can retain its allocated width in the row's implicit width.
            Binding {
                target: page.toolbarFlickable ? page.toolbarFlickable.parent : null
                property: "contentWidth"
                when: root.currentSection === 1 && contentLoader.item !== null
                      && contentLoader.item.viewMode === AppHubPage.Builder
                value: page.headBar.layout.Layout.minimumWidth
                restoreMode: Binding.RestoreBindingOrValue
            }

            Binding {
                target: page.headBar.middleLayout.parent.Layout
                property: "preferredWidth"
                when: !root.searchAvailable || page.detailsVisible
                value: 0
                restoreMode: Binding.RestoreBindingOrValue
            }

            Binding {
                target: page.headBar.Maui.Controls
                property: "showCSD"
                value: page.Maui.Controls.showCSD && !page.altHeader
                       && Maui.CSD.enabled && Maui.Handy.formFactor === Maui.Handy.Desktop
                       && root.visibility !== Window.FullScreen
                restoreMode: Binding.RestoreBindingOrValue
            }
            headBar.preferredHeight: Maui.Style.rowHeightAlt
            headBar.topPadding: Maui.Style.defaultPadding
            headBar.bottomPadding: Maui.Style.defaultPadding
            headerMargins: Maui.Handy.isMobile ? 0 : Maui.Style.contentMargins
            footerMargins: headerMargins
            footBar.preferredHeight: Maui.Style.rowHeightAlt
            footBar.topPadding: Maui.Style.defaultPadding
            footBar.bottomPadding: Maui.Style.defaultPadding

            Maui.Theme.colorSet: Maui.Theme.View

            headBar.leftContent: [
                ToolButton {
                    text: qsTr("Toggle Sidebar")
                    display: AbstractButton.IconOnly
                    icon.name: sidebar.sideBar.visible ? "sidebar-collapse" : "sidebar-expand"
                    id: _sidebarToggleButton
                    checked: sidebarOpen
                    property bool sidebarOpen: sidebar.sideBar.visible

                    Connections {
                        target: sidebar.sideBar
                        function onOpened() { _sidebarToggleButton.sidebarOpen = true }
                        function onClosed() { _sidebarToggleButton.sidebarOpen = false }
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Toggle navigation")
                    onClicked: {
                        const nextVisible = !sidebar.sideBar.visible
                        if (nextVisible)
                            sidebar.sideBar.open()
                        else
                            sidebar.sideBar.close()
                    }
                },

                ToolSeparator {
                    topPadding: toolbarSeparator.topPadding
                    bottomPadding: toolbarSeparator.bottomPadding
                },

                ToolButton {
                    visible: page.detailsVisible || (root.androidSection && contentLoader.item && !!contentLoader.item.category)
                    text: qsTr("Back")
                    display: AbstractButton.IconOnly
                    icon.name: "go-previous"
                    ToolTip.visible: hovered
                    ToolTip.text: text
                    onClicked: {
                        if (page.detailsVisible)
                            contentLoader.item.closeDetails()
                        else
                            contentLoader.item.showMode(contentLoader.item.categoryOrigin)
                    }
                },

                ToolButton {
                    visible: root.currentSection === 3 && !page.detailsVisible && contentLoader.item && !!contentLoader.item.selected
                    enabled: !appHub.busy
                    text: qsTr("All Remotes")
                    display: ToolButton.IconOnly
                    icon.name: "go-previous"
                    ToolTip.visible: hovered
                    ToolTip.text: text
                    onClicked: {
                        contentLoader.item.selected = null
                        contentLoader.item.feedback = ""
                    }
                },

                ToolButton {
                    visible: root.currentSection === 0
                             && contentLoader.item !== null
                             && !page.detailsVisible
                             && typeof contentLoader.item.categoriesView !== "undefined"
                             && contentLoader.item.categoriesView
                             && !contentLoader.item.searchActive
                             && contentLoader.item.selectedCategory.length > 0
                    text: qsTr("All Categories")
                    display: AbstractButton.IconOnly
                    icon.name: "go-previous"
                    ToolTip.visible: hovered
                    ToolTip.text: text
                    onClicked: {
                        contentLoader.item.selectedCategory = ""
                        contentLoader.item.selectedSubcategory = ""
                    }
                },

                ToolButton {
                    visible: root.currentSection === 1
                             && contentLoader.item !== null
                             && typeof contentLoader.item.viewMode !== "undefined"
                             && contentLoader.item.viewMode === AppHubPage.Builder
                             && appHubBackAction.actionVisible
                    action: appHubBackAction
                    display: AbstractButton.IconOnly
                    ToolTip.visible: hovered
                    ToolTip.text: text
                },

                ToolSeparator {
                    visible: appHubBackAction.actionVisible
                    topPadding: toolbarSeparator.topPadding
                    bottomPadding: toolbarSeparator.bottomPadding
                },

                ToolButton {
                    visible: root.currentSection === 1
                             && contentLoader.item !== null
                             && typeof contentLoader.item.viewMode !== "undefined"
                             && contentLoader.item.viewMode === AppHubPage.Builder
                    action: appHubSaveAction
                    display: AbstractButton.IconOnly
                    ToolTip.visible: hovered
                    ToolTip.text: text
                },

                ToolButton {
                    visible: root.currentSection === 1
                             && contentLoader.item !== null
                             && typeof contentLoader.item.viewMode !== "undefined"
                             && contentLoader.item.viewMode === AppHubPage.Builder
                    action: appHubBuildAction
                    display: AbstractButton.IconOnly
                    ToolTip.visible: hovered
                    ToolTip.text: text
                }
            ]

            middleContent: [
                Maui.SearchField {
                    id: globalSearch
                    Layout.fillWidth: page.compactSearch
                    Layout.preferredWidth: Math.min(Maui.Style.units.gridUnit * 18,
                                                    Math.max(leftPadding + rightPadding,
                                                             page.headBar.layout.width
                                                             - page.headBar.leftLayout.implicitWidth
                                                             - page.headBar.rightLayout.implicitWidth
                                                             - page.headBar.layout.spacing * 2))
                    Layout.maximumWidth: Maui.Style.units.gridUnit * 26
                    Layout.alignment: Qt.AlignCenter
                    visible: root.searchAvailable && !page.detailsVisible
                    enabled: visible
                    placeholderText: qsTr("Search %1...").arg(root.currentTitle)
                    text: root.searchText

                    onTextChanged: {
                        root.searchText = text
                        if (!text.trim()) {
                            searchTimer.stop()
                            if (root.submittedQuery)
                                root.submitSearch()
                        } else if (root.currentSection === 2) {
                            searchTimer.restart()
                        }
                    }
                    onAccepted: {
                        searchTimer.stop()
                        root.submitSearch()
                    }
                }
            ]

            headBar.rightContent: [
                ToolSeparator {
                    id: toolbarSeparator
                    visible: root.currentSection === 0 && !page.detailsVisible
                    bottomPadding: Maui.Style.space.small + Maui.Style.space.tiny
                    topPadding: Maui.Style.space.small + Maui.Style.space.tiny
                },

                Maui.ToolButtonMenu {
                    icon.name: "overflow-menu"
                    visible: root.currentSection === 0 && !page.detailsVisible

                    Menu {
                        title: qsTr("Sort Installed Flatpaks")
                        icon.name: "view-sort"
                        enabled: root.currentSection === 0 && contentLoader.item !== null && contentLoader.item.installedView
                        Maui.Controls.component: Component {
                            Item {
                                visible: false
                            }
                        }

                        MenuItem {
                            text: qsTr("Name")
                            checkable: true
                            autoExclusive: true
                            checked: appHub.flatpakSortMode === "name"
                            onTriggered: {
                                settings.flatpakSortMode = "name"
                                appHub.flatpakSortMode = "name"
                            }
                        }

                        MenuItem {
                            text: qsTr("Size")
                            checkable: true
                            autoExclusive: true
                            checked: appHub.flatpakSortMode === "size"
                            onTriggered: {
                                settings.flatpakSortMode = "size"
                                appHub.flatpakSortMode = "size"
                            }
                        }
                    }

                    MenuItem {
                        text: qsTr("Settings")
                        icon.name: "settings-configure"
                        onTriggered: root.selectSection(4)
                    }

                    MenuItem {
                        text: qsTr("About")
                        icon.name: "documentinfo"
                        onTriggered: Maui.App.aboutDialog()
                    }
                },

                ToolSeparator {
                    visible: root.currentSection === 1 || root.currentSection === 2
                    orientation: Qt.Vertical
                    topPadding: toolbarSeparator.topPadding
                    bottomPadding: toolbarSeparator.bottomPadding
                },

                Maui.ToolButtonMenu {
                    id: overflowButton
                    icon.name: "overflow-menu"
                    visible: root.currentSection !== 0 || page.detailsVisible

                    Instantiator {
                        model: root.androidSection && !liveSession && !page.detailsVisible ? 1 : 0
                        delegate: MenuItem {
                            enabled: !androidApps.busy
                            text: qsTr("Refresh %1 catalog").arg(root.androidRepository)
                            icon.name: "view-refresh"
                            onTriggered: contentLoader.item.request("refresh")
                        }
                        onObjectAdded: (index, object) => overflowButton.menu.insertItem(index, object)
                        onObjectRemoved: (index, object) => overflowButton.menu.removeItem(object)
                    }

                    MenuItem {
                        text: qsTr("Settings")
                        icon.name: "settings-configure"
                        onTriggered: root.selectSection(4)
                    }

                    MenuItem {
                        text: qsTr("About")
                        icon.name: "documentinfo"
                        onTriggered: Maui.App.aboutDialog()
                    }
                }
            ]

            Loader {
                id: contentLoader
                active: !root.androidSection || !liveSession
                anchors.fill: parent
                sourceComponent: root.currentSection === 0 ? flathubPage
                                 : root.currentSection === 1 ? appHubPage
                                 : root.androidSection ? androidPage
                                 : root.currentSection === 3 ? otherRemotesPage
                                                              : distroboxPage
            }
            Maui.Holder {
                anchors.fill: parent
                visible: root.androidSection && liveSession
                title: qsTr("Limited functionality in Live sessions")
                body: qsTr("To use Waydroid, install Nitrux on a physical computer.")
            }
            AppFinderActionBar {
                id: actionBar
                visible: !page.detailsVisible
                         && (!root.androidSection || (contentLoader.item && androidApps.categories.length > 0))
                         && (root.currentSection !== 3 || !contentLoader.item || !contentLoader.item.selected)
                z: 1
                anchors.fill: parent
                dragTarget: actionBar
                actions: root.androidSection ? (contentLoader.item?.navigation ?? [])
                         : root.currentSection === 3 ? [otherRemotesExploreAction, otherRemotesInstalledAction, browseFlatpakRefAction] : root.actionBarActions
            }
        }
    }

    Timer {
        id: searchTimer
        interval: 250
        repeat: false
        onTriggered: if (root.currentSection === 2) root.submitSearch()
    }

    Connections {
        id: androidOperations
        target: androidApps
        property var pendingUpdates: []
        property bool includeIzzy: false

        function updateAll(updates, izzy) {
            pendingUpdates = updates.slice()
            includeIzzy = izzy
            updateNext()
        }

        function updateNext() {
            if (!androidApps.busy && pendingUpdates.length)
                androidApps.request("update", includeIzzy, pendingUpdates.shift())
        }

        function onChanged() { updateNext() }
        function onSetupCompleted() {
            Maui.App.rootComponent.notify("appfinder-android", "Waydroid", qsTr("Waydroid is ready."))
        }
        function onLaunchUnconfirmed() {
            Maui.App.rootComponent.notify("dialog-warning", "Waydroid", qsTr("If Android is locked, unlock it to open the application."))
        }
        function onOperationError(action, name, unconfirmed) {
            pendingUpdates = []
            let message
            if (unconfirmed) {
                message = action === "install"
                    ? qsTr("Android couldn’t confirm the installation. Check your installed apps before trying again.")
                    : qsTr("Android couldn’t confirm the change.")
            } else {
                switch (action) {
                case "install": message = qsTr("Couldn’t install the app."); break
                case "update": message = qsTr("Couldn’t update the app."); break
                case "remove": message = qsTr("Couldn’t remove the app."); break
                case "launch": message = qsTr("Couldn’t open the app."); break
                default: message = qsTr("Couldn’t load the latest catalog.")
                }
            }
            Maui.App.rootComponent.notify("dialog-error", name || "Waydroid", message)
        }
    }

    Component {
        id: androidPage

        Maui.Page {
            id: androidView
            background: null
            headBar.visible: false
            property var selected: null
            readonly property bool detailVisible: !!selected
            readonly property bool izzy: root.currentSection === 6
            property bool catalogReady: false

            function categoryLabel(name) {
                if (!izzy) return name
                switch (name) {
                case "Automation": return qsTranslate("IzzyOnDroidCategory", "Automation")
                case "Connectivity": return qsTranslate("IzzyOnDroidCategory", "Connectivity")
                case "Development": return qsTranslate("IzzyOnDroidCategory", "Development")
                case "Food": return qsTranslate("IzzyOnDroidCategory", "Food")
                case "Games": return qsTranslate("IzzyOnDroidCategory", "Games")
                case "Graphics": return qsTranslate("IzzyOnDroidCategory", "Graphics")
                case "Internet": return qsTranslate("IzzyOnDroidCategory", "Internet")
                case "Messaging": return qsTranslate("IzzyOnDroidCategory", "Messaging")
                case "Money": return qsTranslate("IzzyOnDroidCategory", "Money")
                case "Multimedia": return qsTranslate("IzzyOnDroidCategory", "Multimedia")
                case "Navigation": return qsTranslate("IzzyOnDroidCategory", "Navigation")
                case "Office": return qsTranslate("IzzyOnDroidCategory", "Office")
                case "Phone & SMS": return qsTranslate("IzzyOnDroidCategory", "Phone & SMS")
                case "Reading": return qsTranslate("IzzyOnDroidCategory", "Reading")
                case "Religion": return qsTranslate("IzzyOnDroidCategory", "Religion")
                case "Science & Education": return qsTranslate("IzzyOnDroidCategory", "Science & Education")
                case "Security": return qsTranslate("IzzyOnDroidCategory", "Security")
                case "Social Network": return qsTranslate("IzzyOnDroidCategory", "Social Network")
                case "Sports & Health": return qsTranslate("IzzyOnDroidCategory", "Sports & Health")
                case "System": return qsTranslate("IzzyOnDroidCategory", "System")
                case "Theming": return qsTranslate("IzzyOnDroidCategory", "Theming")
                case "Time": return qsTranslate("IzzyOnDroidCategory", "Time")
                case "Weather": return qsTranslate("IzzyOnDroidCategory", "Weather")
                case "Writing": return qsTranslate("IzzyOnDroidCategory", "Writing")
                case "Xposed": return qsTranslate("IzzyOnDroidCategory", "Xposed")
                default: return name
                }
            }

            function closeDetails() { selected = null }
            function openDetails(identifier) {
                const current = androidApps.details(identifier)
                selected = current.identifier ? current : null
                androidDetails.flickable.contentY = androidDetails.flickable.originY
            }
            function request(action, app) {
                if ((action === "launch" || (action === "refresh" && androidApps.lastSync > 0)) && androidApps.needsSetup())
                    confirm(action, app)
                else
                    androidApps.request(action, izzy, app || {})
            }
            readonly property int mode: root.androidMode
            readonly property string category: root.androidCategory
            readonly property int categoryOrigin: root.androidCategoryOrigin
            property var updates: []
            property string completedUpdate: ""
            NumberAnimation {
                id: androidUpdateRemoval
                property: "opacity"
                to: 0
                duration: Maui.Style.units.longDuration
                easing.type: Easing.InOutQuad
                onStopped: {
                    target = null
                    androidUpdateRows.model = androidView.updates
                }
            }
            property var categoryApps: []
            readonly property int categoryLimit: root.androidCategoryLimit
            readonly property bool browsingCategory: !!category && !query
            readonly property var shownApps: categoryApps.slice(0, categoryLimit)
            readonly property string query: root.submittedQuery
            ListModel { id: androidResults }
            readonly property bool exploring: mode === 0 && !category && !query && androidApps.sections.length > 0
            readonly property bool installedView: mode === 1 && !query
            readonly property bool directory: mode === 3 && !category && !query
            readonly property list<Action> navigation: [
                Action {
                    text: qsTr("Explore %1").arg(root.androidRepository)
                    icon.name: "go-home"
                    checkable: true
                    checked: androidView.mode === 0
                    onTriggered: androidView.showMode(0)
                },
                Action {
                    text: qsTr("Browse Categories")
                    icon.name: "appfinder-flathub-store"
                    checkable: true
                    checked: androidView.mode === 3
                    onTriggered: androidView.showMode(3)
                },
                Action {
                    text: qsTr("Installed")
                    icon.name: "appfinder-library"
                    checkable: true
                    checked: androidView.mode === 1
                    onTriggered: androidView.showMode(1)
                },
                Action {
                    property bool actionVisible: androidView.installedView
                    text: qsTr("Update All Android Apps")
                    icon.name: "appfinder-update-all"
                    Maui.Controls.status: Maui.Controls.Positive
                    enabled: actionVisible && !androidApps.busy && androidView.updates.length > 0
                    onTriggered: androidOperations.updateAll(androidView.updates, androidView.izzy)
                }
            ]

            function showMode(nextMode, name = "") {
                if (name) root.androidCategoryOrigin = mode
                root.searchText = ""
                root.androidMode = nextMode
                if (nextMode === 1) request("installed")
                root.androidCategory = name
                root.androidCategoryLimit = 12
                discovery.flickable.contentY = discovery.flickable.originY
                updateList()
                androidGrid.flickable.contentY = androidGrid.flickable.originY
            }
            function updateList() {
                if (!catalogReady) return
                androidResults.clear()
                if (!query) {
                    const rows = exploring || directory ? [] : androidApps.filter("", category, mode)
                    installedAndroid.model = installedView ? rows : []
                    const nextUpdates = installedView ? rows.filter(app => app.update) : []
                    const removedIndex = completedUpdate && installedView && !detailVisible
                        && rows.some(app => app.identifier === completedUpdate && !app.update)
                        ? updates.findIndex(app => app.identifier === completedUpdate) : -1
                    completedUpdate = ""
                    androidUpdateRemoval.stop()
                    updates = nextUpdates
                    const removedRow = removedIndex >= 0 ? androidUpdateRows.itemAt(removedIndex) : null
                    if (removedRow) {
                        androidUpdateRemoval.target = removedRow
                        androidUpdateRemoval.start()
                    } else {
                        androidUpdateRows.model = updates
                    }
                    categoryApps = category ? rows : []
                    androidGrid.model = installedView || category ? [] : rows
                    return
                }

                for (const app of androidApps.filter(query, category, mode)) {
                    androidResults.append({
                        identifier: app.identifier, name: app.name, summary: app.summary,
                        icon: app.icon, iconUrl: app.iconUrl, screenshot: app.screenshots[0] || "",
                        status: app.installed ? "Installed" : "",
                        actionText: app.update ? qsTr("Update") : app.actionText
                    })
                }
                androidSearch.flickable.contentY = androidSearch.flickable.originY
            }
            function confirm(action, item) {
                confirmation.operation = action
                confirmation.app = item || {}
                confirmation.open()
            }
            function performAction(item) {
                if (item.installed && item.update)
                    request("update", item)
                else if (item.installed)
                    request("remove", item)
                else if (androidApps.needsSetup())
                    confirm("install", item)
                else
                    request("install", item)
            }
            Component.onCompleted: {
                catalogReady = true
                request(mode === 1 ? "installed" : "browse")
                updateList()
            }
            onIzzyChanged: if (catalogReady && root.androidSection) {
                closeDetails()
                confirmation.close()
                request(mode === 1 ? "installed" : "browse")
                updateList()
                highlights.slide = 0
                discovery.flickable.contentY = discovery.flickable.originY
                androidCategories.flickable.contentY = androidCategories.flickable.originY
            }
            Connections {
                target: androidApps
                function onCatalogChanged() {
                    androidView.completedUpdate = androidApps.operationAction === "android-update"
                        && androidView.installedView ? androidApps.operationIdentifier : ""
                    if (androidView.installedView)
                        androidView.updateList()
                    else
                        Qt.callLater(androidView.updateList)
                    if (androidView.selected) {
                        const current = androidApps.details(androidView.selected.identifier)
                        androidView.selected = current.identifier ? current : null
                    }
                }
            }
            Maui.Holder {
                id: androidRefresh
                parent: androidInstalledScroll.visible ? installedRefreshSlot
                      : discovery.visible ? discoveryRefreshSlot : catalogRefreshSlot
                anchors.fill: parent
                readonly property bool refreshing: androidApps.catalogBusy && !confirmation.settingUp
                         && !(androidGrid.loadingCatalog && (androidGrid.visible || androidSearch.visible))
                title: qsTr("Loading the %1 catalog…").arg(root.androidRepository)
                body: qsTr("Reading application details…")
                content: Maui.ProgressIndicator {
                    id: androidRefreshProgress
                    visible: androidRefresh.visible
                    width: androidRefresh.width * 0.7
                    Binding {
                        target: androidRefreshProgress.background
                        property: "radius"
                        value: Maui.Style.radiusV
                    }
                }
            }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Maui.Style.contentMargins
                spacing: Maui.Style.space.small
                Maui.ScrollColumn {
                    id: discovery
                    padding: 0
                    visible: (androidView.exploring || androidView.browsingCategory) && !androidView.detailVisible
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: Maui.Style.space.big

                    function forwardGridWheel(wheel) {
                        const usePixelDelta = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                        const horizontalDelta = usePixelDelta ? wheel.pixelDelta.x : wheel.angleDelta.x
                        const verticalDelta = usePixelDelta ? wheel.pixelDelta.y : wheel.angleDelta.y

                        if (Math.abs(verticalDelta) < Math.abs(horizontalDelta)) {
                            wheel.accepted = false
                            return
                        }

                        const pageFlickable = discovery.flickable
                        const maximumContentY = Math.max(0, pageFlickable.contentHeight - pageFlickable.height)
                        pageFlickable.contentY = Math.max(0, Math.min(maximumContentY, pageFlickable.contentY - verticalDelta))
                        wheel.accepted = true
                    }

                    Maui.SectionHeader {
                        Layout.fillWidth: true
                        text1: androidView.categoryLabel(androidView.category) || qsTr("Explore %1").arg(root.androidRepository)
                        text2: androidView.browsingCategory
                            ? qsTr("Showing %1 applications from %2.").arg(androidView.shownApps.length).arg(root.androidRepository)
                            : qsTr("Find and install Android apps and games with Waydroid.")
                        label2.wrapMode: Text.Wrap
                    }

                    Item {
                        id: discoveryRefreshSlot
                        visible: androidRefresh.parent === discoveryRefreshSlot && androidRefresh.refreshing
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(androidRefresh.implicitHeight, discovery.availableHeight - y)
                    }

                    Rectangle {
                        id: highlights
                        Layout.fillWidth: true
                        readonly property var slides: androidView.browsingCategory ? androidView.categoryApps.slice(0, 12) : androidApps.featured
                        visible: slides.length > 0
                        color: Maui.Theme.alternateBackgroundColor
                        radius: Maui.Style.radiusV
                        border.color: Maui.Theme.backgroundColor
                        implicitHeight: featuredLayout.implicitHeight + featuredLayout.anchors.margins * 2

                        readonly property string accent: androidArtwork.accent
                        readonly property bool showScreenshots: width >= Maui.Style.units.gridUnit * 42
                        function prepareSlides() {
                            if (!visible || !app) return
                            androidArtwork.prepare(app, slides[(slide + 1) % slides.length], showScreenshots)
                        }
                        onAppChanged: prepareSlides()
                        onShowScreenshotsChanged: prepareSlides()
                        onVisibleChanged: prepareSlides()
                        readonly property color bannerBackground: Maui.ColorUtils.tintWithAlpha(Maui.Theme.alternateBackgroundColor,
                                                                                                accent || Maui.Theme.alternateBackgroundColor, 0.28)
                        readonly property color bannerForeground: Maui.ColorUtils.brightnessForColor(bannerBackground) === Maui.ColorUtils.Light
                                                                  ? "#20202a" : "#ffffff"
                        readonly property color bannerSecondaryForeground: Maui.ColorUtils.tintWithAlpha(bannerForeground, bannerBackground, 0.55)
                        property int slide: 0
                        readonly property var app: slides[slide] || slides[0] || null
                        Timer {
                            interval: 6500
                            repeat: true
                            running: highlights.visible && highlights.slides.length > 1
                            onTriggered: highlights.slide = (highlights.slide + 1) % highlights.slides.length
                        }

                        ColumnLayout {
                            id: featuredLayout
                            anchors.fill: parent
                            anchors.margins: androidView.browsingCategory ? 0 : Maui.Style.contentMargins
                            spacing: Maui.Style.space.small

                            Maui.SectionHeader {
                                Layout.fillWidth: true
                                visible: !androidView.browsingCategory
                                text1: qsTr("Featured")
                                text2: qsTr("Recently updated apps from %1.").arg(root.androidRepository)
                                label2.wrapMode: Text.Wrap
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: Maui.Style.units.gridUnit * 16
                                radius: Maui.Style.radiusV
                                color: highlights.bannerBackground
                                border.color: Maui.ColorUtils.tintWithAlpha(highlights.bannerBackground, highlights.bannerForeground, 0.18)

                                RowLayout {
                                    anchors.fill: parent
                                    spacing: Maui.Style.space.medium
                                    TapHandler {
                                        onTapped: if (highlights.app) androidView.openDetails(highlights.app.identifier)
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        spacing: Maui.Style.space.small
                                        Maui.IconItem {
                                            iconSource: highlights.app ? highlights.app.icon : ""
                                            Layout.alignment: Qt.AlignHCenter
                                            Layout.preferredWidth: Maui.Style.iconSizes.huge
                                            Layout.preferredHeight: Maui.Style.iconSizes.huge
                                            iconSizeHint: Maui.Style.iconSizes.huge
                                            imageSource: highlights.visible && highlights.app ? highlights.app.iconUrl : ""
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            horizontalAlignment: Text.AlignHCenter
                                            color: highlights.bannerForeground
                                            font: Maui.Style.h2Font
                                            elide: Text.ElideRight
                                            text: highlights.app ? highlights.app.name : ""
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            horizontalAlignment: Text.AlignHCenter
                                            color: highlights.bannerSecondaryForeground
                                            wrapMode: Text.WordWrap
                                            maximumLineCount: 3
                                            elide: Text.ElideRight
                                            text: highlights.app ? highlights.app.summary : ""
                                        }
                                        AppFinderChip {
                                            Layout.alignment: Qt.AlignHCenter
                                            visible: !!text
                                            text: androidView.categoryLabel(androidView.category || (highlights.app ? highlights.app.categories[0] || "" : ""))
                                        }
                                    }
                                    Repeater {
                                        model: highlights.visible && highlights.app && highlights.showScreenshots
                                               ? Array.from(highlights.app.screenshots).slice(0, 3) : []
                                        delegate: Image {
                                            required property string modelData
                                            Layout.fillHeight: true
                                            Layout.preferredWidth: Math.min(highlights.width / 5, Maui.Style.units.gridUnit * 10)
                                            source: modelData
                                            asynchronous: true
                                            fillMode: Image.PreserveAspectFit
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Maui.TabBar {
                        id: categoryTabs
                        Layout.fillWidth: true
                        Layout.maximumWidth: Maui.Style.units.gridUnit * 40
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: Maui.Style.space.medium
                        Layout.bottomMargin: Maui.Style.space.medium
                        showNewTabButton: false
                        Maui.Controls.showCSD: false
                        clip: true
                        visible: !androidView.browsingCategory && titles.length > 0

                        readonly property var titles: {
                            const shown = Array.from(androidApps.sections, section => section.title)
                            const available = Array.from(androidApps.categories).filter(name => !shown.includes(name))
                            if (available.length <= 4) return available

                            // Rotate four categories per local calendar day.
                            const today = new Date()
                            const day = Date.UTC(today.getFullYear(), today.getMonth(), today.getDate()) / 86400000
                            const start = (day * 4) % available.length
                            return [0, 1, 2, 3].map(offset => available[(start + offset) % available.length])
                        }
                        readonly property int tabCount: Math.max(1, titles.length)
                        readonly property real uniformTabWidth: Math.max(0, (width - leftPadding - rightPadding - spacing * (tabCount - 1)) / tabCount)
                        readonly property var collection: {
                            const title = titles[currentIndex] || titles[0] || ""
                            const apps = title ? androidApps.filter("", title, 0) : []
                            return { title: title, apps: apps.slice(0, 12), hasMore: apps.length > 12 }
                        }

                        background: Rectangle {
                            color: Maui.Theme.alternateBackgroundColor
                            radius: height / 2
                        }

                        Instantiator {
                            model: categoryTabs.titles
                            delegate: Maui.TabButton {
                                required property string modelData
                                width: categoryTabs.uniformTabWidth
                                text: androidView.categoryLabel(modelData)
                                closeButtonVisible: false
                            }
                            onObjectAdded: (index, object) => categoryTabs.insertItem(index, object)
                            onObjectRemoved: (index, object) => categoryTabs.removeItem(object)
                        }
                    }

                    Repeater {
                        model: androidView.browsingCategory ? [{ categoryPage: true }]
                             : categoryTabs.titles.length ? [{ tabbed: true }].concat(Array.from(androidApps.sections)) : androidApps.sections
                        delegate: ColumnLayout {
                            id: section
                            required property var modelData
                            readonly property var collection: modelData.categoryPage
                                ? { title: androidView.category, apps: androidView.shownApps, hasMore: androidView.categoryApps.length > androidView.categoryLimit }
                                : modelData.tabbed ? categoryTabs.collection : modelData
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignHCenter
                            spacing: Maui.Style.space.small
                            Maui.SectionHeader {
                                visible: !section.modelData.tabbed && !section.modelData.categoryPage
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: preview.width
                                text1: androidView.categoryLabel(section.collection.title)
                            }
                            Maui.GridBrowser {
                                id: preview
                                readonly property int columns: Math.max(1, Math.min(4, count, Math.floor(discovery.container.width / itemSize)))
                                Layout.alignment: Qt.AlignHCenter
                                Layout.preferredWidth: Math.min(discovery.container.width, itemSize * columns)
                                Layout.preferredHeight: contentHeight
                                padding: 0
                                itemSize: androidGrid.itemSize
                                itemHeight: androidGrid.itemHeight
                                adaptContent: true
                                wheelResizeEnabled: false
                                pinchEnabled: false
                                verticalScrollBarPolicy: ScrollBar.AlwaysOff
                                flickable.interactive: false
                                readonly property bool inViewport: discovery.visible && section.y > 0 && height > 0
                                    && section.y + y < discovery.flickable.contentY + discovery.availableHeight + itemHeight
                                    && section.y + y + height > discovery.flickable.contentY - itemHeight
                                // Keep all cells in the layout but defer their images until near the viewport.
                                model: section.collection.apps.map(app => Object.assign({}, app, { artworkGrid: preview }))
                                delegate: androidGrid.delegate

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.NoButton
                                    scrollGestureEnabled: true
                                    z: 100
                                    onWheel: (wheel) => discovery.forwardGridWheel(wheel)
                                }
                            }
                            Button {
                                Layout.alignment: Qt.AlignHCenter
                                visible: section.collection.hasMore
                                text: section.modelData.categoryPage ? qsTranslate("FlathubPage", "More Applications")
                                    : qsTr("More %1").arg(androidView.categoryLabel(section.collection.title))
                                onClicked: {
                                    if (section.modelData.categoryPage)
                                        root.androidCategoryLimit += 12
                                    else
                                        androidView.showMode(3, section.collection.title)
                                }
                            }
                        }
                    }
                }
                SearchResultsView {
                    id: androidSearch
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: !androidView.detailVisible && query.length > 0
                    query: androidView.query
                    sourceTitle: root.androidRepository
                    sourceDescription: qsTr("Search applications across %1.").arg(root.androidRepository)
                    emptyTitle: qsTr("No %1 results").arg(root.androidRepository)
                    emptyBody: qsTranslate("FlathubPage", "Try a different application name or category.")
                    previewEnabled: true
                    busy: androidGrid.loadingCatalog
                    operationSource: androidApps
                    operationPrefix: "android-"
                    sourceModel: busy ? null : androidResults
                    enabled: !androidApps.busy || busy
                    detailHandler: identifier => androidView.openDetails(identifier)
                    actionHandler: identifier => {
                        const app = androidApps.details(identifier)
                        if (app.identifier) androidView.performAction(app)
                    }
                }
                Maui.ScrollColumn {
                    id: androidInstalledScroll
                    visible: androidView.installedView && !androidView.detailVisible
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    padding: 0
                    spacing: Maui.Style.space.big

                    function forwardListWheel(wheel) {
                        const usePixelDelta = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                        const horizontalDelta = usePixelDelta ? wheel.pixelDelta.x : wheel.angleDelta.x
                        const verticalDelta = usePixelDelta ? wheel.pixelDelta.y : wheel.angleDelta.y

                        if (Math.abs(verticalDelta) < Math.abs(horizontalDelta)) {
                            wheel.accepted = false
                            return
                        }

                        const pageFlickable = androidInstalledScroll.flickable
                        const maximumContentY = Math.max(0, pageFlickable.contentHeight - pageFlickable.height)
                        pageFlickable.contentY = Math.max(0, Math.min(maximumContentY, pageFlickable.contentY - verticalDelta))
                        wheel.accepted = true
                    }

                    Maui.SectionHeader {
                        Layout.fillWidth: true
                        text1: qsTr("Manage Android Apps")
                        text2: qsTr("Browse and manage apps installed in Waydroid.")
                        label2.wrapMode: Text.Wrap
                    }

                    Item {
                        id: installedRefreshSlot
                        visible: androidRefresh.parent === installedRefreshSlot && androidRefresh.refreshing
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(androidRefresh.implicitHeight, androidInstalledScroll.availableHeight - y)
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: androidUpdatesLayout.implicitHeight + Maui.Style.contentMargins * 2
                        visible: androidUpdateRows.count > 0
                        color: Maui.Theme.alternateBackgroundColor
                        radius: Maui.Style.radiusV
                        border.color: Maui.Theme.backgroundColor

                        ColumnLayout {
                            id: androidUpdatesLayout
                            anchors.fill: parent
                            anchors.margins: Maui.Style.contentMargins
                            spacing: Maui.Style.space.small

                            Maui.SectionHeader {
                                Layout.fillWidth: true
                                text1: qsTranslate("FlathubPage", "Available Updates (%1)").arg(androidUpdateRows.count)
                                text2: qsTr("New Android app versions available from %1.").arg(root.androidRepository)
                                label2.wrapMode: Text.Wrap
                            }

                            Repeater {
                                id: androidUpdateRows

                                delegate: Maui.ListBrowserDelegate {
                                    id: androidUpdateRow
                                    required property var modelData
                                    Layout.fillWidth: true
                                    mouseArea.z: -1
                                    isCurrentItem: androidView.selected?.identifier === modelData.identifier
                                    onClicked: androidView.openDetails(modelData.identifier)
                                    imageSource: modelData.iconUrl
                                    iconSource: modelData.icon
                                    iconSizeHint: Maui.Style.iconSizes.big
                                    template.leftLabels.spacing: Maui.Style.space.small
                                    label1.text: modelData.name
                                    label1.font.weight: Font.DemiBold
                                    label1.elide: Text.ElideRight
                                    label2.text: modelData.version
                                        ? qsTranslate("FlathubPage", "Version %1 • %2 download").arg(modelData.version).arg(modelData.size)
                                        : qsTranslate("FlathubPage", "A new version is available")
                                    label2.elide: Text.ElideRight

                                    Button {
                                        readonly property bool updating: androidApps.operationAction === "android-update"
                                            && androidApps.operationIdentifier === androidUpdateRow.modelData.identifier
                                        text: updating ? androidApps.operationLabel : qsTr("Update")
                                        enabled: !androidApps.busy && androidUpdateRemoval.target !== androidUpdateRow
                                        onClicked: androidView.request("update", androidUpdateRow.modelData)
                                        contentItem: ActionOperationLabel {
                                            text: parent.text
                                            textFont: parent.font
                                            textColor: parent.enabled ? Maui.Theme.textColor : Maui.Theme.disabledTextColor
                                            busy: parent.updating
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        visible: installedAndroid.count > 0 || !androidRefresh.refreshing
                        implicitHeight: installedLayout.implicitHeight + Maui.Style.contentMargins * 2
                        color: Maui.Theme.alternateBackgroundColor
                        radius: Maui.Style.radiusV
                        border.color: Maui.Theme.backgroundColor

                        ColumnLayout {
                            id: installedLayout
                            anchors.fill: parent
                            anchors.margins: Maui.Style.contentMargins
                            spacing: Maui.Style.space.small

                            Maui.SectionHeader {
                                Layout.fillWidth: true
                                text1: qsTr("Installed Apps (%1)").arg(installedAndroid.count)
                                text2: qsTr("Android apps available to the current user.")
                                label2.wrapMode: Text.Wrap
                            }

                            Maui.ListBrowser {
                                id: installedAndroid
                                Layout.fillWidth: true
                                Layout.preferredHeight: count === 0 ? holder.implicitHeight : contentHeight
                                verticalScrollBarPolicy: ScrollBar.AlwaysOff
                                flickable.interactive: false
                                flickable.reuseItems: false
                                padding: 0
                                clip: true
                                holder.visible: count === 0
                                holder.title: androidApps.busy ? qsTr("Loading…") : qsTr("No installed Android apps")
                                holder.body: androidApps.busy ? qsTranslate("FlathubPage", "Reading installed applications…")
                                    : ""

                                delegate: Maui.ListBrowserDelegate {
                                    id: installedRow
                                    required property var modelData
                                    width: ListView.view.width
                                    mouseArea.preventStealing: true
                                    mouseArea.z: -1
                                    isCurrentItem: androidView.selected?.identifier === modelData.identifier
                                    onClicked: androidView.openDetails(modelData.identifier)
                                    imageSource: modelData.iconUrl
                                    iconSource: modelData.icon
                                    iconSizeHint: Maui.Style.iconSizes.big
                                    template.leftLabels.spacing: Maui.Style.space.small
                                    label1.text: modelData.name
                                    label1.font.weight: Font.DemiBold
                                    label1.elide: Text.ElideRight
                                    label2.text: modelData.installedVersion && modelData.installedCode === modelData.code
                                        ? qsTr("%1 • %2").arg(modelData.installedVersion).arg(modelData.size)
                                        : modelData.installedVersion || qsTranslate("FlathubPage", "Version unavailable")
                                    label2.elide: Text.ElideRight

                                    ToolButton {
                                        text: qsTranslate("AppDetailsView", "Open")
                                        icon.name: "media-playback-start"
                                        display: ToolButton.IconOnly
                                        enabled: !androidApps.busy
                                        ToolTip.visible: hovered
                                        ToolTip.text: text
                                        visible: !installedRow.modelData.launcherPending
                                        onClicked: androidView.request("launch", installedRow.modelData)
                                    }

                                    Button {
                                        id: androidRemoveButton
                                        visible: !installedRow.modelData.launcherPending
                                        readonly property bool removing: androidApps.operationAction === "android-remove"
                                            && androidApps.operationIdentifier === installedRow.modelData.identifier
                                        text: qsTr("Remove")
                                        icon.name: "edit-delete"
                                        Maui.Controls.status: Maui.Controls.Negative
                                        display: Button.IconOnly
                                        enabled: !androidApps.busy || removing
                                        ToolTip.visible: hovered
                                        ToolTip.text: text
                                        onClicked: if (!androidApps.busy) androidView.request("remove", installedRow.modelData)
                                        Binding {
                                            target: androidRemoveButton.contentItem
                                            property: "opacity"
                                            value: androidRemoveButton.removing ? 0 : 1
                                        }
                                        ActionBusyIndicator {
                                            anchors.centerIn: parent
                                            Maui.Theme.textColor: androidRemoveButton.icon.color
                                            running: androidRemoveButton.removing
                                        }
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.NoButton
                                    propagateComposedEvents: true
                                    scrollGestureEnabled: true
                                    z: 100
                                    onWheel: (wheel) => androidInstalledScroll.forwardListWheel(wheel)
                                }
                            }
                        }
                    }
                }
                Maui.SectionHeader {
                    Layout.fillWidth: true
                    visible: !androidView.query && !androidView.detailVisible && !androidView.exploring && !androidView.browsingCategory
                             && !androidView.installedView && !androidGrid.loadingCatalog
                    text1: androidView.directory ? qsTr("Browse %1 Categories").arg(root.androidRepository) : root.androidRepository
                    text2: androidView.directory ? qsTranslate("FlathubPage", "Explore applications by purpose.") : ""
                    label2.wrapMode: Text.Wrap
                }
                Item {
                    id: catalogRefreshSlot
                    visible: androidRefresh.parent === catalogRefreshSlot && androidRefresh.refreshing
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(androidRefresh.implicitHeight, parent.height - y)
                }

                Maui.GridBrowser {
                    id: androidCategories
                    clip: true
                    visible: androidView.directory && !androidView.detailVisible
                    readonly property var colors: ["#ff7043", "#795548", "#43a047", "#ec407a", "#8e5cb5",
                                                   "#f44336", "#29b6f6", "#42a5a8", "#8d6e63", "#ef9a9a"]
                    readonly property int fittedColumns: Math.max(1, Math.min(4, androidApps.categories.length, Math.floor(parent.width / itemSize)))
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Math.min(parent.width, itemSize * fittedColumns)
                    Layout.fillHeight: true
                    Layout.topMargin: Maui.Style.space.medium
                    padding: 0
                    itemSize: Maui.Style.units.gridUnit * 16
                    itemHeight: Maui.Style.units.gridUnit * 10
                    adaptContent: true
                    wheelResizeEnabled: false
                    pinchEnabled: false
                    model: androidApps.categories
                    delegate: Item {
                        required property string modelData
                        required property int index
                        readonly property color cardColor: androidCategories.colors[index % androidCategories.colors.length]
                        width: GridView.view.cellWidth
                        height: GridView.view.cellHeight
                        Maui.GridBrowserDelegate {
                            anchors.fill: parent
                            anchors.margins: Maui.Style.space.small
                            iconSource: "application-vnd.android.package-archive"
                            iconSizeHint: Maui.Style.iconSizes.huge
                            label1.text: androidView.categoryLabel(modelData)
                            label1.font: Maui.Style.h2Font
                            label1.color: Maui.ColorUtils.brightnessForColor(cardColor) === Maui.ColorUtils.Light ? "#20202a" : "#ffffff"
                            label1.wrapMode: Text.Wrap
                            label1.maximumLineCount: 2
                            label1.elide: Text.ElideRight
                            background: Rectangle {
                                color: cardColor
                                radius: Maui.Style.radiusV
                            }
                            onClicked: androidView.showMode(3, modelData)
                        }
                    }
                }
                Maui.GridBrowser {
                    id: androidGrid
                    visible: !androidView.query && !androidView.detailVisible && !androidView.exploring && !androidView.browsingCategory && !androidView.directory && !androidView.installedView
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    itemSize: Maui.Style.units.gridUnit * 17
                    itemHeight: Maui.Style.units.gridUnit * 6
                    adaptContent: true
                    wheelResizeEnabled: false
                    pinchEnabled: false
                    readonly property bool catalogBusy: androidApps.busy && ["browse", "F-Droid", "IzzyOnDroid"].includes(androidApps.stage)
                    readonly property bool loadingCatalog: androidApps.sections.length === 0 && count === 0 && catalogBusy
                    holder.visible: loadingCatalog || (!androidApps.busy && count === 0)
                    holder.title: loadingCatalog ? androidRefresh.title : qsTr("No matching applications")
                    holder.body: loadingCatalog ? androidRefresh.body : ""
                    holder.content: Maui.ProgressIndicator {
                        id: androidProgress
                        visible: androidGrid.loadingCatalog
                        width: androidGrid.width * 0.7

                        Binding {
                            target: androidProgress.background
                            property: "radius"
                            value: Maui.Style.radiusV
                        }
                    }
                    delegate: Item {
                        required property var modelData
                        width: GridView.view.cellWidth
                        height: GridView.view.cellHeight
                        Maui.ListBrowserDelegate {
                            anchors.fill: parent
                            anchors.margins: Maui.Style.space.small
                            flat: false
                            imageSource: !modelData.artworkGrid || modelData.artworkGrid.inViewport ? modelData.iconUrl : ""
                            iconSource: modelData.icon
                            iconSizeHint: Maui.Style.iconSizes.big
                            template.leftLabels.spacing: Maui.Style.space.small
                            label1.text: modelData.name
                            label1.font.weight: Font.DemiBold
                            label1.elide: Text.ElideRight
                            label2.text: modelData.update ? qsTr("Update available") : modelData.summary
                            label2.wrapMode: Text.WordWrap
                            label2.maximumLineCount: 2
                            label2.elide: Text.ElideRight
                            onClicked: androidView.openDetails(modelData.identifier)
                        }
                    }
                }
                AppDetailsView {
                    id: androidDetails
                    onSimilarRequested: item => androidView.openDetails(item.identifier)
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: androidView.detailVisible
                    itemData: androidView.selected
                    sourceTitle: itemData ? itemData.source : ""
                    developerFallback: sourceTitle
                    enabled: !androidApps.busy
                    openVisibleResolver: item => !!item && item.installed && !item.launcherPending
                    openHandler: (identifier, item) => androidView.request("launch", item)
                    operationSource: androidApps
                    operationPrefix: "android-"
                    busy: androidApps.busy
                    removeHandler: itemData && itemData.update && !itemData.launcherPending ? item => androidView.request("remove", item) : null
                    actionHandler: (identifier, item) => androidView.performAction(item)
                    onBackRequested: androidView.closeDetails()
                }
            }

            Maui.InfoDialog {
                id: confirmation
                property string operation: ""
                property var app: ({})
                title: operation !== "update" ? "Waydroid" : qsTr("Update")
                template.iconSource: operation !== "update" ? "waydroid" : ""
                Binding {
                    when: confirmation.operation !== "update"
                    confirmation.implicitWidth: Maui.Style.units.gridUnit * 22
                    confirmation.width: confirmation.parent ? Math.min(confirmation.implicitWidth, confirmation.parent.width - confirmation.leftMargin - confirmation.rightMargin) : confirmation.implicitWidth
                    confirmation.template.label2.wrapMode: Text.Wrap
                    confirmation.template.label2.elide: Text.ElideNone
                }
                Binding {
                    when: confirmation.operation !== "update"
                    target: confirmation.template.leftLabels.Layout
                    property: "minimumWidth"
                    value: 0
                }
                Binding {
                    when: confirmation.operation !== "update"
                    target: confirmation.template.label2.Layout
                    property: "minimumWidth"
                    value: 0
                }
                template.label2.textFormat: Text.PlainText
                property bool settingUp: false
                readonly property bool downloading: settingUp && androidApps.stage.startsWith("init:")
                message: settingUp ? (downloading ? androidApps.operationLabel : qsTranslate("AndroidBackend", "Setting up Waydroid…"))
                    : operation !== "update" ? qsTr("Waydroid hasn't been set up yet; press OK to begin.")
                    : (app.name || "")
                ProgressBar {
                    Layout.fillWidth: true
                    visible: confirmation.settingUp
                    indeterminate: !confirmation.downloading
                    to: 100
                    value: confirmation.downloading ? Number(androidApps.stage.slice(5)) : 0
                }
                Binding {
                    when: confirmation.settingUp
                    confirmation.closePolicy: Popup.NoAutoClose
                    confirmation.header.enabled: false
                    confirmation.footer.visible: false
                }
                standardButtons: Dialog.Ok | Dialog.Cancel
                onAboutToShow: {
                    // Keep the localized OK button, but only close after setup finishes.
                    standardButton(Dialog.Ok).DialogButtonBox.buttonRole = operation === "update"
                        ? DialogButtonBox.AcceptRole : DialogButtonBox.ApplyRole
                }
                onApplied: {
                    settingUp = true
                    androidApps.request(operation, androidView.izzy, app)
                }
                Connections {
                    target: androidApps
                    enabled: confirmation.settingUp
                    function onSetupCompleted() { confirmation.close() }
                    function onOperationError() { confirmation.close() }
                    function onChanged() {
                        if (!androidApps.busy)
                            confirmation.close()
                    }
                }
                onClosed: settingUp = false
                onAccepted: {
                    close()
                    androidApps.request(operation, androidView.izzy, app)
                }
                onRejected: close()
            }
        }
    }

    Component {
        id: otherRemotesPage

        Maui.Page {
            id: remotesPage
            readonly property var activePage: root.otherInstalledView ? installedLoader.item : catalogLoader.item
            readonly property bool detailVisible: !!activePage && activePage.detailVisible
            function closeDetails() { activePage.closeDetails() }
            property var selected: null
            property var applications: []
            property string feedback: ""
            property var installedApps: ({})
            property string pendingRef: ""
            background: null
            headBar.visible: false

            readonly property var featured: {
                const previews = applications.filter(app => app.screenshot)
                return (previews.length ? previews : applications).slice(0, 5)
            }
            property int tab: 0
            property int limit: 12
            onTabChanged: limit = 12
            readonly property var collection: {
                if (tab === 1)
                    return applications.filter(app => fromRemote(app))
                if (tab === 2 || tab === 3) {
                    const key = tab === 2 ? "firstRelease" : "lastRelease"
                    return applications.filter(app => app[key] > 0).sort((a, b) => b[key] - a[key])
                }
                return applications
            }

            function fromRemote(app) {
                const installation = installedApps[app.identifier]
                return !!installation && !!selected && installation.origin === selected.name
            }

            function primaryAction(app) {
                if (!app)
                    return ""
                const installation = installedApps[app.identifier]
                if (!installation)
                    return "Install"
                if (!fromRemote(app))
                    return qsTr("Installed")
                return installation.commit && app.commit && !installation.commit.startsWith(app.commit)
                       && !app.commit.startsWith(installation.commit) ? "Update" : "Remove"
            }

            function detailsFor(app) {
                if (!app || !app.categories)
                    return app

                const matches = []
                const currentId = app.identifier.split("//")[0]
                for (const candidate of applications) {
                    if (!candidate.categories || candidate.identifier.split("//")[0] === currentId)
                        continue
                    const score = candidate.categories.filter(category => app.categories.includes(category)).length
                    if (score)
                        matches.push({ candidate, score, order: matches.length })
                }
                matches.sort((a, b) => b.score - a.score || a.order - b.order)

                const similarApps = []
                const seen = new Set()
                for (const match of matches) {
                    const candidate = match.candidate
                    const id = candidate.identifier.split("//")[0]
                    if (seen.has(id))
                        continue
                    seen.add(id)
                    const installed = !!installedApps[candidate.identifier]
                    similarApps.push(Object.assign({}, candidate, {
                        actionText: primaryAction(candidate),
                        actionEnabled: !installed || fromRemote(candidate),
                        status: installed ? "Installed" : "Available"
                    }))
                    if (similarApps.length === 8)
                        break
                }
                return Object.assign({}, app, { similarApps })
            }

            function applyAction(app, action) {
                pendingRef = app.identifier
                appHub.applyRemoteAppAction(selected.name, selected.systemWide, app.identifier, app.name, action)
            }

            function browse(remote) {
                root.otherInstalledView = false
                selected = null
                applications = []
                tab = 0
                limit = 12
                feedback = qsTr("Loading catalog…")
                selected = remote
                appHub.browseRemote(remote.name, remote.systemWide)
            }

            function openRequestedRemote() {
                for (const remote of appHub.flatpakRepositories) {
                    if (root.requestedRemote && remote.name === root.requestedRemote.name && remote.systemWide === root.requestedRemote.systemWide) {
                        root.requestedRemote = null
                        browse(remote)
                        return
                    }
                }
            }

            Component.onCompleted: {
                appHub.refreshOtherRemotes()
                openRequestedRemote()
            }

            Connections {
                target: appHub
                function onRemoteCatalogReady(name, apps, error) {
                    if (remotesPage.selected && remotesPage.selected.name === name) {
                        remotesPage.installedApps = appHub.installedRemoteApps(remotesPage.selected.systemWide)
                        remotesPage.applications = apps
                        remotesPage.feedback = error || (apps.length ? "" : qsTr("This catalog contains no applications for this architecture."))
                    }
                }
                function onFlatpakOperationFinished(identifier, action, success, error) {
                    if (remotesPage.pendingRef !== identifier || !remotesPage.selected)
                        return
                    remotesPage.pendingRef = ""
                    remotesPage.installedApps = appHub.installedRemoteApps(remotesPage.selected.systemWide)
                    if (!success) {
                        const title = action === "install" ? qsTr("Installation failed")
                                    : action === "remove" ? qsTr("Removal failed") : qsTr("Update failed")
                        Maui.App.rootComponent.notify("dialog-error", title, error || qsTr("The Flatpak operation failed."))
                    }
                }
            }

            Loader {
                id: installedLoader
                anchors.fill: parent
                active: root.otherInstalledView
                visible: active
                sourceComponent: FlathubPage {
                    otherSourcesOnly: true
                    initialInstalledView: true
                    Component.onCompleted: {
                        remotesPage.selected = null
                        remotesPage.feedback = ""
                        appHub.refreshOtherInstalledApps()
                    }
                }
            }

            Loader {
                id: catalogLoader
                anchors.fill: parent
                active: !!remotesPage.selected && !root.otherInstalledView
                visible: active
                sourceComponent: FlathubPage {
                    otherSourcesOnly: true
                    remoteCatalog: remotesPage
                }
            }

            Maui.ScrollColumn {
                visible: !root.otherInstalledView && !remotesPage.selected
                id: remotesScroll
                anchors.fill: parent
                padding: Maui.Style.contentMargins
                spacing: Maui.Style.space.big

                Maui.SectionHeader {
                    Layout.fillWidth: true
                    label1.wrapMode: Text.Wrap
                    text1: qsTr("Other Remotes")
                    text2: qsTr("Browse applications from third-party Flatpak remotes.")
                    label1.textFormat: Text.PlainText
                    label2.textFormat: Text.PlainText
                    label2.wrapMode: Text.Wrap
                }

                Maui.FlexSectionItem {
                    Layout.fillWidth: true
                    flat: false
                    iconSource: "emblem-warning"
                    label1.text: qsTr("Outside Nitrux support")
                    label2.text: qsTr("Nitrux does not vet or support third-party catalogs or the applications they distribute.")
                    label2.wrapMode: Text.Wrap
                }

                Rectangle {
                    id: catalogCard
                    Layout.fillWidth: true
                    implicitHeight: catalogLayout.implicitHeight + Maui.Style.contentMargins * 2
                    color: Maui.Theme.alternateBackgroundColor
                    radius: Maui.Style.radiusV
                    border.color: Maui.Theme.backgroundColor

                    ColumnLayout {
                        id: catalogLayout
                        anchors.fill: parent
                        anchors.margins: Maui.Style.contentMargins
                        spacing: Maui.Style.space.small

                        Maui.SectionHeader {
                            Layout.fillWidth: true
                            text1: qsTr("Added Remotes (%1)").arg(catalogBrowser.count)
                        }

                        Maui.ListBrowser {
                            id: catalogBrowser
                            Layout.fillWidth: true
                            readonly property real viewportHeight: remotesScroll.availableHeight - catalogCard.y
                                                                   - catalogLayout.anchors.margins * 2 - y
                            Layout.preferredHeight: holder.visible ? holder.implicitHeight
                                                  : Math.min(contentHeight, Math.max(Maui.Style.rowHeight, viewportHeight))
                            flickable.reuseItems: false
                            autoSelectFirstItem: false
                            clip: true
                            padding: 0
                            model: appHub.flatpakRepositories
                            holder.visible: count === 0
                            holder.title: qsTr("No Other Remotes")
                            holder.body: qsTr("Open a .flatpakrepo file to add a Flatpak catalog.")

                            delegate: Maui.ListBrowserDelegate {
                                required property var modelData
                                required property int index
                                visible: index >= 0
                                width: ListView.view.width
                                isCurrentItem: false
                                iconSource: "folder-remote"
                                iconSizeHint: Maui.Style.iconSizes.big
                                template.leftLabels.spacing: Maui.Style.space.small
                                label1.text: modelData.displayName
                                label1.wrapMode: Text.Wrap
                                label1.textFormat: Text.PlainText
                                label1.font.weight: Font.DemiBold
                                label1.elide: Text.ElideRight
                                label2.text: modelData.systemWide ? qsTr("System") : qsTr("User")
                                label2.textFormat: Text.PlainText
                                label2.elide: Text.ElideRight
                                enabled: !appHub.busy
                                onClicked: {
                                    const remote = modelData
                                    Qt.callLater(() => remotesPage.browse(remote))
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: flathubPage
        FlathubPage {
            query: root.submittedQuery
            initialInstalledView: settings.startInInstalledView
            onViewModeChanged: settings.startInInstalledView = installed
        }
    }

    Component {
        id: settingsDialogComponent
        SettingsDialog {
            appSettings: root.appSettings
            onClosed: destroy()
        }
    }

    Component {
        id: appHubPage
        AppHubPage {
            query: root.submittedQuery
            onSectionLeaveApproved: function(section) { root.applySection(section) }
            onCloseApproved: {
                root.closeApproved = true
                root.close()
            }
        }
    }

    Component {
        id: distroboxPage
        DistroboxPage {
            query: root.searchText
        }
    }

}
