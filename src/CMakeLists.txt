set(APPFINDER_SOURCES
    main.cpp
    models/appmodel.cpp
    models/appmodel.h
    helpers/android.cpp
    helpers/android.h
    helpers/androidartwork.cpp
    helpers/androidartwork.h
    controllers/androidbackend.cpp
    controllers/androidbackend.h
    controllers/apphubbackend.cpp
    controllers/apphubbackend.h
    controllers/userbundlestore.cpp
    controllers/userbundlestore.h
)

set(APPFINDER_DISTROBOX_HELPER_SOURCES
    helpers/distroboxhelper.cpp
)

qt_add_executable(${PROJECT_NAME}
    MANUAL_FINALIZATION
    ${APPFINDER_SOURCES}
)

set_target_properties(${PROJECT_NAME} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

qt_add_qml_module(${PROJECT_NAME}
    URI org.nitrux.appfinder
    NO_PLUGIN
    NO_IMPORT_SCAN
    RESOURCE_PREFIX /
    VERSION 1.0
    QML_FILES
        main.qml
        widgets/ActionBusyIndicator.qml
        widgets/ActionOperationLabel.qml
        widgets/AppFinderActionBar.qml
        widgets/AppFinderChip.qml
        widgets/NavigationSidebar.qml
        widgets/SettingsDialog.qml
        widgets/views/AppDetailsView.qml
        widgets/views/AppHubPage.qml
        widgets/views/DistroboxPage.qml
        widgets/views/FlathubPage.qml
        widgets/views/PersonalBundleBuilder.qml
        widgets/views/SearchResultsView.qml
        widgets/views/SourcePage.qml
)

target_link_libraries(${PROJECT_NAME}
    PRIVATE
        LibArchive::LibArchive
        OpenSSL::Crypto
        PkgConfig::GLIB
        MauiKit4
        KF6::CoreAddons
        KF6::I18n
        KF6::I18nQml
        Qt6::Core
        Qt6::Gui
        Qt6::Network
        Qt6::Qml
        Qt6::Quick
        Qt6::Widgets
        ${APPFINDER_YAML_TARGET}
)

target_compile_definitions(${PROJECT_NAME}
    PRIVATE
        APPFINDER_DISTROBOX_HELPER_PATH="${CMAKE_INSTALL_FULL_LIBEXECDIR}/appfinder-distrobox-helper"
)

install(TARGETS ${PROJECT_NAME} ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

qt_finalize_executable(${PROJECT_NAME})

qt_add_executable(appfinder-distrobox-helper
    MANUAL_FINALIZATION
    ${APPFINDER_DISTROBOX_HELPER_SOURCES}
)
set_target_properties(appfinder-distrobox-helper PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

target_link_libraries(appfinder-distrobox-helper
    PRIVATE
        Qt6::Core
)

install(TARGETS appfinder-distrobox-helper
        RUNTIME DESTINATION ${KDE_INSTALL_LIBEXECDIR})

qt_finalize_executable(appfinder-distrobox-helper)

target_precompile_headers(${PROJECT_NAME} PRIVATE
    <QDebug>
    <QFileInfo>
    <QGuiApplication>
    <QQmlEngine>
    <QQuickWindow>
)

target_precompile_headers(appfinder-distrobox-helper PRIVATE
    <QDebug>
    <QFileInfo>
    <QObject>
    <QString>
)
