/*
 * SPDX-License-Identifier: BSD-3-Clause
 * Copyright 2025-2026 Nitrux Latinoamericana S.C.
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts
import org.mauikit.controls as Maui

import ".."

Maui.Page {
    id: control

    Binding {
        target: appHub
        property: "flatpakUpdateRemovalDuration"
        value: Maui.Style.units.longDuration
        when: !control.otherSourcesOnly
    }

    property string query: ""
    property bool detailVisible: false
    property var detailItem: null

    function openDetails(item) {
        control.detailItem = item
        control.detailVisible = true
        const identifier = item && item.identifier ? String(item.identifier) : ""
        if (!otherSourcesOnly && identifier.length > 0)
            appHub.loadFlathubAppDetails(identifier)
    }

    function closeDetails() {
        control.detailVisible = false
        control.detailItem = null
    }
    property bool otherSourcesOnly: false
    property var remoteCatalog: null
    property bool installedView: false
    property bool initialInstalledView: false
    signal viewModeChanged(bool installed)
    property bool categoriesView: false
    property string selectedCategory: ""
    property string selectedSubcategory: ""
    property string selectedInstalledScope: ""
    property string selectedInstalledIdentifier: ""
    readonly property var flathubBrowseCategories: [
        { category: "audiovideo", title: qsTr("Multimedia"), icon: "applications-multimedia", color: "#ff7043", filters: [
            { value: "", title: qsTr("All") }, { value: "audioVideoEditing", title: qsTr("Editing") }, { value: "midi", title: qsTr("MIDI") }, { value: "mixer", title: qsTr("Mixer") }, { value: "music", title: qsTr("Music") }, { value: "player", title: qsTr("Player") }, { value: "recorder", title: qsTr("Recorder") }, { value: "sequencer", title: qsTr("Sequencer") }, { value: "tuner", title: qsTr("Tuner") }, { value: "tv", title: qsTr("Television") }
        ] },
        { category: "development", title: qsTr("Development"), icon: "applications-development", color: "#795548", filters: [
            { value: "", title: qsTr("All") }, { value: "building", title: qsTr("Building") }, { value: "debugger", title: qsTr("Debugging") }, { value: "ide", title: qsTr("IDEs") }, { value: "guiDesigner", title: qsTr("GUI Design") }, { value: "profiling", title: qsTr("Profiling") }, { value: "revisionControl", title: qsTr("Revision Control") }, { value: "translation", title: qsTr("Translation") }, { value: "webDevelopment", title: qsTr("Web Development") }
        ] },
        { category: "education", title: qsTr("Learning"), icon: "applications-education", color: "#43a047", filters: [
            { value: "", title: qsTr("All") }, { value: "art", title: qsTr("Art") }, { value: "computerScience", title: qsTr("Computer Science") }, { value: "geography", title: qsTr("Geography") }, { value: "history", title: qsTr("History") }, { value: "languages", title: qsTr("Languages") }, { value: "literature", title: qsTr("Literature") }, { value: "math", title: qsTr("Mathematics") }, { value: "music", title: qsTr("Music") }
        ] },
        { category: "game", title: qsTr("Gaming"), icon: "applications-games", color: "#ec407a", filters: [
            { value: "", title: qsTr("All") }, { value: "actionGame", title: qsTr("Action") }, { value: "adventureGame", title: qsTr("Adventure") }, { value: "arcadeGame", title: qsTr("Arcade") }, { value: "boardGame", title: qsTr("Board") }, { value: "cardGame", title: qsTr("Card") }, { value: "logicGame", title: qsTr("Logic") }, { value: "rolePlaying", title: qsTr("Role Playing") }, { value: "shooter", title: qsTr("Shooter") }, { value: "simulation", title: qsTr("Simulation") }, { value: "sportsGame", title: qsTr("Sports") }, { value: "strategyGame", title: qsTr("Strategy") }
        ] },
        { category: "graphics", title: qsTr("Creation"), icon: "applications-graphics", color: "#8e5cb5", filters: [
            { value: "", title: qsTr("All") }, { value: "2dGraphics", title: qsTr("2D Graphics") }, { value: "3dGraphics", title: qsTr("3D Graphics") }, { value: "photography", title: qsTr("Photography") }, { value: "rasterGraphics", title: qsTr("Raster Graphics") }, { value: "scanning", title: qsTr("Scanning") }, { value: "vectorGraphics", title: qsTr("Vector Graphics") }, { value: "viewer", title: qsTr("Viewers") }
        ] },
        { category: "network", title: qsTr("Internet"), icon: "applications-internet", color: "#f44336", filters: [
            { value: "", title: qsTr("All") }, { value: "chat", title: qsTr("Chat") }, { value: "email", title: qsTr("Email") }, { value: "fileTransfer", title: qsTr("File Transfer") }, { value: "instantMessaging", title: qsTr("Messaging") }, { value: "p2p", title: qsTr("Peer-to-Peer") }, { value: "remoteAccess", title: qsTr("Remote Access") }, { value: "videoConference", title: qsTr("Video Conference") }, { value: "webBrowser", title: qsTr("Web Browsers") }
        ] },
        { category: "office", title: qsTr("Work"), icon: "applications-office", color: "#29b6f6", filters: [
            { value: "", title: qsTr("All") }, { value: "calendar", title: qsTr("Calendar") }, { value: "database", title: qsTr("Database") }, { value: "dictionary", title: qsTr("Dictionary") }, { value: "finance", title: qsTr("Finance") }, { value: "presentation", title: qsTr("Presentation") }, { value: "projectManagement", title: qsTr("Project Management") }, { value: "spreadsheet", title: qsTr("Spreadsheets") }, { value: "wordProcessor", title: qsTr("Word Processing") }
        ] },
        { category: "science", title: qsTr("Science"), icon: "applications-science", color: "#42a5a8", filters: [
            { value: "", title: qsTr("All") }, { value: "artificialIntelligence", title: qsTr("Artificial Intelligence") }, { value: "astronomy", title: qsTr("Astronomy") }, { value: "biology", title: qsTr("Biology") }, { value: "chemistry", title: qsTr("Chemistry") }, { value: "dataVisualization", title: qsTr("Data Visualization") }, { value: "geography", title: qsTr("Geography") }, { value: "math", title: qsTr("Mathematics") }, { value: "physics", title: qsTr("Physics") }, { value: "robotics", title: qsTr("Robotics") }
        ] },
        { category: "system", title: qsTr("System"), icon: "applications-system", color: "#8d6e63", filters: [
            { value: "", title: qsTr("All") }, { value: "emulator", title: qsTr("Emulators") }, { value: "fileManager", title: qsTr("File Managers") }, { value: "fileTools", title: qsTr("File Tools") }, { value: "filesystem", title: qsTr("Filesystems") }, { value: "monitor", title: qsTr("Monitoring") }, { value: "security", title: qsTr("Security") }, { value: "terminalEmulator", title: qsTr("Terminals") }
        ] },
        { category: "utility", title: qsTr("Tools"), icon: "applications-utilities", color: "#ef9a9a", filters: [
            { value: "", title: qsTr("All") }, { value: "accessibility", title: qsTr("Accessibility") }, { value: "archiving", title: qsTr("Archiving") }, { value: "calculator", title: qsTr("Calculators") }, { value: "clock", title: qsTr("Clocks") }, { value: "compression", title: qsTr("Compression") }, { value: "documentation", title: qsTr("Documentation") }, { value: "textEditor", title: qsTr("Text Editors") }, { value: "textTools", title: qsTr("Text Tools") }
        ] }
    ]
    readonly property bool searchActive: query.trim().length > 0
    readonly property var selectedCategoryInfo: categoryInfo(selectedCategory)
    readonly property var flathubCategorySections: [
        { category: "office", title: qsTr("Productivity"), moreTitle: qsTr("More Productivity") },
        { category: "graphics", title: qsTr("Graphics & Photography"), moreTitle: qsTr("More Graphics & Photography") },
        { category: "audiovideo", title: qsTr("Audio & Video"), moreTitle: qsTr("More Audio & Video") },
        { category: "mobile", title: qsTr("Mobile"), moreTitle: qsTr("More Mobile") },
        { category: "education", title: qsTr("Education"), moreTitle: qsTr("More Education") },
        { category: "network", title: qsTr("Networking"), moreTitle: qsTr("More Networking") },
        { category: "game-only", title: qsTr("Gaming"), moreTitle: qsTr("More Gaming") },
        { category: "emulators", title: qsTr("Emulators"), moreTitle: qsTr("More Emulators") },
        { category: "launchers", title: qsTr("Launchers"), moreTitle: qsTr("More Game Launchers") },
        { category: "game-tools", title: qsTr("Game Tools"), moreTitle: qsTr("More Game Tools") },
        { category: "development", title: qsTr("Developer Tools"), moreTitle: qsTr("More Developer Tools") },
        { category: "science", title: qsTr("Science"), moreTitle: qsTr("More Science") },
        { category: "system", title: qsTr("System"), moreTitle: qsTr("More System") },
        { category: "utility", title: qsTr("Utilities"), moreTitle: qsTr("More Utilities") }
    ]

    Component.onCompleted: installedView = initialInstalledView

    background: null
    headBar.visible: false

    function flatpakAction(identifier) {
        if (appHub.isFlatpakInstalled(identifier))
            appHub.removeFlatpak(identifier)
        else
            appHub.installFlatpak(identifier)
    }

    function sizeText(value) {
        const text = String(value || "").trim()
        return text.length > 0 ? text : qsTr("Size unavailable")
    }

    function contrastingForeground(background) {
        const effectiveBackground = background.a > 0
                                  ? background
                                  : control.Maui.Theme.alternateBackgroundColor
        return Maui.ColorUtils.brightnessForColor(effectiveBackground) === Maui.ColorUtils.Light
               ? "#333333"
               : "#fafafa"
    }

    function flathubCollectionTitle(collection) {
        switch (collection) {
        case 1:
            return qsTr("Popular")
        case 2:
            return qsTr("New")
        case 3:
            return qsTr("Updated")
        default:
            return qsTr("Trending")
        }
    }

    function categoryInfo(category) {
        for (let index = 0; index < flathubBrowseCategories.length; ++index) {
            if (flathubBrowseCategories[index].category === category)
                return flathubBrowseCategories[index]
        }
        return null
    }

    function browseCategory(category, subcategory) {
        selectedCategory = category
        selectedSubcategory = subcategory || ""
        appHub.browseFlathubCategory(selectedCategory, selectedSubcategory)
    }

    Connections {
        target: appHub

        function onFlatpakRollbackReady(identifier, systemWide) {
            if (flatpakRollbackDialog.identifier === identifier && flatpakRollbackDialog.systemWide === systemWide)
                flatpakRollbackDialog.open()
        }

        function onFlatpakOperationFinished(identifier, action, success, error) {
            if (control.remoteCatalog || action === "add-repository")
                return
            if (success) {
                if (control.otherSourcesOnly && action === "remove" && identifier === control.selectedInstalledIdentifier) {
                    control.closeDetails()
                    return
                }
                if (control.detailVisible && (action === "install" || action === "remove")) {
                    const installed = action === "install"
                    control.detailItem = flathubDetailsView.itemDataWithAction(identifier,
                                                                               installed ? "Remove" : "Install",
                                                                               installed ? "edit-delete" : "list-add",
                                                                               installed ? "Installed" : "Available")
                }
                return
            }

            const title = action === "install" ? qsTr("Installation failed")
                        : action === "remove" ? qsTr("Removal failed")
                        : action === "rollback" || action === "rollback-prepare" ? qsTr("Rollback failed")
                                              : qsTr("Update failed")
            const body = String(error || "").trim()
            Maui.App.rootComponent.notify("dialog-error", title,
                                          body.length > 0 ? body : qsTr("The Flatpak operation failed."))
        }
    }

    Maui.InfoDialog {
        id: flatpakRollbackDialog
        implicitWidth: Maui.Style.units.gridUnit * 22
        template.iconSource: "chronometer"
        template.iconSizeHint: 32
        template.iconVisible: true
        Binding {
            target: flatpakRollbackDialog.footer.contentItem
            property: "layoutDirection"
            value: Qt.RightToLeft
        }
        property string identifier: ""
        property string applicationName: ""
        property bool systemWide: false

        title: qsTr("Roll Back Flatpak")
        message: qsTr("Restore the previous build of %1?").arg(applicationName)
        standardButtons: Dialog.Ok | Dialog.Cancel
        width: parent ? Math.min(implicitWidth, parent.width - leftMargin - rightMargin) : implicitWidth
        height: parent ? Math.min(implicitHeight, parent.height - topMargin - bottomMargin) : implicitHeight
        onAccepted: {
            appHub.rollbackFlatpak(identifier, systemWide)
            close()
        }
        onRejected: close()
        onClosed: identifier = ""
    }

    Maui.InfoDialog {
        id: flatpakAddonsDialog
        message: applicationName + "\n" + qsTr("Install or remove optional components for this Flatpak.")
        padding: 0
        spacing: Maui.Style.space.small
        width: parent ? Math.min(implicitWidth, parent.width - leftMargin - rightMargin) : implicitWidth
        height: parent ? Math.min(implicitHeight, parent.height - topMargin - bottomMargin) : implicitHeight
        Binding {
            target: flatpakAddonsDialog.contentItem
            property: "rightPadding"
            value: Maui.Style.contentMargins + flatpakAddonsDialog.contentItem.effectiveScrollBarWidth
        }
        Binding {
            target: flatpakAddonsDialog.footer
            property: "padding"
            value: Maui.Style.contentMargins
        }

        property string applicationName: ""

        title: qsTr("Manage Add-Ons")

        Repeater {
            model: appHub.flatpakAddonsModel

            delegate: Maui.FlexSectionItem {
                id: addonDelegate

                readonly property bool addonInstalled: model.status === "Installed"

                flat: false
                iconSource: model.icon
                iconSizeHint: Maui.Style.iconSizes.big
                label1.text: model.name
                label1.font.weight: Font.DemiBold
                label1.elide: Text.ElideRight
                label2.text: model.size.length > 0
                             ? qsTr("%1 • %2").arg(model.summary).arg(control.sizeText(model.size))
                             : model.summary
                label2.elide: Text.ElideRight

                ToolButton {
                    text: addonDelegate.addonInstalled ? qsTr("Remove") : qsTr("Install")
                    icon.name: addonDelegate.addonInstalled ? "edit-delete" : "download"
                    display: ToolButton.IconOnly
                    enabled: !appHub.busy
                    ToolTip.visible: hovered
                    ToolTip.text: text
                    onClicked: {
                        if (addonDelegate.addonInstalled)
                            appHub.removeFlatpakAddon(model.identifier)
                        else
                            appHub.installFlatpakAddon(model.identifier)
                    }
                    ActionBusyIndicator {
                        anchors.right: parent.right
                        anchors.rightMargin: Maui.Style.space.tiny
                        anchors.verticalCenter: parent.verticalCenter
                        running: appHub.busy && appHub.operationIdentifier === model.identifier && (appHub.operationAction === "flatpak-addon-install" || appHub.operationAction === "flatpak-addon-remove")
                    }
                }
            }
        }

        Maui.FlexSectionItem {
            leftPadding: 0
            rightPadding: 0
            visible: appHub.flatpakAddonsModel.count === 0
            flat: true
            label1.text: qsTr("No Add-ons Available")
            label2.text: qsTr("This Flatpak does not publish optional components.")
            label2.wrapMode: Text.Wrap
        }

    }

    Loader {
        id: viewLoader
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.topMargin: 0
        visible: !control.detailVisible || opacity > 0
        enabled: !control.detailVisible
        opacity: control.detailVisible ? 0 : 1
        sourceComponent: control.searchActive ? searchView : control.installedView ? installedViewComponent : control.categoriesView ? categoryBrowserView : exploreView
        onLoaded: {
            if (item) {
                viewTransition.stop()
                item.opacity = 0
                viewTransition.target = item
                viewTransition.start()
            }
        }

        OpacityAnimator {
            id: viewTransition
            from: 0
            to: 1
            duration: Maui.Style.units.longDuration
            easing.type: Easing.InOutQuad
        }

        Behavior on opacity {
            NumberAnimation {
                duration: Maui.Style.units.longDuration
                easing.type: Easing.InOutQuad
            }
        }
    }

    AppDetailsView {
        id: flathubDetailsView
        anchors.fill: parent
        visible: control.detailVisible || opacity > 0
        enabled: control.detailVisible
        opacity: control.detailVisible ? 1 : 0
        z: 2
        itemData: control.remoteCatalog ? control.remoteCatalog.detailsFor(control.detailItem) : control.detailItem
        sourceTitle: control.remoteCatalog && control.remoteCatalog.selected ? control.remoteCatalog.selected.displayName
                     : control.otherSourcesOnly ? qsTr("Other Remotes") : qsTr("Flathub")
        operationPrefix: "flatpak-"
        showFlathubLinks: !control.otherSourcesOnly
        busy: appHub.busy
        openHandler: function(identifier) { appHub.launchFlatpak(identifier) }
        openVisibleResolver: function(item) { return item && item.status === "Installed" }
        actionTextResolver: item => control.remoteCatalog ? control.remoteCatalog.primaryAction(item)
                                                        : item && item.actionText ? String(item.actionText) : ""
        actionEnabledResolver: item => !control.remoteCatalog || (!!item && !appHub.busy
                                      && (!control.remoteCatalog.installedApps[item.identifier] || control.remoteCatalog.fromRemote(item)))
        removeHandler: control.remoteCatalog && resolvedActionText === "Update"
                       ? (item => control.remoteCatalog.applyAction(item, "remove")) : null
        actionHandler: function(identifier, item) {
            if (control.remoteCatalog)
                control.remoteCatalog.applyAction(item, control.remoteCatalog.primaryAction(item).toLowerCase())
            else if (control.otherSourcesOnly)
                appHub.removeInstalledFlatpak(identifier, control.selectedInstalledScope === "system")
            else
                control.flatpakAction(identifier)
        }
        onBackRequested: control.closeDetails()
        onSimilarRequested: function(item) { control.openDetails(item) }

        Behavior on opacity {
            NumberAnimation {
                duration: Maui.Style.units.longDuration
                easing.type: Easing.InOutQuad
            }
        }
    }

    Connections {
        target: appHub

        function onFlathubAppDetailsReady(details) {
            if (control.otherSourcesOnly || !control.detailVisible || !control.detailItem || !details)
                return

            const currentIdentifier = control.detailItem.identifier ? String(control.detailItem.identifier) : ""
            const receivedIdentifier = details.identifier ? String(details.identifier) : ""
            if (currentIdentifier === receivedIdentifier)
                control.detailItem = details
        }
    }

    Component {
        id: exploreView

        Maui.ScrollColumn {
            id: exploreScroll
            readonly property var remote: control.remoteCatalog
            readonly property bool loading: remote ? remote.feedback.length > 0 && appHub.busy : appHub.flathubCollectionLoading
            readonly property int featuredCount: remote ? remote.featured.length : appHub.flathubFeaturedModel.count
            padding: Maui.Style.contentMargins
            spacing: Maui.Style.space.big

            function forwardGridWheel(wheel) {
                const usePixelDelta = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                const horizontalDelta = usePixelDelta ? wheel.pixelDelta.x : wheel.angleDelta.x
                const verticalDelta = usePixelDelta ? wheel.pixelDelta.y : wheel.angleDelta.y

                if (Math.abs(verticalDelta) < Math.abs(horizontalDelta)) {
                    wheel.accepted = false
                    return
                }

                const pageFlickable = exploreScroll.flickable
                const maximumContentY = Math.max(0, pageFlickable.contentHeight - pageFlickable.height)
                pageFlickable.contentY = Math.max(0, Math.min(maximumContentY, pageFlickable.contentY - verticalDelta))
                wheel.accepted = true
            }

            Maui.SectionHeader {
                Layout.fillWidth: true
                readonly property var sourceRemote: exploreScroll.remote ? exploreScroll.remote.selected : null
                text1: sourceRemote ? sourceRemote.displayName : qsTr("Explore Flathub")
                text2: sourceRemote ? (sourceRemote.systemWide ? qsTranslate("main", "System") : qsTranslate("main", "User"))
                                    : qsTr("Find and install hundreds of apps and games for Linux.")
                label1.textFormat: Text.PlainText
                label1.wrapMode: sourceRemote ? Text.Wrap : Text.NoWrap
                label2.wrapMode: Text.Wrap
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                visible: !!exploreScroll.remote
                flat: false
                iconSource: "emblem-warning"
                label1.text: qsTranslate("main", "Outside Nitrux support")
                label2.text: qsTranslate("main", "Nitrux does not vet or support third-party catalogs or the applications they distribute.")
                label2.wrapMode: Text.Wrap
            }

            Rectangle {
                Layout.fillWidth: true
                visible: exploreScroll.featuredCount > 0
                color: Maui.Theme.alternateBackgroundColor
                radius: Maui.Style.radiusV
                border.color: Maui.Theme.backgroundColor
                border.width: 1
                implicitHeight: featuredLayout.implicitHeight + Maui.Style.contentMargins * 2

                ColumnLayout {
                    id: featuredLayout
                    anchors.fill: parent
                    anchors.margins: Maui.Style.contentMargins
                    spacing: Maui.Style.space.small

                    Maui.SectionHeader {
                        Layout.fillWidth: true
                        text1: qsTr("Featured")
                        text2: exploreScroll.remote ? "" : qsTr("Apps of the week from Flathub.")
                        label2.wrapMode: Text.Wrap
                    }

                    Item {
                        id: featuredCarouselFrame
                        Layout.fillWidth: true
                        Layout.preferredHeight: width < Maui.Style.units.gridUnit * 42 ? 400 : Maui.Style.units.gridUnit * 16
                        clip: true

                        Item {
                            id: featuredCarousel
                            anchors.fill: parent
                            clip: true

                            property int count: exploreScroll.featuredCount
                            property int currentIndex: 0
                            property bool randomized: false

                            function nextRandomIndex() {
                                if (count < 2)
                                    return currentIndex

                                var nextIndex = currentIndex
                                while (nextIndex === currentIndex)
                                    nextIndex = Math.floor(Math.random() * count)
                                return nextIndex
                            }

                            onCountChanged: {
                                if (count <= 0) {
                                    currentIndex = 0
                                    randomized = false
                                    return
                                }

                                if (currentIndex >= count)
                                    currentIndex = 0

                                if (!randomized && count > 1) {
                                    randomized = true
                                    currentIndex = Math.floor(Math.random() * count)
                                }
                            }

                            onCurrentIndexChanged: {
                                if (featuredRotationTimer.running)
                                    featuredRotationTimer.restart()
                            }

                            Repeater {
                                id: featuredRepeater
                                model: exploreScroll.remote ? exploreScroll.remote.featured : appHub.flathubFeaturedModel

                                delegate: Item {
                                    id: featuredSlide
                                    readonly property var entry: exploreScroll.remote ? modelData : model
                                    TapHandler {
                                        enabled: featuredSlide.currentSlide
                                        onTapped: control.openDetails(entry)
                                    }
                                    anchors.fill: parent
                                    property bool currentSlide: index === featuredCarousel.currentIndex
                                    opacity: currentSlide ? 1 : 0
                                    z: currentSlide ? 1 : 0

                                    Behavior on opacity {
                                        NumberAnimation {
                                            duration: Maui.Style.units.longDuration
                                            easing.type: Easing.InOutQuad
                                        }
                                    }
                                    property color bannerAccent: entry.accentColor ? entry.accentColor : Maui.Theme.alternateBackgroundColor
                                    property color bannerBackground: Maui.ColorUtils.tintWithAlpha(Maui.Theme.alternateBackgroundColor, bannerAccent, 0.28)
                                    property color bannerForeground: Maui.ColorUtils.brightnessForColor(bannerBackground) === Maui.ColorUtils.Light ? "#20202a" : "#ffffff"
                                    property color bannerSecondaryForeground: Maui.ColorUtils.tintWithAlpha(bannerForeground, bannerBackground, 0.55)
                                    readonly property real iconGroupWidth: Maui.Style.units.gridUnit * 10
                                    readonly property real previewMaximumWidth: Math.max(0, (featuredSlide.height - Maui.Style.space.medium * 2) * 5 / 2)
                                    readonly property real previewWidth: Math.max(0, Math.min(previewMaximumWidth, featuredSlide.width * 3 / 5))

                                    Rectangle {
                                        anchors.fill: parent
                                        radius: Maui.Style.radiusV
                                        color: featuredSlide.bannerBackground
                                        border.color: Maui.ColorUtils.tintWithAlpha(featuredSlide.bannerBackground, featuredSlide.bannerForeground, 0.18)
                                        border.width: 1
                                        clip: true

                                        RowLayout {
                                            anchors.top: parent.top
                                            anchors.bottom: parent.bottom
                                            anchors.horizontalCenter: parent.horizontalCenter
                                            anchors.topMargin: Maui.Style.space.medium
                                            anchors.bottomMargin: Maui.Style.space.medium
                                            width: Math.min(parent.width - Maui.Style.contentMargins * 2, Maui.Style.units.gridUnit * 64)
                                            spacing: Maui.Style.space.big

                                            ColumnLayout {
                                                Layout.fillHeight: true
                                                Layout.fillWidth: true
                                                Layout.preferredWidth: featuredSlide.iconGroupWidth
                                                Layout.minimumWidth: 0
                                                spacing: Maui.Style.space.small

                                                Maui.IconItem {
                                                    Layout.alignment: Qt.AlignHCenter
                                                    width: Maui.Style.iconSizes.huge
                                                    height: Maui.Style.iconSizes.huge
                                                    iconSizeHint: Maui.Style.iconSizes.huge
                                                    id: appIcon
                                                    imageSource: entry.iconUrl
                                                    iconSource: entry.icon
                                                }

                                                Label {
                                                    Layout.fillWidth: true
                                                    text: entry.name
                                                    color: featuredSlide.bannerForeground
                                                    horizontalAlignment: Text.AlignHCenter
                                                    font: Maui.Style.h2Font
                                                    elide: Text.ElideRight
                                                }

                                                Label {
                                                    Layout.fillWidth: true
                                                    text: entry.summary
                                                    color: featuredSlide.bannerSecondaryForeground
                                                    horizontalAlignment: Text.AlignHCenter
                                                    wrapMode: Text.WordWrap
                                                    maximumLineCount: 3
                                                    elide: Text.ElideRight
                                                }

                                                AppFinderChip {
                                                    Layout.alignment: Qt.AlignHCenter
                                                    text: entry.category || ""
                                                    visible: !exploreScroll.remote || text.length > 0
                                                }

                                            }

                                            Rectangle {
                                                id: screenshotFrame
                                                visible: (!exploreScroll.remote || !!featuredSlide.entry.screenshot) && featuredSlide.width >= Maui.Style.units.gridUnit * 42
                                                Layout.fillHeight: true
                                                Layout.fillWidth: false
                                                Layout.minimumWidth: featuredSlide.previewWidth
                                                Layout.preferredWidth: featuredSlide.previewWidth
                                                Layout.maximumWidth: featuredSlide.previewWidth
                                                color: "transparent"
                                                radius: Maui.Style.radiusV
                                                border.color: "transparent"
                                                border.width: 0
                                                clip: true
                                                layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
                                                layer.effect: MultiEffect {
                                                    maskEnabled: true
                                                    maskThresholdMin: 0.5
                                                    maskSpreadAtMin: 1.0
                                                    maskSpreadAtMax: 0.0
                                                    maskThresholdMax: 1.0
                                                    maskSource: ShaderEffectSource {
                                                        sourceItem: Rectangle {
                                                            width: screenshotFrame.width
                                                            height: screenshotFrame.height
                                                            radius: screenshotFrame.radius
                                                        }
                                                    }
                                                }

                                                Image {
                                                    id: screenshotImage
                                                    anchors.fill: parent
                                                    source: entry.screenshot || ""
                                                    fillMode: Image.PreserveAspectCrop
                                                    verticalAlignment: Image.AlignTop
                                                    asynchronous: true
                                                    cache: true
                                                    visible: status === Image.Ready
                                                }

                                                Label {
                                                    anchors.centerIn: parent
                                                    width: parent.width - Maui.Style.space.big * 2
                                                    text: entry.screenshotCaption ? entry.screenshotCaption : entry.summary
                                                    color: featuredSlide.bannerSecondaryForeground
                                                    horizontalAlignment: Text.AlignHCenter
                                                    wrapMode: Text.WordWrap
                                                    visible: !screenshotImage.visible
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        Timer {
                            id: featuredRotationTimer
                            interval: 6500
                            repeat: true
                            running: featuredCarouselFrame.visible && featuredCarousel.count > 1
                            onTriggered: featuredCarousel.currentIndex = featuredCarousel.nextRandomIndex()
                        }
                    }
                }
            }

            Maui.TabBar {
                id: collectionTabs
                Layout.fillWidth: true
                Layout.maximumWidth: Maui.Style.units.gridUnit * 40
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: Maui.Style.space.medium
                Layout.bottomMargin: Maui.Style.space.medium
                showNewTabButton: false
                Maui.Controls.showCSD: false
                currentIndex: exploreScroll.remote ? exploreScroll.remote.tab : appHub.flathubCollection
                clip: true

                readonly property real uniformTabWidth: Math.max(0, (width - leftPadding - rightPadding - spacing * 3) / 4)

                onCurrentIndexChanged: {
                    if (currentIndex < 0)
                        return
                    if (exploreScroll.remote)
                        exploreScroll.remote.tab = currentIndex
                    else if (appHub.flathubCollection !== currentIndex)
                        appHub.flathubCollection = currentIndex
                }

                background: Rectangle {
                    color: Maui.Theme.alternateBackgroundColor
                    radius: height / 2
                }

                Maui.TabButton {
                    width: collectionTabs.uniformTabWidth
                    text: exploreScroll.remote ? qsTr("All") : qsTr("Trending")
                    closeButtonVisible: false
                }

                Maui.TabButton {
                    width: collectionTabs.uniformTabWidth
                    text: exploreScroll.remote ? qsTranslate("main", "Installed") : qsTr("Popular")
                    closeButtonVisible: false
                }

                Maui.TabButton {
                    width: collectionTabs.uniformTabWidth
                    text: qsTr("New")
                    closeButtonVisible: false
                }

                Maui.TabButton {
                    width: collectionTabs.uniformTabWidth
                    text: qsTr("Updated")
                    closeButtonVisible: false
                }
            }

            Maui.GridBrowser {
                id: collectionGrid
                readonly property real availableLayoutWidth: parent ? parent.width : 0
                readonly property int fittedColumns: Math.max(1, Math.min(4, count, Math.floor(availableLayoutWidth / itemSize)))

                Layout.fillWidth: holder.visible
                Layout.preferredWidth: holder.visible ? availableLayoutWidth : Math.min(availableLayoutWidth, itemSize * fittedColumns)
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredHeight: holder.visible ? Math.max(holder.implicitHeight, exploreScroll.availableHeight - y) : contentHeight
                padding: 0
                itemSize: Maui.Style.units.gridUnit * 17
                itemHeight: Maui.Style.units.gridUnit * 6
                adaptContent: true
                wheelResizeEnabled: false
                pinchEnabled: false
                verticalScrollBarPolicy: ScrollBar.AlwaysOff
                model: exploreScroll.remote ? exploreScroll.remote.collection.slice(0, exploreScroll.remote.limit) : appHub.flathubCollectionModel
                flickable.interactive: false

                holder.visible: count === 0
                holder.title: exploreScroll.loading ? qsTr("Loading...") : qsTr("No apps available!")
                holder.body: exploreScroll.remote ? exploreScroll.remote.feedback : exploreScroll.loading ? qsTr("Fetching from Flathub.") : qsTr("Flathub could not be loaded.")
                holder.content: Maui.ProgressIndicator {
                    id: collectionProgress
                    visible: exploreScroll.loading
                    width: collectionGrid.width * 0.7

                    Binding {
                        target: collectionProgress.background
                        property: "radius"
                        value: Maui.Style.radiusV
                    }
                }

                delegate: Item {
                    readonly property var entry: exploreScroll.remote ? modelData : model
                    width: GridView.view.cellWidth
                    height: GridView.view.cellHeight

                    Maui.ListBrowserDelegate {
                        anchors.fill: parent
                        anchors.margins: Maui.Style.space.small
                        flat: false
                        imageSource: entry.iconUrl
                        iconSource: entry.icon
                        iconSizeHint: Maui.Style.iconSizes.big
                        template.leftLabels.spacing: Maui.Style.space.small
                        label1.text: entry.name
                        label1.font.weight: Font.DemiBold
                        label1.elide: Text.ElideRight
                        label2.text: entry.summary
                        label2.wrapMode: Text.WordWrap
                        label2.maximumLineCount: 2
                        label2.elide: Text.ElideRight
                        onClicked: control.openDetails(entry)
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.NoButton
                    propagateComposedEvents: true
                    scrollGestureEnabled: true
                    z: 100
                    onWheel: (wheel) => exploreScroll.forwardGridWheel(wheel)
                }
            }

            Button {
                Layout.alignment: Qt.AlignHCenter
                visible: exploreScroll.remote ? exploreScroll.remote.collection.length > exploreScroll.remote.limit : appHub.flathubCollectionHasMore
                enabled: !exploreScroll.loading
                text: exploreScroll.remote ? qsTr("More Applications") : exploreScroll.loading
                      ? qsTr("Loading…")
                      : qsTr("More %1").arg(control.flathubCollectionTitle(appHub.flathubCollection))
                onClicked: {
                    if (exploreScroll.remote)
                        exploreScroll.remote.limit += 12
                    else
                        appHub.loadMoreFlathubCollection()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: exploreScroll.container.width
                spacing: Maui.Style.space.small

                Repeater {
                    model: exploreScroll.remote ? [] : control.flathubCategorySections

                    delegate: ColumnLayout {
                        id: categorySection
                        required property var modelData

                        readonly property var apps: appHub.flathubCategoryModel(modelData.category)
                        readonly property bool loading: appHub.flathubCategoryRevision >= 0 && appHub.flathubCategoryLoading(modelData.category)
                        readonly property bool hasMore: appHub.flathubCategoryRevision >= 0 && appHub.flathubCategoryHasMore(modelData.category)

                        Layout.fillWidth: true
                        Layout.preferredWidth: exploreScroll.container.width
                        spacing: Maui.Style.space.small
                        visible: loading || (apps && apps.count > 0)

                        Maui.SectionHeader {
                            Layout.fillWidth: false
                            Layout.preferredWidth: categoryGrid.width
                            Layout.alignment: Qt.AlignHCenter
                            text1: categorySection.modelData.title
                        }

                        Maui.GridBrowser {
                            id: categoryGrid
                            readonly property real availableLayoutWidth: exploreScroll.container.width
                            readonly property int fittedColumns: Math.max(1, Math.min(4, count, Math.floor(availableLayoutWidth / itemSize)))

                            Layout.fillWidth: false
                            Layout.preferredWidth: Math.min(availableLayoutWidth, itemSize * fittedColumns)
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredHeight: Math.max(contentHeight, holder.visible ? Maui.Style.units.gridUnit * 10 : 0)
                            padding: 0
                            itemSize: Maui.Style.units.gridUnit * 17
                            itemHeight: Maui.Style.units.gridUnit * 6
                            adaptContent: true
                            wheelResizeEnabled: false
                            pinchEnabled: false
                            verticalScrollBarPolicy: ScrollBar.AlwaysOff
                            model: categorySection.apps
                            flickable.interactive: false

                            holder.visible: count === 0
                            holder.title: qsTr("Loading applications")
                            holder.body: qsTr("Fetching this Flathub category.")

                            delegate: Item {
                                width: GridView.view.cellWidth
                                height: GridView.view.cellHeight

                                Maui.ListBrowserDelegate {
                                    anchors.fill: parent
                                    anchors.margins: Maui.Style.space.small
                                    flat: false
                                    imageSource: model.iconUrl
                                    iconSource: model.icon
                                    iconSizeHint: Maui.Style.iconSizes.big
                                    template.leftLabels.spacing: Maui.Style.space.small
                                    label1.text: model.name
                                    label1.font.weight: Font.DemiBold
                                    label1.elide: Text.ElideRight
                                    label2.text: model.summary
                                    label2.wrapMode: Text.WordWrap
                                    label2.maximumLineCount: 2
                                    label2.elide: Text.ElideRight
                                    onClicked: control.openDetails(model)
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.NoButton
                                propagateComposedEvents: true
                                scrollGestureEnabled: true
                                z: 100
                                onWheel: (wheel) => exploreScroll.forwardGridWheel(wheel)
                            }
                        }

                        Button {
                            Layout.alignment: Qt.AlignHCenter
                            visible: categorySection.apps && categorySection.apps.count > 0 && categorySection.hasMore
                            enabled: !categorySection.loading
                            text: categorySection.loading ? qsTr("Loading…") : categorySection.modelData.moreTitle
                            onClicked: appHub.loadMoreFlathubCategory(categorySection.modelData.category)
                        }

                    }
                }
            }

        }
    }

    Component {
        id: categoryBrowserView

        Loader {
            anchors.fill: parent
            sourceComponent: control.selectedCategory.length > 0 ? categoryDetailView : categoryOverviewView
        }
    }

    Component {
        id: categoryOverviewView

        Maui.ScrollColumn {
            id: categoryOverviewScroll
            padding: Maui.Style.contentMargins
            spacing: Maui.Style.space.big

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: qsTr("Browse Flathub Categories")
                text2: qsTr("Explore applications by purpose.")
                label2.wrapMode: Text.Wrap
            }

            Maui.GridBrowser {
                id: categoryOverviewGrid
                readonly property real availableLayoutWidth: parent ? parent.width : 0
                readonly property int fittedColumns: Math.max(1, Math.min(4, count, Math.floor(availableLayoutWidth / itemSize)))

                Layout.fillWidth: false
                Layout.preferredWidth: Math.min(availableLayoutWidth, itemSize * fittedColumns)
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredHeight: contentHeight
                padding: 0
                itemSize: Maui.Style.units.gridUnit * 16
                itemHeight: Maui.Style.units.gridUnit * 10
                adaptContent: true
                wheelResizeEnabled: false
                pinchEnabled: false
                verticalScrollBarPolicy: ScrollBar.AlwaysOff
                flickable.interactive: false
                model: control.flathubBrowseCategories

                delegate: Item {
                    width: GridView.view.cellWidth
                    height: GridView.view.cellHeight
                    required property var modelData

                    Maui.GridBrowserDelegate {
                        anchors.fill: parent
                        anchors.margins: Maui.Style.space.small
                        iconSource: modelData.icon
                        iconSizeHint: Maui.Style.iconSizes.huge
                        label1.text: modelData.title
                        label1.font: Maui.Style.h2Font
                        label1.color: Maui.ColorUtils.brightnessForColor(modelData.color) === Maui.ColorUtils.Light ? "#20202a" : "#ffffff"
                        background: Rectangle {
                            color: modelData.color
                            radius: Maui.Style.radiusV
                        }
                        onClicked: control.browseCategory(modelData.category, "")
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.NoButton
                    propagateComposedEvents: true
                    scrollGestureEnabled: true
                    z: 100
                    onWheel: (wheel) => {
                        const usePixelDelta = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                        const verticalDelta = usePixelDelta ? wheel.pixelDelta.y : wheel.angleDelta.y
                        const flickable = categoryOverviewScroll.flickable
                        const maximumContentY = Math.max(0, flickable.contentHeight - flickable.height)
                        flickable.contentY = Math.max(0, Math.min(maximumContentY, flickable.contentY - verticalDelta))
                        wheel.accepted = true
                    }
                }
            }
        }
    }

    Component {
        id: categoryDetailView

        Maui.ScrollColumn {
            id: categoryDetailScroll
            padding: Maui.Style.contentMargins
            spacing: Maui.Style.space.big

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: control.selectedCategoryInfo ? control.selectedCategoryInfo.title : ""
                text2: qsTr("Showing %1 applications from Flathub.").arg(appHub.flathubBrowseModel.count)
                label2.wrapMode: Text.Wrap
            }

            Rectangle {
                Layout.fillWidth: true
                visible: appHub.flathubBrowseFeaturedModel.count > 0
                implicitHeight: categoryFeaturedFrame.implicitHeight
                color: "transparent"

                Item {
                    id: categoryFeaturedFrame
                    anchors.left: parent.left
                    anchors.right: parent.right
                    implicitHeight: width < Maui.Style.units.gridUnit * 42 ? Maui.Style.units.gridUnit * 13 : Maui.Style.units.gridUnit * 16
                    clip: true

                    Repeater {
                        model: appHub.flathubBrowseFeaturedModel

                        delegate: Rectangle {
                            id: categoryFeaturedSlide
                            TapHandler { onTapped: control.openDetails(model) }
                            anchors.fill: parent
                            radius: Maui.Style.radiusV
                            color: control.selectedCategoryInfo
                                   ? Maui.ColorUtils.tintWithAlpha(Maui.Theme.alternateBackgroundColor, control.selectedCategoryInfo.color, 0.55)
                                   : Maui.Theme.alternateBackgroundColor
                            border.color: Maui.Theme.backgroundColor
                            border.width: 1
                            clip: true

                            readonly property color bannerForeground: Maui.ColorUtils.brightnessForColor(color) === Maui.ColorUtils.Light ? "#20202a" : "#ffffff"
                            readonly property color secondaryForeground: Maui.ColorUtils.tintWithAlpha(bannerForeground, color, 0.55)
                            readonly property real previewMaximumWidth: Math.max(0, (height - Maui.Style.space.medium * 2) * 5 / 2)
                            readonly property real previewWidth: Math.max(0, Math.min(previewMaximumWidth, width * 3 / 5))

                            RowLayout {
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.topMargin: Maui.Style.space.medium
                                anchors.bottomMargin: Maui.Style.space.medium
                                width: Math.min(parent.width - Maui.Style.contentMargins * 2, Maui.Style.units.gridUnit * 64)
                                spacing: Maui.Style.space.big

                                ColumnLayout {
                                    Layout.fillHeight: true
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: Maui.Style.units.gridUnit * 10
                                    Layout.minimumWidth: 0
                                    spacing: Maui.Style.space.small

                                    Maui.IconItem {
                                        Layout.alignment: Qt.AlignHCenter
                                        width: Maui.Style.iconSizes.huge
                                        height: Maui.Style.iconSizes.huge
                                        iconSizeHint: Maui.Style.iconSizes.huge
                                        imageSource: model.iconUrl
                                        iconSource: model.icon
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: model.name
                                        color: categoryFeaturedSlide.bannerForeground
                                        horizontalAlignment: Text.AlignHCenter
                                        font: Maui.Style.h2Font
                                        elide: Text.ElideRight
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        text: model.summary
                                        color: categoryFeaturedSlide.secondaryForeground
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.WordWrap
                                        maximumLineCount: 3
                                        elide: Text.ElideRight
                                    }

                                    AppFinderChip {
                                        Layout.alignment: Qt.AlignHCenter
                                        text: control.selectedCategoryInfo ? control.selectedCategoryInfo.title : model.category
                                    }
                                }

                                Rectangle {
                                    id: categoryScreenshotFrame
                                    visible: categoryFeaturedSlide.width >= Maui.Style.units.gridUnit * 42
                                    Layout.fillHeight: true
                                    Layout.minimumWidth: categoryFeaturedSlide.previewWidth
                                    Layout.preferredWidth: categoryFeaturedSlide.previewWidth
                                    Layout.maximumWidth: categoryFeaturedSlide.previewWidth
                                    color: "transparent"
                                    radius: Maui.Style.radiusV
                                    clip: true
                                    layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
                                    layer.effect: MultiEffect {
                                        maskEnabled: true
                                        maskThresholdMin: 0.5
                                        maskSpreadAtMin: 1.0
                                        maskSpreadAtMax: 0.0
                                        maskThresholdMax: 1.0
                                        maskSource: ShaderEffectSource {
                                            sourceItem: Rectangle {
                                                width: categoryScreenshotFrame.width
                                                height: categoryScreenshotFrame.height
                                                radius: categoryScreenshotFrame.radius
                                            }
                                        }
                                    }

                                    Image {
                                        id: categoryScreenshotImage
                                        anchors.fill: parent
                                        source: model.screenshot
                                        fillMode: Image.PreserveAspectCrop
                                        verticalAlignment: Image.AlignTop
                                        asynchronous: true
                                        cache: true
                                        visible: status === Image.Ready
                                    }

                                    Label {
                                        anchors.centerIn: parent
                                        width: parent.width - Maui.Style.space.big * 2
                                        text: model.screenshotCaption.length > 0 ? model.screenshotCaption : model.summary
                                        color: categoryFeaturedSlide.secondaryForeground
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.WordWrap
                                        visible: !categoryScreenshotImage.visible
                                    }
                                }
                            }
                        }
                    }
                }
            }

            Flow {
                Layout.fillWidth: false
                Layout.maximumWidth: parent ? parent.width : implicitWidth
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: Maui.Style.space.medium
                Layout.bottomMargin: Maui.Style.space.medium
                spacing: Maui.Style.space.small

                Repeater {
                    model: control.selectedCategoryInfo ? control.selectedCategoryInfo.filters : []

                    delegate: AppFinderChip {
                        required property var modelData
                        text: modelData.title
                        checkable: true
                        autoExclusive: true
                        checked: control.selectedSubcategory === modelData.value
                        onClicked: control.browseCategory(control.selectedCategory, modelData.value)
                    }
                }
            }

            Maui.GridBrowser {
                id: categoryBrowseGrid
                readonly property real availableLayoutWidth: parent ? parent.width : 0
                readonly property int fittedColumns: Math.max(1, Math.min(4, count, Math.floor(availableLayoutWidth / itemSize)))

                Layout.fillWidth: holder.visible
                Layout.preferredWidth: holder.visible ? availableLayoutWidth : Math.min(availableLayoutWidth, itemSize * fittedColumns)
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredHeight: holder.visible ? Math.max(holder.implicitHeight, categoryDetailScroll.availableHeight - y) : contentHeight
                padding: 0
                itemSize: Maui.Style.units.gridUnit * 17
                itemHeight: Maui.Style.units.gridUnit * 6
                adaptContent: true
                wheelResizeEnabled: false
                pinchEnabled: false
                verticalScrollBarPolicy: ScrollBar.AlwaysOff
                model: appHub.flathubBrowseModel
                flickable.interactive: false

                holder.visible: count === 0
                holder.title: appHub.flathubBrowseLoading ? qsTr("Loading applications") : qsTr("No applications found")
                holder.body: appHub.flathubBrowseLoading ? qsTr("Fetching this Flathub category.") : qsTr("No applications match this category filter.")

                delegate: Item {
                    width: GridView.view.cellWidth
                    height: GridView.view.cellHeight

                    Maui.ListBrowserDelegate {
                        anchors.fill: parent
                        anchors.margins: Maui.Style.space.small
                        flat: false
                        imageSource: model.iconUrl
                        iconSource: model.icon
                        iconSizeHint: Maui.Style.iconSizes.big
                        template.leftLabels.spacing: Maui.Style.space.small
                        label1.text: model.name
                        label1.font.weight: Font.DemiBold
                        label1.elide: Text.ElideRight
                        label2.text: model.summary
                        label2.wrapMode: Text.WordWrap
                        label2.maximumLineCount: 2
                        label2.elide: Text.ElideRight
                        onClicked: control.openDetails(model)
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.NoButton
                    propagateComposedEvents: true
                    scrollGestureEnabled: true
                    z: 100
                    onWheel: (wheel) => {
                        const usePixelDelta = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                        const verticalDelta = usePixelDelta ? wheel.pixelDelta.y : wheel.angleDelta.y
                        const flickable = categoryDetailScroll.flickable
                        const maximumContentY = Math.max(0, flickable.contentHeight - flickable.height)
                        flickable.contentY = Math.max(0, Math.min(maximumContentY, flickable.contentY - verticalDelta))
                        wheel.accepted = true
                    }
                }
            }

            Button {
                Layout.alignment: Qt.AlignHCenter
                visible: control.selectedSubcategory.length === 0 && appHub.flathubBrowseHasMore
                enabled: !appHub.flathubBrowseLoading
                text: appHub.flathubBrowseLoading ? qsTr("Loading…") : qsTr("More Applications")
                onClicked: appHub.loadMoreFlathubBrowseCategory()
            }
        }
    }

    Component {
        id: installedViewComponent

        Maui.ScrollColumn {
            id: installedScroll
            padding: Maui.Style.contentMargins
            spacing: Maui.Style.space.big

            function forwardListWheel(wheel) {
                const usePixelDelta = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                const horizontalDelta = usePixelDelta ? wheel.pixelDelta.x : wheel.angleDelta.x
                const verticalDelta = usePixelDelta ? wheel.pixelDelta.y : wheel.angleDelta.y

                if (Math.abs(verticalDelta) < Math.abs(horizontalDelta)) {
                    wheel.accepted = false
                    return
                }

                const pageFlickable = installedScroll.flickable
                const maximumContentY = Math.max(0, pageFlickable.contentHeight - pageFlickable.height)
                pageFlickable.contentY = Math.max(0, Math.min(maximumContentY, pageFlickable.contentY - verticalDelta))
                wheel.accepted = true
            }

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: control.otherSourcesOnly ? qsTr("Other Remotes") : qsTr("Manage Flatpaks")
                text2: control.otherSourcesOnly ? qsTr("Manage applications installed from other remotes.") : qsTr("Browse and manage installed Flatpak applications.")
                label2.wrapMode: Text.Wrap
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                visible: control.otherSourcesOnly
                flat: false
                iconSource: "emblem-warning"
                label1.text: qsTr("Outside Nitrux support")
                label2.text: qsTr("Nitrux does not vet or support third-party catalogs or the applications they distribute.")
                label2.wrapMode: Text.Wrap
            }

            Rectangle {
                Layout.fillWidth: true
                visible: !control.otherSourcesOnly && appHub.flathubUpdatesModel.count > 0
                color: Maui.Theme.alternateBackgroundColor
                radius: Maui.Style.radiusV
                border.color: Maui.Theme.backgroundColor
                border.width: 1
                implicitHeight: updatesLayout.implicitHeight + Maui.Style.contentMargins * 2

                ColumnLayout {
                    id: updatesLayout
                    anchors.fill: parent
                    anchors.margins: Maui.Style.contentMargins
                    spacing: Maui.Style.space.small

                    Maui.SectionHeader {
                        Layout.fillWidth: true
                        text1: qsTr("Available Updates (%1)").arg(appHub.flathubUpdatesModel.count)
                        text2: qsTr("New Flatpak versions available from Flathub.")
                        label2.wrapMode: Text.Wrap
                    }

                    Repeater {
                        model: appHub.flathubUpdatesModel

                        delegate: Maui.ListBrowserDelegate {
                            id: updateDelegate
                            mouseArea.z: -1

                            readonly property bool updating: appHub.flatpakUpdateIdentifier === model.identifier && !appHub.flatpakUpdateSystemWide

                            Layout.fillWidth: true
                            iconSource: model.icon
                            iconSizeHint: Maui.Style.iconSizes.big
                            template.leftLabels.spacing: Maui.Style.space.small
                            label1.text: model.name
                            label1.font.weight: Font.DemiBold
                            label1.elide: Text.ElideRight
                            label2.text: model.version.length > 0
                                         ? qsTr("Version %1 • %2 download").arg(model.version).arg(control.sizeText(model.size))
                                         : qsTr("A new version is available")
                            label2.elide: Text.ElideRight

                            Button {
                                text: updateDelegate.updating ? appHub.operationLabel : qsTr("Update")
                                contentItem: ActionOperationLabel {
                                    text: parent.text
                        textFont: parent.font
                        textColor: parent.enabled ? Maui.Theme.textColor : Maui.Theme.disabledTextColor
                                    busy: updateDelegate.updating
                                }
                                onClicked: appHub.updateFlatpak(model.identifier)
                            }

                            NumberAnimation {
                                id: updateDelegateRemoval
                                target: updateDelegate
                                property: "opacity"
                                to: 0
                                duration: Maui.Style.units.longDuration
                                easing.type: Easing.InOutQuad
                            }

                            Connections {
                                target: appHub
                                function onFlatpakOperationFinished(identifier, action, success, error) {
                                    if (success && action === "update" && updateDelegate.updating
                                            && identifier === model.identifier)
                                        updateDelegateRemoval.start()
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                visible: !control.otherSourcesOnly && appHub.flathubRuntimeUpdatesModel.count > 0
                Layout.topMargin: appHub.flathubUpdatesModel.count > 0 ? Math.max(0, Maui.Style.space.big - installedScroll.spacing) : 0
                color: Maui.Theme.alternateBackgroundColor
                radius: Maui.Style.radiusV
                border.color: Maui.Theme.backgroundColor
                border.width: 1
                implicitHeight: runtimeUpdatesLayout.implicitHeight + Maui.Style.contentMargins * 2

                ColumnLayout {
                    id: runtimeUpdatesLayout
                    anchors.fill: parent
                    anchors.margins: Maui.Style.contentMargins
                    spacing: Maui.Style.space.small

                    Maui.SectionHeader {
                        Layout.fillWidth: true
                        text1: qsTr("Runtime Updates (%1)").arg(appHub.flathubRuntimeUpdatesModel.count)
                        text2: qsTr("New Flatpak runtime versions available from Flathub.")
                        label2.wrapMode: Text.Wrap
                    }

                    Repeater {
                        model: appHub.flathubRuntimeUpdatesModel

                        delegate: Maui.ListBrowserDelegate {
                            id: runtimeUpdateDelegate
                            mouseArea.z: -1

                            readonly property bool updating: appHub.flatpakUpdateIdentifier === model.identifier
                                                            && appHub.flatpakUpdateSystemWide === (model.integration === "system")

                            Layout.fillWidth: true
                            iconSource: model.icon
                            iconSizeHint: Maui.Style.iconSizes.big
                            template.leftLabels.spacing: Maui.Style.space.small
                            label1.text: model.name
                            label1.font.weight: Font.DemiBold
                            label1.elide: Text.ElideRight
                            label2.text: model.version.length > 0
                                         ? qsTr("Version %1 • %2 download").arg(model.version).arg(control.sizeText(model.size))
                                         : qsTr("A new runtime version is available")
                            label2.elide: Text.ElideRight

                            Button {
                                text: runtimeUpdateDelegate.updating ? appHub.operationLabel : qsTr("Update")
                                contentItem: ActionOperationLabel {
                                    text: parent.text
                        textFont: parent.font
                        textColor: parent.enabled ? Maui.Theme.textColor : Maui.Theme.disabledTextColor
                                    busy: runtimeUpdateDelegate.updating
                                }
                                onClicked: appHub.updateFlatpakRuntime(model.identifier, model.integration === "system")
                            }

                            NumberAnimation {
                                id: runtimeUpdateDelegateRemoval
                                target: runtimeUpdateDelegate
                                property: "opacity"
                                to: 0
                                duration: Maui.Style.units.longDuration
                                easing.type: Easing.InOutQuad
                            }

                            Connections {
                                target: appHub
                                function onFlatpakOperationFinished(identifier, action, success, error) {
                                    if (success && action === "update" && runtimeUpdateDelegate.updating
                                            && identifier === model.identifier)
                                        runtimeUpdateDelegateRemoval.start()
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: !control.otherSourcesOnly
                Layout.topMargin: (appHub.flathubUpdatesModel.count > 0 || appHub.flathubRuntimeUpdatesModel.count > 0) ? Math.max(0, 16 - installedScroll.spacing) : 0
                Layout.preferredHeight: installedBrowser.holder.visible ? Math.max(implicitHeight, installedScroll.availableHeight - y) : implicitHeight
                color: Maui.Theme.alternateBackgroundColor
                radius: Maui.Style.radiusV
                border.color: Maui.Theme.backgroundColor
                border.width: 1
                implicitHeight: installedLayout.implicitHeight + Maui.Style.contentMargins * 2

                ColumnLayout {
                    id: installedLayout
                    anchors.fill: parent
                    anchors.margins: Maui.Style.contentMargins
                    spacing: Maui.Style.space.small

                    Maui.SectionHeader {
                        Layout.fillWidth: true
                        text1: qsTr("User Applications (%1)").arg(appHub.flathubModel.count)
                        text2: qsTr("Flatpaks available to the current user.")
                        label2.wrapMode: Text.Wrap
                    }

                    Maui.ListBrowser {
                        id: installedBrowser
                        readonly property bool traceRows: Qt.application.arguments.includes("--debug-installed-rows")
                        function logRows(event) {
                            if (Window.window)
                                Window.window.logInstalledRows("Flathub", flickable, event)
                        }

                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        verticalScrollBarPolicy: ScrollBar.AlwaysOff
                        padding: 0
                        clip: true
                        model: appHub.flathubModel
                        flickable.interactive: false
                        flickable.reuseItems: false

                        holder.visible: count === 0
                        holder.title: appHub.flatpakInstalledLoading ? qsTr("Loading Flatpaks…") : qsTr("No User Flatpaks Installed")
                        holder.body: appHub.flatpakInstalledLoading ? qsTr("Reading installed applications…") : qsTr("Flatpaks installed for the current user will appear here.")

                        delegate: Maui.ListBrowserDelegate {
                            id: userInstalledDelegate
                            readonly property int diagnosticIndex: index
                            visible: index >= 0
                            Component.onCompleted: {
                                if (installedBrowser.traceRows)
                                    Qt.callLater(installedBrowser.logRows, "created")
                            }
                            onHoveredChanged: {
                                if (installedBrowser.traceRows)
                                    installedBrowser.logRows(hovered ? "enter" : "leave")
                            }
                            width: ListView.view.width
                            mouseArea.preventStealing: true
                            mouseArea.z: -1
                            isCurrentItem: control.selectedInstalledScope === "user" && control.selectedInstalledIdentifier === model.identifier
                            onClicked: control.openDetails(model)
                            iconSource: model.icon
                            iconSizeHint: Maui.Style.iconSizes.big
                            template.leftLabels.spacing: Maui.Style.space.small
                            label1.text: model.name
                            label1.font.weight: Font.DemiBold
                            label1.elide: Text.ElideRight
                            label1.renderType: Text.QtRendering
                            label2.text: qsTr("%1 • %2").arg(model.version.length > 0 ? model.version : qsTr("Version unavailable")).arg(control.sizeText(model.size))
                            label2.elide: Text.ElideRight
                            label2.renderType: Text.QtRendering

                            ToolButton {
                                text: qsTr("Manage Add-Ons")
                                icon.name: "plugins"
                                icon.color: control.contrastingForeground(down || checked
                                                                          ? Maui.Theme.highlightColor
                                                                          : (hovered
                                                                             ? Maui.Theme.hoverColor
                                                                             : userInstalledDelegate.effectiveBackgroundColor))
                                display: ToolButton.IconOnly
                                enabled: !appHub.busy
                                ToolTip.visible: hovered
                                ToolTip.text: text
                                onClicked: {
                                    flatpakAddonsDialog.applicationName = model.name
                                    appHub.loadFlatpakAddons(model.identifier, false)
                                    flatpakAddonsDialog.open()
                                }
                            }

                            ToolButton {
                                text: qsTr("Roll Back")
                                icon.name: "edit-undo"
                                icon.color: control.contrastingForeground(down || checked
                                                                          ? Maui.Theme.highlightColor
                                                                          : (hovered
                                                                             ? Maui.Theme.hoverColor
                                                                             : userInstalledDelegate.effectiveBackgroundColor))
                                display: ToolButton.IconOnly
                                enabled: !appHub.busy
                                ToolTip.visible: hovered
                                ToolTip.text: text
                                onClicked: {
                                    flatpakRollbackDialog.identifier = model.identifier
                                    flatpakRollbackDialog.applicationName = model.name
                                    flatpakRollbackDialog.systemWide = false
                                    appHub.prepareFlatpakRollback(model.identifier, false)
                                }
                                ActionBusyIndicator {
                                    anchors.right: parent.right
                                    anchors.rightMargin: Maui.Style.space.tiny
                                    anchors.verticalCenter: parent.verticalCenter
                                    running: appHub.busy && appHub.operationIdentifier === model.identifier
                                             && (appHub.operationAction === "flatpak-rollback-prepare" || appHub.operationAction === "flatpak-rollback")
                                }
                            }

                            Button {
                                id: userRemoveButton
                                readonly property bool removing: appHub.busy && appHub.operationAction === "flatpak-remove"
                                                                 && appHub.operationIdentifier === model.identifier
                                text: qsTr("Remove")
                                icon.name: "edit-delete"
                                Maui.Controls.status: Maui.Controls.Negative
                                display: Button.IconOnly
                                enabled: !appHub.busy || removing
                                ToolTip.visible: hovered
                                ToolTip.text: text
                                onClicked: if (!appHub.busy) appHub.removeInstalledFlatpak(model.identifier, false)
                                Binding {
                                    target: userRemoveButton.contentItem
                                    property: "opacity"
                                    value: userRemoveButton.removing ? 0 : 1
                                }
                                ActionBusyIndicator {
                                    anchors.centerIn: parent
                                    Maui.Theme.textColor: userRemoveButton.icon.color
                                    running: parent.removing
                                }
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.NoButton
                            propagateComposedEvents: true
                            scrollGestureEnabled: true
                            z: 100
                            onWheel: (wheel) => installedScroll.forwardListWheel(wheel)
                        }
                    }
                }
            }

            Rectangle {
                readonly property bool otherSources: control.otherSourcesOnly
                readonly property var installedSource: otherSources ? appHub.otherFlatpakModel : appHub.systemFlatpakModel
                id: sourceCard
                Layout.fillWidth: true
                Layout.topMargin: Math.max(0, Maui.Style.space.big - installedScroll.spacing)
                visible: otherSources || installedSource.count > 0
                color: Maui.Theme.alternateBackgroundColor
                radius: Maui.Style.radiusV
                border.color: Maui.Theme.backgroundColor
                border.width: 1
                implicitHeight: systemInstalledLayout.implicitHeight + Maui.Style.contentMargins * 2

                ColumnLayout {
                    id: systemInstalledLayout
                    anchors.fill: parent
                    anchors.margins: Maui.Style.contentMargins
                    spacing: Maui.Style.space.small

                    Maui.SectionHeader {
                        Layout.fillWidth: true
                        text1: (sourceCard.otherSources ? qsTr("Applications from Other Sources (%1)") : qsTr("System Applications (%1)")).arg(sourceCard.installedSource.count)
                        text2: sourceCard.otherSources ? qsTr("Installed Flatpaks from repositories outside Flathub.") : qsTr("Flatpaks installed system-wide.")
                        label2.wrapMode: Text.Wrap
                    }

                    Maui.Holder {
                        Layout.fillWidth: true
                        visible: sourceCard.otherSources && sourceCard.installedSource.count === 0
                        title: qsTr("No Applications from Other Sources")
                    }

                    Repeater {
                        model: sourceCard.installedSource

                        delegate: Maui.ListBrowserDelegate {
                            id: systemInstalledDelegate
                            Layout.fillWidth: true
                            mouseArea.preventStealing: true
                            mouseArea.z: -1
                            isCurrentItem: control.selectedInstalledScope === model.integration && control.selectedInstalledIdentifier === model.identifier
                            onClicked: {
                                if (control.otherSourcesOnly) {
                                    control.selectedInstalledScope = model.integration
                                    control.selectedInstalledIdentifier = model.identifier
                                }
                                control.openDetails(model)
                            }
                            iconSource: model.icon
                            iconSizeHint: Maui.Style.iconSizes.big
                            template.leftLabels.spacing: Maui.Style.space.small
                            label1.text: model.name
                            label1.font.weight: Font.DemiBold
                            label1.elide: Text.ElideRight
                            label1.renderType: Text.QtRendering
                            label2.text: {
                                const details = qsTr("%1 • %2").arg(model.version.length > 0 ? model.version : qsTr("Version unavailable")).arg(control.sizeText(model.size))
                                return sourceCard.otherSources ? qsTr("%1 • %2").arg(details).arg(model.integration === "system" ? qsTr("System") : qsTr("User")) : details
                            }
                            label2.elide: Text.ElideRight
                            label2.renderType: Text.QtRendering

                            ToolButton {
                                text: qsTr("Manage Add-Ons")
                                icon.name: "plugins"
                                icon.color: control.contrastingForeground(down || checked
                                                                          ? Maui.Theme.highlightColor
                                                                          : (hovered
                                                                             ? Maui.Theme.hoverColor
                                                                             : systemInstalledDelegate.effectiveBackgroundColor))
                                display: ToolButton.IconOnly
                                enabled: !appHub.busy
                                ToolTip.visible: hovered
                                ToolTip.text: text
                                onClicked: {
                                    flatpakAddonsDialog.applicationName = model.name
                                    appHub.loadFlatpakAddons(model.identifier, model.integration === "system", control.otherSourcesOnly)
                                    flatpakAddonsDialog.open()
                                }
                            }

                            ToolButton {
                                text: qsTr("Roll Back")
                                icon.name: "edit-undo"
                                icon.color: control.contrastingForeground(down || checked
                                                                          ? Maui.Theme.highlightColor
                                                                          : (hovered
                                                                             ? Maui.Theme.hoverColor
                                                                             : systemInstalledDelegate.effectiveBackgroundColor))
                                display: ToolButton.IconOnly
                                enabled: !appHub.busy
                                ToolTip.visible: hovered
                                ToolTip.text: text
                                onClicked: {
                                    flatpakRollbackDialog.identifier = model.identifier
                                    flatpakRollbackDialog.applicationName = model.name
                                    flatpakRollbackDialog.systemWide = model.integration === "system"
                                    appHub.prepareFlatpakRollback(model.identifier, model.integration === "system")
                                }
                                ActionBusyIndicator {
                                    anchors.right: parent.right
                                    anchors.rightMargin: Maui.Style.space.tiny
                                    anchors.verticalCenter: parent.verticalCenter
                                    running: appHub.busy && appHub.operationIdentifier === model.identifier
                                             && (appHub.operationAction === "flatpak-rollback-prepare" || appHub.operationAction === "flatpak-rollback")
                                }
                            }

                            Button {
                                id: systemRemoveButton
                                readonly property bool removing: appHub.busy && appHub.operationAction === "flatpak-remove"
                                                                 && appHub.operationIdentifier === model.identifier
                                text: qsTr("Remove")
                                icon.name: "edit-delete"
                                Maui.Controls.status: Maui.Controls.Negative
                                display: Button.IconOnly
                                enabled: !appHub.busy || removing
                                ToolTip.visible: hovered
                                ToolTip.text: text
                                onClicked: if (!appHub.busy) appHub.removeInstalledFlatpak(model.identifier, model.integration === "system")
                                Binding {
                                    target: systemRemoveButton.contentItem
                                    property: "opacity"
                                    value: systemRemoveButton.removing ? 0 : 1
                                }
                                ActionBusyIndicator {
                                    anchors.centerIn: parent
                                    Maui.Theme.textColor: systemRemoveButton.icon.color
                                    running: parent.removing
                                }
                            }
                        }

                    }
                }
            }
        }
    }

    Component {
        id: searchView

        SearchResultsView {
            sourceModel: appHub.flathubModel
            operationPrefix: "flatpak-"
            query: control.query
            sourceTitle: qsTr("Flathub")
            sourceDescription: qsTr("Search applications across Flathub.")
            emptyTitle: qsTr("No Flathub results")
            emptyBody: qsTr("Try a different application name or category.")
            previewEnabled: true
            busy: appHub.busy
            actionHandler: function(identifier) { control.flatpakAction(identifier) }
            detailHandler: function(identifier, item) { control.openDetails(item) }
        }
    }

}
