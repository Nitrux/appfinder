import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.mauikit.controls as Maui

Maui.SettingsDialog {
    id: control

    property var appSettings

    Maui.Controls.title: qsTr("Settings")

    Maui.SectionGroup {
        title: qsTr("General")

        Maui.FlexSectionItem {
            label1.text: qsTr("Refresh NX AppHub and personal bundles on startup")
            label2.text: qsTr("Reload the NX AppHub catalog and personal bundle list when AppFinder opens.")
            label2.wrapMode: Text.WordWrap

            Switch {
                checkable: true
                checked: control.appSettings && control.appSettings.refreshOnStartup
                onToggled: control.appSettings.refreshOnStartup = checked
            }
        }

        Maui.FlexSectionItem {
            label1.text: qsTr("Show sidebar at startup")
            label2.text: qsTr("Keep the source navigation sidebar open when AppFinder starts.")
            label2.wrapMode: Text.WordWrap

            Switch {
                checkable: true
                checked: control.appSettings && control.appSettings.sidebarVisible
                onToggled: control.appSettings.sidebarVisible = checked
            }
        }
    }

    Maui.SectionGroup {
        title: qsTr("Flathub")

        Maui.FlexSectionItem {
            label1.text: qsTr("Start in Installed view")
            label2.text: qsTr("Open the installed applications list instead of the Explore catalog.")
            label2.wrapMode: Text.WordWrap

            Switch {
                checkable: true
                checked: control.appSettings && control.appSettings.startInInstalledView
                onToggled: control.appSettings.startInInstalledView = checked
            }
        }
    }

    Maui.SectionGroup {
        title: qsTr("Third-Party Catalogs")

        Maui.FlexSectionItem {
            label1.text: qsTr("Enable IzzyOnDroid")
            label2.text: qsTr("Show IzzyOnDroid as a separate Android catalog in the sidebar.")
            label2.wrapMode: Text.WordWrap
            Switch {
                enabled: !androidApps.busy
                checked: control.appSettings && control.appSettings.izzyEnabled
                onToggled: control.appSettings.izzyEnabled = checked
            }
        }

        Maui.ListDelegate {
            Layout.fillWidth: true
            label: qsTr("Other Remotes")
            label2: qsTr("Manage added Flatpak remotes and sidebar visibility.")
            template.content: Maui.Icon {
                source: "go-next"
                implicitWidth: Maui.Style.iconSizes.small
                implicitHeight: implicitWidth
            }
            onClicked: control.addPage(otherSourcesPage)
        }
    }

    Component {
        id: otherSourcesPage

        Maui.SettingsPage {
            title: qsTr("Other Sources")
            Component.onCompleted: appHub.refreshOtherRemotes()

            Maui.SectionGroup {
                Maui.FlexSectionItem {
                    label1.text: qsTr("Show Other Remotes in the sidebar")
                    label2.text: qsTr("Nitrux does not vet or support third-party catalogs or the applications they distribute.")
                    label2.wrapMode: Text.WordWrap

                    Switch {
                        checked: control.appSettings.showOtherRemotes
                        onToggled: control.appSettings.showOtherRemotes = checked
                    }
                }
            }

            Maui.SectionGroup {
                title: qsTr("Added Sources")

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Maui.Style.space.medium

                    Repeater {
                        model: appHub.flatpakRepositories

                        delegate: Maui.ListDelegate {
                            required property var modelData
                            Layout.fillWidth: true
                            template.iconSource: "folder-remote"
                            template.iconSizeHint: Maui.Style.iconSizes.small
                            template.label1.text: modelData.displayName
                            template.label1.wrapMode: Text.Wrap
                            template.label1.textFormat: Text.PlainText
                            template.label2.text: modelData.systemWide ? qsTr("System") : qsTr("User")
                            template.label2.textFormat: Text.PlainText
                            template.label2.wrapMode: Text.Wrap

                            template.content: Button {
                                text: qsTranslate("FlathubPage", "Remove")
                                display: Button.TextOnly
                                enabled: !appHub.busy
                                onClicked: appHub.removeRemote(modelData.name, modelData.systemWide)
                            }
                        }
                    }

                    Label {
                        visible: appHub.flatpakRepositories.length === 0
                        text: qsTr("No other Flatpak remotes have been added.")
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }
    }
}
