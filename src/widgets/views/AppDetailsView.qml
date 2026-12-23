/*
 * SPDX-License-Identifier: BSD-3-Clause
 * Copyright 2025-2026 Nitrux Latinoamericana S.C.
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.mauikit.controls as Maui

import ".."

Maui.ScrollColumn {
    id: control

    property var itemData: null
    property string sourceTitle: ""
    property string developerFallback: ""
    property var openHandler: null
    property var openVisibleResolver: function(item) { return false }
    property var actionHandler: null
    property var removeHandler: null
    property var operationSource: appHub
    property var actionTextResolver: function(item) {
        return item && item.actionText ? String(item.actionText) : ""
    }
    property var actionEnabledResolver: function(item) { return true }
    property bool busy: false
    property string operationPrefix: ""
    property bool showFlathubLinks: false
    property bool descriptionIsMarkdown: false
    property bool releasesExpanded: false
    property int screenshotIndex: 0
    property var loadedScreenshotIndexes: []
    property int pendingPreviewScreenshotIndex: -1
    signal backRequested()
    signal similarRequested(var item)

    readonly property string itemName: control.value("name") || control.value("identifier") || qsTr("Application")
    readonly property string itemSummary: control.value("summary")
    readonly property string itemDeveloper: {
        const developer = control.value("developer")
        const filteredDeveloper = developer.toLowerCase() === control.sourceTitle.toLowerCase() ? "" : developer
        return filteredDeveloper.length > 0 ? filteredDeveloper : control.developerFallback
    }
    readonly property string itemDescription: control.value("description") || control.itemSummary
    readonly property string itemIdentifier: control.value("identifier")
    readonly property string itemVersion: control.value("version")
    readonly property string itemArchitecture: control.value("architecture")
    readonly property string itemCategory: control.value("category")
    readonly property string itemSize: control.value("size")
    readonly property string itemIntegration: control.value("integration")
    readonly property string itemLicense: control.value("license")
    readonly property string itemHomepage: control.value("homepage")
    readonly property string itemRuntime: control.value("runtime") || control.value("type")
    readonly property string itemOsTarget: control.value("osTarget")
    readonly property string itemIconUrl: control.value("iconUrl")
    readonly property string itemIcon: control.value("icon")
    readonly property string itemScreenshot: control.value("screenshot")
    property var itemScreenshots: []
    readonly property var catalogScreenshots: {
        const values = control.listValue("screenshots")
        return values.length > 0 ? values : control.itemScreenshot.length > 0 ? [control.itemScreenshot] : []
    }
    onCatalogScreenshotsChanged: itemScreenshots = catalogScreenshots
    readonly property var itemReleases: control.objectListValue("releases")
    readonly property var itemSimilarApps: control.objectListValue("similarApps")
    readonly property var itemLinks: {
        const links = []
        if (control.showFlathubLinks && control.itemIdentifier.length > 0)
            links.push({ title: qsTr("Flathub Page"), url: "https://flathub.org/apps/" + control.itemIdentifier, icon: "applications-internet" })
        if (control.itemHomepage.length > 0)
            links.push({ title: qsTr("Project Website"), url: control.itemHomepage, icon: "globe" })
        const changelog = control.value("changelog")
        if (control.itemRuntime === "Waydroid" && changelog.length > 0)
            links.push({ title: qsTr("Changelog"), url: changelog, icon: "documentinfo" })
        return links
    }
    readonly property string resolvedActionText: control.actionTextResolver(control.itemData)
    readonly property bool itemOperationActive: control.resolvedActionText.length > 0
                                                && control.operationSource.operationAction.startsWith(control.operationPrefix)
                                                && control.operationPrefix.length > 0
                                                && control.operationSource.operationIdentifier === control.itemIdentifier
    readonly property bool removingSeparately: control.removeHandler !== null && control.itemOperationActive
                                              && control.operationSource.operationAction === control.operationPrefix + "remove"
    readonly property string actionText: control.itemOperationActive && !control.removingSeparately
                                         ? control.operationSource.operationLabel : control.translatedAction(control.resolvedActionText)
    readonly property string removeText: control.removingSeparately ? control.operationSource.operationLabel : control.translatedAction("Remove")
    readonly property bool actionEnabled: control.actionEnabledResolver(control.itemData)
    readonly property bool compactLayout: Maui.Handy.isMobile || control.availableWidth < Maui.Style.units.gridUnit * 30
    readonly property int actionStatus: {
        const action = control.resolvedActionText.toLowerCase()
        return action === "install" || action === "build" || action === "activate" ? Maui.Controls.Positive
               : action === "remove" ? Maui.Controls.Negative
                                       : Maui.Controls.Normal
    }

    function translatedAction(action) {
        switch (action) {
        case "Install": return qsTr("Install")
        case "Update": return qsTranslate("FlathubPage", "Update")
        case "Activate": return qsTranslate("AppHubPage", "Activate")
        case "Remove": return qsTranslate("FlathubPage", "Remove")
        default: return action
        }
    }

    function itemDataWithAction(identifier, actionText, actionIcon, status) {
        if (!control.itemData)
            return control.itemData

        function copyItem(source) {
            const copy = ({})
            for (const key in source)
                copy[key] = source[key]
            return copy
        }

        const normalizedIdentifier = String(identifier || "")
        const updatedData = copyItem(control.itemData)
        let changed = false
        if (String(updatedData.identifier || "") === normalizedIdentifier) {
            updatedData.actionText = actionText
            updatedData.actionIcon = actionIcon
            updatedData.status = status
            changed = true
        }

        const similarApps = control.itemData.similarApps
        if (similarApps && typeof similarApps.length !== "undefined") {
            const updatedSimilarApps = []
            for (let index = 0; index < similarApps.length; ++index) {
                const item = copyItem(similarApps[index])
                if (String(item.identifier || "") === normalizedIdentifier) {
                    item.actionText = actionText
                    item.actionIcon = actionIcon
                    item.status = status
                    changed = true
                }
                updatedSimilarApps.push(item)
            }
            updatedData.similarApps = updatedSimilarApps
        }

        return changed ? updatedData : control.itemData
    }

    function value(name) {
        if (!control.itemData)
            return ""

        const value = control.itemData[name]
        return value === undefined || value === null ? "" : String(value).trim()
    }

    function listValue(name) {
        if (!control.itemData)
            return []

        const value = control.itemData[name]
        if (value === undefined || value === null)
            return []
        if (typeof value === "string")
            return value.trim().length > 0 ? [value.trim()] : []
        if (typeof value.length !== "undefined") {
            const result = []
            for (let index = 0; index < value.length; ++index)
                result.push(String(value[index]).trim())
            return result.filter(entry => entry.length > 0)
        }
        return [String(value).trim()]
    }

    function objectListValue(name) {
        if (!control.itemData)
            return []

        const value = control.itemData[name]
        if (value === undefined || value === null || typeof value.length === "undefined")
            return []

        const result = []
        for (let index = 0; index < value.length; ++index) {
            if (value[index] !== undefined && value[index] !== null)
                result.push(value[index])
        }
        return result
    }

    function releaseDate(timestamp) {
        const seconds = Number(timestamp)
        if (!Number.isFinite(seconds) || seconds <= 0)
            return qsTr("Date unavailable")
        return Qt.formatDate(new Date(seconds * 1000), Qt.DefaultLocaleShortDate)
    }

    function advanceScreenshot(offset) {
        const count = control.itemScreenshots.length
        if (count < 2)
            return

        const index = (control.screenshotIndex + offset + count) % count
        control.ensureScreenshotLoaded(index)
        if (screenshotPreview.opened) {
            control.pendingPreviewScreenshotIndex = index
            previewImageTransition.restart()
        } else {
            control.screenshotIndex = index
        }
    }

    function ensureScreenshotLoaded(index) {
        if (index < 0 || index >= control.itemScreenshots.length
            || control.loadedScreenshotIndexes.indexOf(index) >= 0)
            return

        const loadedIndexes = control.loadedScreenshotIndexes.slice()
        loadedIndexes.push(index)
        control.loadedScreenshotIndexes = loadedIndexes
    }

    onItemScreenshotsChanged: {
        control.screenshotIndex = 0
        control.loadedScreenshotIndexes = control.itemScreenshots.length > 0 ? [0] : []
    }

    function forwardGridWheel(wheel) {
        const usePixelDelta = wheel.angleDelta.x === 0 && wheel.angleDelta.y === 0
        const horizontalDelta = usePixelDelta ? wheel.pixelDelta.x : wheel.angleDelta.x
        const verticalDelta = usePixelDelta ? wheel.pixelDelta.y : wheel.angleDelta.y

        if (Math.abs(verticalDelta) < Math.abs(horizontalDelta)) {
            wheel.accepted = false
            return
        }

        const pageFlickable = control.flickable
        const maximumContentY = Math.max(0, pageFlickable.contentHeight - pageFlickable.height)
        pageFlickable.contentY = Math.max(0, Math.min(maximumContentY, pageFlickable.contentY - verticalDelta))
        wheel.accepted = true
    }

    padding: Maui.Style.contentMargins
    spacing: Maui.Style.space.big

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: headerLayout.implicitHeight + Maui.Style.contentMargins * 2
        radius: Maui.Style.radiusV
        color: Maui.Theme.alternateBackgroundColor

        ColumnLayout {
            id: headerLayout
            anchors.fill: parent
            anchors.margins: Maui.Style.contentMargins
            spacing: Maui.Style.space.medium

            RowLayout {
                Layout.fillWidth: true
                spacing: Maui.Style.space.big

                Maui.IconItem {
                    Layout.preferredWidth: Maui.Style.iconSizes.huge
                    Layout.preferredHeight: Maui.Style.iconSizes.huge
                    iconSizeHint: Maui.Style.iconSizes.huge
                    maskRadius: Maui.Style.radiusV
                    imageSource: control.itemIconUrl
                    iconSource: control.itemIcon
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: Maui.Style.space.small

                    RowLayout {
                        id: titleRow
                        Layout.fillWidth: true
                        spacing: Maui.Style.space.small

                        Label {
                            Layout.minimumWidth: 0
                            text: control.itemName
                            font: Maui.Style.h1Font
                            wrapMode: Text.WordWrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                        }

                        AppFinderChip {
                            id: headerVersionChip
                            Layout.alignment: Qt.AlignVCenter
                            visible: control.itemVersion.length > 0
                            text: control.itemVersion
                        }

                        Item { Layout.fillWidth: true }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: control.itemDeveloper
                        visible: control.itemDeveloper.length > 0
                        color: Maui.Theme.disabledTextColor
                        elide: Text.ElideRight
                    }
                }

                Button {
                    Layout.alignment: Qt.AlignVCenter
                    visible: !control.compactLayout
                             && control.openHandler !== null && control.openVisibleResolver(control.itemData)
                    text: qsTr("Open")
                    palette.buttonText: Maui.Theme.textColor
                    display: Button.TextOnly
                    onClicked: control.openHandler(control.itemIdentifier, control.itemData)
                }

                ToolSeparator {
                    Layout.alignment: Qt.AlignVCenter
                    orientation: Qt.Vertical
                    Layout.preferredHeight: 8
                    visible: !control.compactLayout
                             && control.openHandler !== null && control.openVisibleResolver(control.itemData)
                             && control.actionText.length > 0 && control.actionHandler !== null
                }

                Repeater {
                    model: control.removeHandler ? 2 : 1
                    delegate: Button {
                        required property int index
                        readonly property bool secondary: index === 1
                        Layout.alignment: Qt.AlignVCenter
                        visible: !control.compactLayout
                                 && control.actionText.length > 0 && control.actionHandler !== null
                        text: secondary ? control.removeText : control.actionText
                        display: Button.TextOnly
                        enabled: control.actionEnabled
                        Maui.Controls.status: secondary ? Maui.Controls.Negative : control.actionStatus
                        onClicked: secondary ? control.removeHandler(control.itemData) : control.actionHandler(control.itemIdentifier, control.itemData)
                        contentItem: ActionOperationLabel {
                            text: parent.text
                            textFont: parent.font
                            textColor: parent.enabled ? Maui.Theme.textColor : Maui.Theme.disabledTextColor
                            busy: parent.secondary ? control.removingSeparately : control.itemOperationActive && !control.removingSeparately
                        }
                    }
                }
            }
        }
    }

    GridLayout {
        id: compactActionGrid
        Layout.fillWidth: true
        visible: control.compactLayout
                 && (control.openHandler !== null && control.openVisibleResolver(control.itemData)
                     || control.actionText.length > 0 && control.actionHandler !== null)
        columns: (control.openHandler !== null && control.openVisibleResolver(control.itemData)
                   && control.actionText.length > 0 && control.actionHandler !== null) ? 2 : 1
        columnSpacing: Maui.Style.space.small

        Button {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: (compactActionGrid.width - compactActionGrid.columnSpacing * (compactActionGrid.columns - 1))
                                   / compactActionGrid.columns
            Layout.minimumHeight: Maui.Style.rowHeight
            visible: control.openHandler !== null && control.openVisibleResolver(control.itemData)
            text: qsTr("Open")
            palette.buttonText: Maui.Theme.textColor
            display: Button.TextOnly
            onClicked: control.openHandler(control.itemIdentifier, control.itemData)
        }

        Repeater {
            model: control.removeHandler ? 2 : 1
            delegate: Button {
                required property int index
                readonly property bool secondary: index === 1
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: (compactActionGrid.width - compactActionGrid.columnSpacing * (compactActionGrid.columns - 1))
                                       / compactActionGrid.columns
                Layout.minimumHeight: Maui.Style.rowHeight
                visible: control.actionText.length > 0 && control.actionHandler !== null
                text: secondary ? control.removeText : control.actionText
                display: Button.TextOnly
                enabled: control.actionEnabled
                Maui.Controls.status: secondary ? Maui.Controls.Negative : control.actionStatus
                onClicked: secondary ? control.removeHandler(control.itemData) : control.actionHandler(control.itemIdentifier, control.itemData)
                contentItem: ActionOperationLabel {
                    text: parent.text
                    textFont: parent.font
                    textColor: parent.enabled ? Maui.Theme.textColor : Maui.Theme.disabledTextColor
                    busy: parent.secondary ? control.removingSeparately : control.itemOperationActive && !control.removingSeparately
                }
            }
        }
    }

    GridLayout {
        id: metadataGrid
        Layout.fillWidth: true
        columns: Math.max(1, Math.min(4, Math.floor(width / (Maui.Style.units.gridUnit * 14))))
        columnSpacing: Maui.Style.space.medium
        rowSpacing: Maui.Style.space.medium

        Repeater {
            model: [
                { value: control.itemSize, label: qsTr("Download size"), positive: false },
                { value: control.itemCategory, label: qsTr("Category"), positive: false },
                { value: control.itemLicense, label: qsTr("License"), positive: false },
                { value: control.itemArchitecture, label: qsTr("Architecture"), positive: false },
                { value: control.itemOsTarget, label: qsTr("OS Target"), positive: false },
                { value: control.itemRuntime, label: qsTr("Runtime"), positive: false },
                { value: control.itemIntegration, label: qsTr("Integration"), positive: false }
            ]

            delegate: Rectangle {
                visible: modelData.value.length > 0
                Layout.fillWidth: true
                Layout.minimumWidth: Maui.Style.units.gridUnit * 10
                Layout.preferredWidth: (metadataGrid.width - metadataGrid.columnSpacing * (metadataGrid.columns - 1))
                                       / metadataGrid.columns
                implicitHeight: statColumn.implicitHeight + Maui.Style.space.medium * 2
                radius: Maui.Style.radiusV
                color: Maui.Theme.alternateBackgroundColor

                ColumnLayout {
                    id: statColumn
                    anchors.fill: parent
                    anchors.margins: Maui.Style.space.medium
                    spacing: Maui.Style.space.small

                    AppFinderChip {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.maximumWidth: statColumn.width
                        text: modelData.value
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: modelData.label
                        horizontalAlignment: Text.AlignHCenter
                        color: Maui.Theme.disabledTextColor
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }
    }

    Rectangle {
        id: screenshotsCarousel
        Layout.fillWidth: true
        visible: control.itemScreenshots.length > 0
        implicitHeight: width * 9 / 16
        radius: Maui.Style.radiusV
        color: Maui.Theme.alternateBackgroundColor
        clip: true

        Repeater {
            model: control.itemScreenshots

            delegate: Image {
                required property int index
                required property var modelData
                anchors.fill: parent
                anchors.margins: Maui.Style.contentMargins
                source: control.loadedScreenshotIndexes.indexOf(index) >= 0 ? String(modelData) : ""
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                readonly property bool androidShot: String(modelData).startsWith("image://android/shot/")
                cache: !androidShot
                onStatusChanged: {
                    if (androidShot && status === Image.Ready && sourceSize.width === 1 && sourceSize.height === 1) {
                        const url = modelData
                        Qt.callLater(() => {
                            if (control.itemScreenshots.includes(url))
                                control.itemScreenshots = control.itemScreenshots.filter(shot => shot !== url)
                        })
                    }
                }
                visible: index === control.screenshotIndex

                Maui.Holder {
                    id: screenshotHolder
                    anchors.fill: parent
                    visible: parent.status === Image.Loading
                    title: qsTr("Loading images…")
                    body: qsTr("Fetching application screenshots…")
                    content: Maui.ProgressIndicator {
                        id: screenshotProgress
                        width: screenshotHolder.width * 0.7

                        Binding {
                            target: screenshotProgress.background
                            property: "radius"
                            value: Maui.Style.radiusV
                        }
                    }
                }
            }
        }

        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: screenshotPreview.open()
        }

        ToolButton {
            anchors.left: parent.left
            anchors.leftMargin: Maui.Style.contentMargins
            anchors.verticalCenter: parent.verticalCenter
            visible: control.itemScreenshots.length > 1
            z: 1
            text: qsTr("Previous screenshot")
            display: AbstractButton.IconOnly
            icon.name: "go-previous"
            ToolTip.visible: hovered
            ToolTip.text: text
            onClicked: control.advanceScreenshot(-1)
        }

        ToolButton {
            anchors.right: parent.right
            anchors.rightMargin: Maui.Style.contentMargins
            anchors.verticalCenter: parent.verticalCenter
            visible: control.itemScreenshots.length > 1
            z: 1
            text: qsTr("Next screenshot")
            display: AbstractButton.IconOnly
            icon.name: "go-next"
            ToolTip.visible: hovered
            ToolTip.text: text
            onClicked: control.advanceScreenshot(1)
        }

        PageIndicator {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Maui.Style.contentMargins
            visible: count > 1
            z: 1
            count: control.itemScreenshots.length
            currentIndex: control.screenshotIndex
            padding: Maui.Style.space.small

            background: Rectangle {
                radius: height / 2
                color: Qt.rgba(Maui.Theme.backgroundColor.r,
                               Maui.Theme.backgroundColor.g,
                               Maui.Theme.backgroundColor.b,
                               0.8)
            }

            delegate: Rectangle {
                required property int index
                implicitWidth: Maui.Style.iconSizes.small / 2
                implicitHeight: implicitWidth
                radius: width / 2
                color: index === control.screenshotIndex
                       ? Maui.Theme.highlightColor
                       : Qt.rgba(Maui.Theme.highlightColor.r,
                                 Maui.Theme.highlightColor.g,
                                 Maui.Theme.highlightColor.b,
                                 0.35)
                border.width: 1
                border.color: Maui.Theme.highlightColor
            }
        }

        Timer {
            interval: 7000
            repeat: true
            running: screenshotsCarousel.visible
                     && control.itemScreenshots.length > 1
                     && !screenshotPreview.opened
            onTriggered: control.advanceScreenshot(1)
        }
    }

    Maui.PopupPage {
        id: screenshotPreview
        title: control.itemName
        filling: true
        persistent: true
        page.headerMargins: Maui.Style.defaultPadding
        page.floatingHeader: true

        enter: Transition {
            NumberAnimation {
                property: "opacity"
                from: 0
                to: 1
                duration: Maui.Style.units.longDuration
                easing.type: Easing.OutCubic
            }
        }

        exit: Transition {
            NumberAnimation {
                property: "opacity"
                from: 1
                to: 0
                duration: Maui.Style.units.longDuration
                easing.type: Easing.InCubic
            }
        }

        stack: Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Maui.ImageViewer {
                id: previewImageViewer
                anchors.fill: parent
                anchors.margins: Maui.Style.contentMargins
                source: control.itemScreenshots.length > 0 ? control.itemScreenshots[control.screenshotIndex] : ""
                fillMode: Image.PreserveAspectFit
                asynchronous: true
                cache: true
            }

            SequentialAnimation {
                id: previewImageTransition

                NumberAnimation {
                    target: previewImageViewer
                    property: "opacity"
                    to: 0
                    duration: Maui.Style.units.shortDuration
                    easing.type: Easing.InOutQuad
                }

                ScriptAction {
                    script: {
                        if (control.pendingPreviewScreenshotIndex >= 0) {
                            control.screenshotIndex = control.pendingPreviewScreenshotIndex
                            control.pendingPreviewScreenshotIndex = -1
                        }
                    }
                }

                NumberAnimation {
                    target: previewImageViewer
                    property: "opacity"
                    to: 1
                    duration: Maui.Style.units.shortDuration
                    easing.type: Easing.InOutQuad
                }
            }

            ToolButton {
                anchors.left: parent.left
                anchors.leftMargin: Maui.Style.contentMargins
                anchors.verticalCenter: parent.verticalCenter
                visible: control.itemScreenshots.length > 1
                z: 1
                text: qsTr("Previous screenshot")
                display: AbstractButton.IconOnly
                icon.name: "go-previous"
                ToolTip.visible: hovered
                ToolTip.text: text
                onClicked: control.advanceScreenshot(-1)
            }

            ToolButton {
                anchors.right: parent.right
                anchors.rightMargin: Maui.Style.contentMargins
                anchors.verticalCenter: parent.verticalCenter
                visible: control.itemScreenshots.length > 1
                z: 1
                text: qsTr("Next screenshot")
                display: AbstractButton.IconOnly
                icon.name: "go-next"
                ToolTip.visible: hovered
                ToolTip.text: text
                onClicked: control.advanceScreenshot(1)
            }

            PageIndicator {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: Maui.Style.contentMargins
                visible: count > 1
                z: 1
                count: control.itemScreenshots.length
                currentIndex: control.screenshotIndex
                padding: Maui.Style.space.small

                background: Rectangle {
                    radius: height / 2
                    color: Qt.rgba(Maui.Theme.backgroundColor.r,
                                   Maui.Theme.backgroundColor.g,
                                   Maui.Theme.backgroundColor.b,
                                   0.8)
                }

                delegate: Rectangle {
                    required property int index
                    implicitWidth: Maui.Style.iconSizes.small / 2
                    implicitHeight: implicitWidth
                    radius: width / 2
                    color: index === control.screenshotIndex
                           ? Maui.Theme.highlightColor
                           : Qt.rgba(Maui.Theme.highlightColor.r,
                                     Maui.Theme.highlightColor.g,
                                     Maui.Theme.highlightColor.b,
                                     0.35)
                    border.width: 1
                    border.color: Maui.Theme.highlightColor
                }
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        implicitHeight: aboutColumn.implicitHeight + Maui.Style.contentMargins * 2
        radius: Maui.Style.radiusV
        color: Maui.Theme.alternateBackgroundColor

        ColumnLayout {
            id: aboutColumn
            anchors.fill: parent
            anchors.margins: Maui.Style.contentMargins
            spacing: Maui.Style.space.medium

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: control.itemSummary.length > 0 ? control.itemSummary : qsTr("Description")
                label1.wrapMode: Text.WrapAnywhere
                text2: control.sourceTitle
                label2.wrapMode: Text.Wrap
            }

            Label {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.leftMargin: Maui.Style.contentMargins
                Layout.rightMargin: Maui.Style.contentMargins
                text: control.itemDescription
                wrapMode: control.itemRuntime === "Waydroid" ? Text.Wrap : Text.WrapAnywhere
                textFormat: control.descriptionIsMarkdown ? Text.MarkdownText : Text.RichText
                color: Maui.Theme.textColor
            }

        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: control.itemRuntime === "Waydroid"
        spacing: Maui.Style.space.big

        Maui.SectionHeader {
            Layout.fillWidth: true
            text1: qsTr("Android permissions and notices")
            text2: control.itemIdentifier
        }

        GridLayout {
            Layout.fillWidth: true
            columns: Math.max(1, Math.min(2, Math.floor(control.availableWidth / (Maui.Style.units.gridUnit * 24))))
            columnSpacing: Maui.Style.space.medium
            rowSpacing: Maui.Style.space.medium

            Repeater {
                function permissionCard(name, notice) {
                    const key = name.split(".").pop()
                    const standard = name.startsWith("android.permission.")
                    const internal = key === "DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION"
                    switch (notice || standard || internal ? key : "") {
                    case "RECEIVE_SMS":
                        return { icon: "email", title: qsTr("Incoming SMS"), detail: qsTr("Receive text messages.") }
                    case "READ_SMS":
                        return { icon: "email", title: qsTr("SMS access"), detail: qsTr("Read text messages.") }
                    case "SEND_SMS":
                        return { icon: "send-email", title: qsTr("Outgoing SMS"), detail: qsTr("Send text messages.") }
                    case "CHANGE_WIFI_STATE":
                        return { icon: "network-wireless", title: qsTr("Wi-Fi settings"), detail: qsTr("Change Wi-Fi connectivity.") }
                    case "ACCESS_NOTIFICATION_POLICY":
                        return { icon: "notifications-disabled", title: qsTr("Do Not Disturb"), detail: qsTr("Access Do Not Disturb settings.") }
                    case "WRITE_SECURE_SETTINGS":
                        return { icon: "lock", title: qsTr("Protected settings"), detail: qsTr("Change protected Android settings.") }
                    case "WRITE_SETTINGS":
                        return { icon: "configure", title: qsTr("System settings"), detail: qsTr("Change Android system settings.") }
                    case "POST_NOTIFICATIONS":
                        return { icon: "notifications", title: qsTr("Notifications"), detail: qsTr("Show notifications.") }
                    case "READ_CALENDAR":
                        return { icon: "view-calendar", title: qsTr("Calendar access"), detail: qsTr("Read calendar events.") }
                    case "WRITE_CALENDAR":
                        return { icon: "view-calendar", title: qsTr("Calendar editing"), detail: qsTr("Add or change events.") }
                    case "DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION":
                        return { icon: "lock", title: qsTr("Private broadcasts"), detail: qsTr("Receive messages within the app.") }
                    case "INTERNET":
                        return { icon: "applications-internet", title: qsTr("Internet access"), detail: qsTr("Connect to the internet.") }
                    case "ACCESS_NETWORK_STATE":
                        return { icon: "network-connect", title: qsTr("Network status"), detail: qsTr("Check the network connection.") }
                    case "ACCESS_WIFI_STATE":
                        return { icon: "network-wireless", title: qsTr("Wi-Fi status"), detail: qsTr("View Wi-Fi connection details.") }
                    case "FOREGROUND_SERVICE":
                        return { icon: "system-run", title: qsTr("Foreground services"), detail: qsTr("Run tasks with a visible notification.") }
                    case "RECEIVE_BOOT_COMPLETED":
                        return { icon: "system-run", title: qsTr("Startup"), detail: qsTr("Receive a signal when Android starts.") }
                    case "WAKE_LOCK":
                        return { icon: "battery-full", title: qsTr("Keep awake"), detail: qsTr("Prevent the device from sleeping.") }
                    case "READ_EXTERNAL_STORAGE":
                        return { icon: "folder", title: qsTr("Shared storage"), detail: qsTr("Read shared files.") }
                    case "WRITE_EXTERNAL_STORAGE":
                        return { icon: "document-edit", title: qsTr("File editing"), detail: qsTr("Save or change shared files.") }
                    case "MANAGE_EXTERNAL_STORAGE":
                        return { icon: "drive-harddisk", title: qsTr("All files"), detail: qsTr("Manage files in shared storage.") }
                    case "VIBRATE":
                        return { icon: "phone", title: qsTr("Vibration"), detail: qsTr("Control device vibration.") }
                    case "CAMERA":
                        return { icon: "camera-web", title: qsTr("Camera"), detail: qsTr("Take photos and record video.") }
                    case "RECORD_AUDIO":
                        return { icon: "audio-input-microphone", title: qsTr("Microphone"), detail: qsTr("Record audio.") }
                    case "ACCESS_FINE_LOCATION":
                        return { icon: "gps", title: qsTr("Precise location"), detail: qsTr("Determine your precise position.") }
                    case "ACCESS_COARSE_LOCATION":
                        return { icon: "gps", title: qsTr("Approximate location"), detail: qsTr("Estimate your location.") }
                    case "ACCESS_BACKGROUND_LOCATION":
                        return { icon: "gps", title: qsTr("Background location"), detail: qsTr("Access location while the app is closed.") }
                    case "USE_BIOMETRIC":
                    case "USE_FINGERPRINT":
                        return { icon: "lock", title: qsTr("Biometric authentication"), detail: qsTr("Verify your identity using biometrics.") }
                    case "SCHEDULE_EXACT_ALARM":
                    case "USE_EXACT_ALARM":
                        return { icon: "alarm", title: qsTr("Exact alarms"), detail: qsTr("Schedule alarms at precise times.") }
                    case "QUERY_ALL_PACKAGES":
                        return { icon: "applications-system", title: qsTr("Installed apps"), detail: qsTr("List installed Android apps.") }
                    case "SYSTEM_ALERT_WINDOW":
                        return { icon: "video-display", title: qsTr("Screen overlays"), detail: qsTr("Display content over other apps.") }
                    case "READ_CONTACTS":
                        return { icon: "view-contacts", title: qsTr("Contacts"), detail: qsTr("Read your contacts.") }
                    case "WRITE_CONTACTS":
                        return { icon: "view-contacts", title: qsTr("Contact editing"), detail: qsTr("Add or change contacts.") }
                    case "BLUETOOTH":
                    case "BLUETOOTH_CONNECT":
                        return { icon: "bluetooth-active", title: qsTr("Bluetooth"), detail: qsTr("Connect to paired devices.") }
                    case "BLUETOOTH_SCAN":
                        return { icon: "bluetooth-active", title: qsTr("Bluetooth scanning"), detail: qsTr("Find nearby Bluetooth devices.") }
                    case "REQUEST_IGNORE_BATTERY_OPTIMIZATIONS":
                        return { icon: "battery-full", title: qsTr("Battery optimization"), detail: qsTr("Request an exemption from power saving.") }
                    case "REQUEST_INSTALL_PACKAGES":
                        return { icon: "applications-system", title: qsTr("App installation"), detail: qsTr("Request installation of other apps.") }
                    case "REQUEST_DELETE_PACKAGES":
                        return { icon: "applications-system", title: qsTr("App removal"), detail: qsTr("Request removal of other apps.") }
                    case "READ_PHONE_STATE":
                        return { icon: "phone", title: qsTr("Phone status"), detail: qsTr("Read call and mobile network status.") }
                    case "MODIFY_AUDIO_SETTINGS":
                        return { icon: "audio-volume-high", title: qsTr("Audio settings"), detail: qsTr("Change system audio settings.") }
                    case "READ_MEDIA_IMAGES":
                        return { icon: "folder-images", title: qsTr("Photos"), detail: qsTr("Read shared images.") }
                    case "READ_MEDIA_AUDIO":
                        return { icon: "audio-volume-high", title: qsTr("Audio files"), detail: qsTr("Read shared audio files.") }
                    case "READ_MEDIA_VIDEO":
                        return { icon: "media-playback-start", title: qsTr("Videos"), detail: qsTr("Read shared videos.") }
                    case "FOREGROUND_SERVICE_DATA_SYNC":
                        return { icon: "view-refresh", title: qsTr("Data sync"), detail: qsTr("Sync data with a visible notification.") }
                    case "FOREGROUND_SERVICE_MEDIA_PLAYBACK":
                        return { icon: "media-playback-start", title: qsTr("Media playback"), detail: qsTr("Keep playing audio or video.") }
                    case "Tracking":
                        return { icon: "dialog-warning", title: qsTr("Tracking"), detail: qsTr("May track your activity.") }
                    case "Ads":
                        return { icon: "dialog-warning", title: qsTr("Advertising"), detail: qsTr("May display ads.") }
                    case "NonFreeNet":
                        return { icon: "dialog-warning", title: qsTr("Proprietary services"), detail: qsTr("Uses non-free network services.") }
                    case "NonFreeDep":
                        return { icon: "dialog-warning", title: qsTr("Proprietary dependencies"), detail: qsTr("Requires non-free software.") }
                    }
                    return {
                        icon: notice ? "dialog-warning" : "lock",
                        title: notice ? qsTr("Repository notice") : qsTr("Additional permission"),
                        detail: notice ? qsTr("Flagged by the repository.") : qsTr("Requested by this app."),
                        identifier: name
                    }
                }

                model: {
                    if (control.itemRuntime !== "Waydroid") return []
                    const cards = control.listValue("permissions").map(name => permissionCard(name, false))
                    if (!cards.length)
                        cards.push({ icon: "lock", title: qsTr("Permissions"), detail: qsTr("No permissions listed by the repository.") })
                    for (const warning of control.listValue("warnings"))
                        cards.push(permissionCard(warning, true))
                    return cards
                }

                delegate: Maui.FlexSectionItem {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: Maui.Style.units.gridUnit * 24
                    flat: false
                    iconSource: modelData.icon
                    iconSizeHint: Maui.Style.iconSizes.small
                    ToolTip.text: modelData.identifier || ""
                    ToolTip.visible: hovered && ToolTip.text.length > 0
                    label1.text: modelData.title
                    label1.textFormat: Text.PlainText
                    label1.font.weight: Font.DemiBold
                    label1.elide: Text.ElideRight
                    label2.text: modelData.detail
                    label2.textFormat: Text.PlainText
                    label2.color: Maui.Theme.disabledTextColor
                    label2.wrapMode: Text.Wrap
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: control.itemReleases.length > 0
        spacing: Maui.Style.space.big

        Maui.SectionHeader {
            Layout.fillWidth: true
            text1: qsTr("Release Notes")
            text2: qsTr("Version history")
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: Maui.Style.space.small

            Repeater {
                model: control.releasesExpanded ? control.itemReleases : control.itemReleases.slice(0, 1)

                delegate: Maui.FlexSectionItem {
                    Layout.fillWidth: true
                    padding: Maui.Style.contentMargins * 2
                    flat: false
                    label1.text: modelData.version || qsTr("Release")
                    label1.font.weight: Font.DemiBold
                    label1.elide: Text.ElideRight
                    label2.text: control.releaseDate(modelData.timestamp)
                    label2.color: Maui.Theme.disabledTextColor
                    label2.elide: Text.ElideRight

                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        visible: modelData.description && String(modelData.description).length > 0
                        text: modelData.description || ""
                        textFormat: Text.RichText
                        wrapMode: Text.WrapAnywhere
                    }
                }
            }

            Button {
                Layout.fillWidth: true
                visible: control.itemReleases.length > 1
                text: control.releasesExpanded ? qsTr("Hide Version History") : qsTr("Version History")
                display: Button.TextOnly
                onClicked: control.releasesExpanded = !control.releasesExpanded
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: control.itemLinks.length > 0
        spacing: Maui.Style.space.big

        Maui.SectionHeader {
            Layout.fillWidth: true
            text1: qsTr("Links")
            text2: qsTr("External resources.")
        }

        GridLayout {
            id: linksGrid
            Layout.fillWidth: true
            columns: Math.max(1, Math.min(2, Math.floor(control.availableWidth / (Maui.Style.units.gridUnit * 24))))
            columnSpacing: Maui.Style.space.medium
            rowSpacing: Maui.Style.space.medium

            Repeater {
                model: control.itemLinks

                delegate: Maui.FlexSectionItem {
                    Layout.fillWidth: true
                    Layout.minimumWidth: Maui.Style.units.gridUnit * 16
                    Layout.preferredWidth: (linksGrid.width - linksGrid.columnSpacing * (linksGrid.columns - 1)) / linksGrid.columns
                    flat: false
                    iconSource: modelData.icon
                    iconSizeHint: Maui.Style.iconSizes.small
                    label1.text: modelData.title
                    label1.font.weight: Font.DemiBold
                    label1.elide: Text.ElideRight
                    label2.text: modelData.url
                    label2.color: Maui.Theme.disabledTextColor
                    label2.elide: Text.ElideRight
                    onClicked: Qt.openUrlExternally(modelData.url)
                }
            }
        }
    }

    ColumnLayout {
        id: similarAppsSection
        Layout.fillWidth: true
        visible: control.itemSimilarApps.length > 0
        spacing: Maui.Style.space.big

        Maui.SectionHeader {
            Layout.fillWidth: true
            text1: qsTr("Similar Apps")
            text2: qsTr("You may also like.")
        }

        Maui.GridBrowser {
            id: similarAppsGrid
            readonly property real availableLayoutWidth: control.availableWidth
            readonly property real targetItemSize: Maui.Style.units.gridUnit * 18
            readonly property real minimumItemSize: Maui.Style.units.gridUnit * 14
            readonly property real maximumItemSize: Maui.Style.units.gridUnit * 24
            readonly property int fittedColumns: Math.max(1, Math.min(count, Math.floor(availableLayoutWidth / targetItemSize)))
            readonly property real fittedItemSize: Math.max(minimumItemSize,
                                                             Math.min(maximumItemSize,
                                                                      availableLayoutWidth / fittedColumns))

            Layout.fillWidth: false
            Layout.preferredWidth: Math.min(availableLayoutWidth, fittedItemSize * fittedColumns)
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredHeight: contentHeight
            padding: 0
            itemSize: fittedItemSize
            itemHeight: itemSize + Maui.Style.rowHeight
            adaptContent: true
            wheelResizeEnabled: false
            pinchEnabled: false
            verticalScrollBarPolicy: ScrollBar.AlwaysOff
            model: control.itemSimilarApps
            flickable.interactive: false

            delegate: Item {
                id: similarDelegate
                width: GridView.view.cellWidth
                height: GridView.view.cellHeight

                readonly property string itemAccentColor: modelData.accentColor ? String(modelData.accentColor) : ""
                readonly property string itemIconUrl: modelData.iconUrl ? String(modelData.iconUrl) : ""
                readonly property string itemIcon: modelData.icon ? String(modelData.icon) : ""
                readonly property string itemScreenshot: modelData.screenshot ? String(modelData.screenshot) : ""
                readonly property string itemName: modelData.name ? String(modelData.name) : ""
                readonly property string itemSummary: modelData.summary ? String(modelData.summary) : ""
                readonly property string itemIdentifier: modelData.identifier ? String(modelData.identifier) : ""
                readonly property string itemStatus: modelData.status ? String(modelData.status) : ""
                readonly property string primaryActionText: modelData.actionText ? String(modelData.actionText) : qsTr("Install")
                readonly property string displayActionText: control.operationSource.operationAction.startsWith(control.operationPrefix)
                                                            && control.operationPrefix.length > 0
                                                            && control.operationSource.operationIdentifier === itemIdentifier
                                                            ? control.operationSource.operationLabel : control.translatedAction(primaryActionText)
                readonly property color previewBackground: itemAccentColor.length > 0
                                                           ? Maui.ColorUtils.tintWithAlpha(Maui.Theme.alternateBackgroundColor,
                                                                                            itemAccentColor,
                                                                                            0.45)
                                                           : Maui.Theme.backgroundColor
                readonly property bool statusPositive: {
                    const status = itemStatus.toLowerCase()
                    return status === "installed" || status === "active"
                           || status.indexOf("up") >= 0 || status.indexOf("running") >= 0
                }

                Maui.GridBrowserDelegate {
                    id: similarCard
                    width: Math.min(similarAppsGrid.itemWidth, parent.width - Maui.Style.space.small * 2)
                    height: Math.min(similarAppsGrid.itemHeight, parent.height - Maui.Style.space.small * 2)
                    anchors.centerIn: parent
                    flat: false
                    selectedBackgroundColor: Maui.Theme.alternateBackgroundColor
                    selectedForegroundColor: Maui.Theme.textColor
                    isCurrentItem: parent.GridView.isCurrentItem
                    template.labelsVisible: false
                    template.iconComponent: Component {
                        Item {
                            anchors.fill: parent
                            clip: true

                            ColumnLayout {
                                anchors.fill: parent
                                spacing: 0

                                Item {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    Layout.preferredHeight: Math.min(width * 3 / 5, Maui.Style.units.gridUnit * 12)
                                    clip: true

                                    Rectangle {
                                        anchors.fill: parent
                                        color: similarDelegate.previewBackground
                                    }

                                    Image {
                                        id: similarPreviewImage
                                        anchors.fill: parent
                                        source: similarDelegate.itemScreenshot
                                        fillMode: Image.PreserveAspectCrop
                                        verticalAlignment: Image.AlignTop
                                        asynchronous: true
                                        readonly property bool androidShot: similarDelegate.itemScreenshot.startsWith("image://android/shot/")
                                        cache: !androidShot
                                        visible: status === Image.Ready && !(androidShot && sourceSize.width === 1 && sourceSize.height === 1)
                                    }

                                    Maui.IconItem {
                                        anchors.centerIn: parent
                                        width: Maui.Style.iconSizes.huge
                                        height: Maui.Style.iconSizes.huge
                                        iconSizeHint: Maui.Style.iconSizes.huge
                                        imageSource: similarDelegate.itemIconUrl
                                        iconSource: similarDelegate.itemIcon
                                        visible: !similarPreviewImage.visible
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: false
                                    Layout.margins: Maui.Style.space.medium
                                    spacing: Maui.Style.space.big

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: Maui.Style.space.medium

                                        Maui.IconItem {
                                            Layout.preferredWidth: Maui.Style.iconSizes.big
                                            Layout.preferredHeight: Maui.Style.iconSizes.big
                                            iconSizeHint: Maui.Style.iconSizes.big
                                            maskRadius: Maui.Style.radiusV
                                            imageSource: similarDelegate.itemIconUrl
                                            iconSource: similarDelegate.itemIcon
                                        }

                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            spacing: Maui.Style.space.small

                                            Label {
                                                Layout.fillWidth: true
                                                text: similarDelegate.itemName
                                                font: Maui.Style.h2Font
                                                elide: Text.ElideRight
                                                maximumLineCount: 1
                                            }

                                            Label {
                                                Layout.fillWidth: true
                                                text: similarDelegate.itemSummary.length > 0 ? similarDelegate.itemSummary : similarDelegate.itemIdentifier
                                                color: Maui.Theme.disabledTextColor
                                                maximumLineCount: 2
                                                wrapMode: Text.WordWrap
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }

                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: Maui.Style.space.small

                                        AppFinderChip {
                                            visible: similarDelegate.itemStatus.length > 0 && similarDelegate.itemStatus.toLowerCase() !== "available"
                                            text: translatedStatus(similarDelegate.itemStatus)
                                        }

                                        Item { Layout.fillWidth: true }

                                        Button {
                                            Layout.alignment: Qt.AlignVCenter
                                            visible: similarDelegate.primaryActionText.length > 0
                                            enabled: modelData.actionEnabled === undefined || (modelData.actionEnabled && !control.busy)
                                            text: similarDelegate.displayActionText
                                            display: Button.TextOnly
                                            Maui.Controls.status: {
                                                const action = similarDelegate.primaryActionText.toLowerCase()
                                                return action === "install" || action === "build" || action === "activate" ? Maui.Controls.Positive
                                                       : action === "remove" ? Maui.Controls.Negative
                                                                             : Maui.Controls.Normal
                                            }
                                            onClicked: {
                                                if (control.actionHandler)
                                                    control.actionHandler(similarDelegate.itemIdentifier, modelData)
                                            }
                                            contentItem: ActionOperationLabel {
                                                text: parent.text
                        textFont: parent.font
                        textColor: parent.enabled ? Maui.Theme.textColor : Maui.Theme.disabledTextColor
                                                busy: control.operationSource.busy && control.operationSource.operationAction.startsWith(control.operationPrefix) && control.operationPrefix.length > 0 && control.operationSource.operationIdentifier === similarDelegate.itemIdentifier
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    onClicked: control.similarRequested(modelData)
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.NoButton
                propagateComposedEvents: true
                scrollGestureEnabled: true
                z: 100
                onWheel: (wheel) => control.forwardGridWheel(wheel)
            }
        }
    }

}
