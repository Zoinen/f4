set(F4_QT_HOST_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")
set(F4_APP_ICON_ROOT "${F4_QT_HOST_ROOT}/../../internal/gui/assets/icon")

if(WIN32)
  set(F4_WINDOWS_ICON_FILE
    "${F4_APP_ICON_ROOT}/generated/f4.ico")
  if(NOT EXISTS "${F4_WINDOWS_ICON_FILE}")
    message(FATAL_ERROR "The generated Windows application icon is missing: ${F4_WINDOWS_ICON_FILE}")
  endif()
  configure_file(
    "${F4_QT_HOST_ROOT}/packaging/f4-qt-host.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/f4-qt-host.rc"
    @ONLY)
  list(APPEND F4_QT_HOST_SOURCES
    "${F4_QT_HOST_ROOT}/src/WindowsTerminalZoomShortcut.h"
    "${F4_QT_HOST_ROOT}/src/WindowsTerminalZoomShortcut.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/f4-qt-host.rc")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../F4HostQmlFiles.cmake")
set(F4_QT_HOST_QML_FILES)
foreach(qml_file IN LISTS F4_HOST_QML_FILES)
  set(qml_source "${F4_QT_HOST_ROOT}/${qml_file}")
  list(APPEND F4_QT_HOST_QML_FILES "${qml_source}")
  set_source_files_properties("${qml_source}"
    PROPERTIES QT_RESOURCE_ALIAS "${qml_file}")
endforeach()

# ViewerKeys is imported by relative URL. Exporting it as a module script
# as well makes the host's F4QtHost import ambiguous.
set_source_files_properties("${F4_QT_HOST_ROOT}/qml/ViewerKeys.js"
  PROPERTIES QT_QML_SKIP_QMLDIR_ENTRY TRUE)

qt_add_executable(f4-qt-host MANUAL_FINALIZATION ${F4_QT_HOST_SOURCES})

if(WIN32)
  set_property(TARGET f4-qt-host PROPERTY WIN32_EXECUTABLE TRUE)
  if(MSVC)
    # Keep the existing main(argc, argv) entry while suppressing a console
    # window when the Go launcher starts this graphical helper.
    target_link_options(f4-qt-host PRIVATE "/ENTRY:mainCRTStartup")
  endif()
endif()

# Qt's metatype and QML registration rules must be created in the same CMake
# directory as the executable target. Keeping both calls here also retains the
# narrow qmlimportscanner scope used by the static production build.
qt6_add_qml_module(f4-qt-host
  URI F4QtHost
  VERSION 1.0
  RESOURCE_PREFIX /
  SOURCES
    "${F4_QT_HOST_ROOT}/src/VtuiGridItem.h"
    "${F4_QT_HOST_ROOT}/src/VtuiGridItem.cpp"
    "${F4_QT_HOST_ROOT}/src/MarkdownDocument.h"
    "${F4_QT_HOST_ROOT}/src/MarkdownDocument.cpp"
    "${F4_QT_HOST_ROOT}/src/OfficeCanvas.h"
    "${F4_QT_HOST_ROOT}/src/OfficeCanvas.cpp"
    "${F4_QT_HOST_ROOT}/src/SemanticChildrenModel.h"
    "${F4_QT_HOST_ROOT}/src/SemanticOverlayModel.h"
    "${F4_QT_HOST_ROOT}/src/SemanticChildrenModel.cpp"
    "${F4_QT_HOST_ROOT}/src/SemanticOverlayModel.cpp"
    "${F4_QT_HOST_ROOT}/src/ScenePixelAlignment.h"
    "${F4_QT_HOST_ROOT}/src/ScenePixelAlignment.cpp"
    "${F4_QT_HOST_ROOT}/src/WindowScreen.h"
  QML_FILES ${F4_QT_HOST_QML_FILES}
)

qt6_add_resources(f4-qt-host f4_lucide_icons
  PREFIX "/F4QtHost/icons/lucide"
  BASE "${F4_QT_HOST_ROOT}/icons/lucide"
  FILES ${F4_LUCIDE_ICONS}
)
qt6_add_resources(f4-qt-host f4_file_icons
  PREFIX "/F4QtHost/icons/files"
  BASE "${F4_QT_HOST_ROOT}/icons/files"
  FILES ${F4_FILE_ICONS}
)
f4_add_group_icon_resources(f4-qt-host)
qt6_add_resources(f4-qt-host f4_zoin_icons
  PREFIX "/F4QtHost/icons/zoin"
  BASE "${F4_QT_HOST_ROOT}/icons/zoin"
  FILES ${F4_ZOIN_ICONS}
)
qt6_add_resources(f4-qt-host f4_file_group_defaults
  PREFIX "/F4QtHost/icons"
  BASE "${F4_QT_HOST_ROOT}/icons"
  FILES "${F4_QT_HOST_ROOT}/icons/filegroups.default.ini"
)

qt6_add_resources(f4-qt-host f4_gallery_lucide_icons
  PREFIX "/F4QtHost/icons/lucide-gallery"
  BASE "${F4_GALLERY_LUCIDE_DIR}"
  FILES ${F4_GALLERY_LUCIDE_ICONS}
)

qt6_add_resources(f4-qt-host f4_streamline_icons
  PREFIX "/F4QtHost/icons/streamline"
  BASE "${F4_QT_HOST_ROOT}/icons/streamline"
  FILES ${F4_STREAMLINE_ICONS}
)

qt6_add_resources(f4-qt-host f4_app_icon
  PREFIX "/F4QtHost/icons/app"
  BASE "${F4_APP_ICON_ROOT}"
  FILES "${F4_APP_ICON_ROOT}/f4.svg"
)
if(WIN32)
  # Keep the runtime icon identical to the multi-resolution PE resource above.
  # Use a separate BASE so the qrc URL remains /icons/app/f4.ico instead of
  # exposing the generated/ directory in the runtime resource path.
  function(f4_add_windows_app_icon target)
    set(icon_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../../internal/gui/assets/icon/generated")
    qt6_add_resources(${target} ${target}_windows_app_icon
      PREFIX "/F4QtHost/icons/app"
      BASE "${icon_dir}"
      FILES "${icon_dir}/f4.ico"
    )
  endfunction()
  f4_add_windows_app_icon(f4-qt-host)
endif()

target_include_directories(f4-qt-host PRIVATE "${F4_QT_HOST_ROOT}/src")

target_compile_definitions(f4-qt-host PRIVATE
  $<$<BOOL:${USE_QWK}>:__USE_QWK>
  $<$<AND:$<BOOL:${F4_PORTABLE_STATIC}>,$<PLATFORM_ID:Linux>>:F4_PORTABLE_STATIC_LINUX>
)
if(F4_QT_USES_FFMPEG_BACKEND AND NOT F4_QT_STATIC)
  # Dynamic Qt packages select their Multimedia backend from the configured
  # plugin tree at runtime. This flag records that this build requested the
  # FFmpeg backend; QMediaPlayer::isAvailable() still gates runtime support.
  target_compile_definitions(f4-qt-host PRIVATE F4_QT_USE_FFMPEG_PLUGIN=1)
endif()
if(F4_QT_USES_FFMPEG_BACKEND)
  target_compile_definitions(f4-qt-host PRIVATE F4_QT_HAS_MULTIMEDIA_QML=1)
endif()

set_target_properties(f4-qt-host PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
)

if(APPLE)
  target_link_libraries(f4-qt-host PRIVATE
    "-framework UniformTypeIdentifiers"
    "-framework AppKit"
    "-framework Carbon"
    "-framework NetFS"
    "-framework Network"
  )
  # The host binary is also copied into a small application bundle below so
  # LaunchServices can own the application icon. Keep the bare binary working
  # as a compatibility fallback.
  set_target_properties(f4-qt-host PROPERTIES
    INSTALL_RPATH "@loader_path/../lib;@loader_path/../../../../lib"
  )

  set(F4_MACOS_ICON_FILE
    "${F4_QT_HOST_ROOT}/../../assets/icon/AppIcon.icns")
  if(NOT EXISTS "${F4_MACOS_ICON_FILE}")
    message(FATAL_ERROR
      "The prebuilt macOS application icon is missing: ${F4_MACOS_ICON_FILE}")
  endif()
  set(F4_MACOS_INFO_PLIST
    "${CMAKE_BINARY_DIR}/generated/f4-qt-host-Info.plist")
  configure_file("${F4_QT_HOST_ROOT}/packaging/f4-qt-host-Info.plist.in"
    "${F4_MACOS_INFO_PLIST}" @ONLY)

  # A source icon change must relink the host so this post-build packaging
  # step runs again even though the icon is not a C++ source.
  set_property(SOURCE "${F4_QT_HOST_ROOT}/src/main.cpp" APPEND PROPERTY
    OBJECT_DEPENDS "${F4_MACOS_ICON_FILE}")

  set(F4_MACOS_APP_DIR
    "$<TARGET_FILE_DIR:f4-qt-host>/f4-qt-host.app")
  add_custom_command(TARGET f4-qt-host POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory
      "${F4_MACOS_APP_DIR}/Contents/MacOS"
      "${F4_MACOS_APP_DIR}/Contents/Resources"
    COMMAND "${CMAKE_COMMAND}" -E rm -f
      "${F4_MACOS_APP_DIR}/Contents/Resources/AppIcon-Partial.plist"
      "${F4_MACOS_APP_DIR}/Contents/Resources/Assets.car"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${F4_MACOS_ICON_FILE}"
      "${F4_MACOS_APP_DIR}/Contents/Resources/AppIcon.icns"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${F4_MACOS_INFO_PLIST}"
      "${F4_MACOS_APP_DIR}/Contents/Info.plist"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:f4-qt-host>"
      "${F4_MACOS_APP_DIR}/Contents/MacOS/f4-qt-host"
    COMMENT "Building macOS f4-qt-host.app icon bundle"
    VERBATIM
  )
elseif(UNIX)
  set_target_properties(f4-qt-host PROPERTIES
    INSTALL_RPATH "$ORIGIN/../lib"
  )
endif()

# Prefer the in-tree ZoinGallery module over any older copy staged by Conan,
# then fall back to Conan's Qt QML import tree. The order also controls what
# qmlimportscanner embeds into static portable hosts.
set_property(TARGET f4-qt-host APPEND PROPERTY QT_QML_IMPORT_PATH
  "${ZoinGallery_QML_IMPORT_PATH}"
  "${CMAKE_BINARY_DIR}/qml"
)

target_link_libraries(f4-qt-host PRIVATE
  Qt6::Core
  Qt6::Concurrent
  Qt6::Gui
  Qt6::Qml
  Qt6::Quick
  Qt6::QuickPrivate
  Qt6::QuickControls2
  Qt6::Network
  Qt6::Svg
)
if(F4_ENABLE_PDF)
  target_link_libraries(f4-qt-host PRIVATE Qt6::Pdf)
endif()
if(F4_ENABLE_VIDEO_THUMBNAILS)
  target_link_libraries(f4-qt-host PRIVATE Qt6::Multimedia)
endif()
if(WIN32 AND F4_QT_STATIC)
  target_link_libraries(f4-qt-host PRIVATE Rpcrt4 Usp10)
  if(F4_ENABLE_VIDEO_THUMBNAILS AND F4_ENABLE_FFMPEG_BACKEND)
    target_link_libraries(f4-qt-host PRIVATE
      avrt
      Dwmapi
      Dxva2
      ksuser
      mf
      mfplat
      mfreadwrite
      mfuuid
      propsys
      uuid
      windowsapp)
  endif()
endif()
if(USE_QWK)
  target_link_libraries(f4-qt-host PRIVATE QWindowKit::Quick)
endif()

target_link_libraries(f4-qt-host PRIVATE
  ZoinGallery::Core
  ZoinGallery::Qml
)
if(TARGET msgpack-cxx)
  target_link_libraries(f4-qt-host PRIVATE msgpack-cxx)
elseif(TARGET msgpack-cxx::msgpack-cxx)
  target_link_libraries(f4-qt-host PRIVATE msgpack-cxx::msgpack-cxx)
else()
  message(FATAL_ERROR "msgpack-cxx CMake target was not generated by Conan")
endif()

if(F4_QT_STATIC)
  # QtQuick.Controls lists every installed style as an optional import. The
  # generic scanner therefore links all of them into a static executable even
  # though main.cpp selects Basic before loading QML. Register the production
  # module set explicitly: this avoids unused style resources/initializers and
  # keeps the MSVC response file below its practical per-line limit.
  set_property(TARGET f4-qt-host PROPERTY QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
  set(F4_REQUIRED_STATIC_QML_PLUGINS
    Qt6::qmlplugin
    Qt6::modelsplugin
    Qt6::workerscriptplugin
    Qt6::qtquick2plugin
    Qt6::quickwindow
    Qt6::effectsplugin
    Qt6::qquickvectorimageplugin
    Qt6::qquickvectorimagehelpersplugin
    Qt6::qmlshapesplugin
    Qt6::qquicklayoutsplugin
    Qt6::qtquicktemplates2plugin
    Qt6::qtquickcontrols2implplugin
    Qt6::qtquickcontrols2basicstyleimplplugin
    Qt6::qtquickcontrols2basicstyleplugin
    Qt6::qtquickcontrols2plugin
    ZoinGallery::ZoinGalleryQmlplugin
  )
  # Conan Center removes the native Qt *Config.cmake files after packaging
  # and recreates only the components declared by its recipe. Qt's QML plugin
  # libraries are packaged, along with their official Targets.cmake metadata,
  # but are not Conan components. Import those preserved targets explicitly so
  # a static Conan Qt behaves like an ordinary static Qt installation.
  set(_f4_conan_qt_package_folder "")
  # An explicit native Qt installation can override Conan's generated facade.
  # Import plugins from that installation, rather than a stale package folder.
  get_filename_component(_f4_selected_qt_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
  if(EXISTS "${_f4_selected_qt_prefix}/lib/cmake/Qt6Qml/QmlPlugins")
    set(_f4_conan_qt_package_folder "${_f4_selected_qt_prefix}")
  endif()
  foreach(_f4_config RELEASE RELWITHDEBINFO MINSIZEREL DEBUG)
    if(NOT _f4_conan_qt_package_folder
       AND DEFINED qt_PACKAGE_FOLDER_${_f4_config}
       AND EXISTS "${qt_PACKAGE_FOLDER_${_f4_config}}/lib/cmake/Qt6Qml/QmlPlugins")
      set(_f4_conan_qt_package_folder
        "${qt_PACKAGE_FOLDER_${_f4_config}}")
      break()
    endif()
  endforeach()
  if(_f4_conan_qt_package_folder)
    set(_f4_qml_plugin_cmake_dir
      "${_f4_conan_qt_package_folder}/lib/cmake/Qt6Qml/QmlPlugins")

    # QtMultimedia's QML plugin is exported by Qt under the lower-case
    # quickmultimedia target name. Conan also exposes a MultimediaQuick
    # component target, but that component alone does not retain the static
    # QMultimediaQuickModule initializer needed by Q_IMPORT_PLUGIN. Select
    # the preserved plugin export before importing the rest of the QML graph.
    if(F4_ENABLE_VIDEO_THUMBNAILS)
      if(TARGET Qt6::MultimediaQuick)
        list(APPEND F4_REQUIRED_STATIC_QML_PLUGINS Qt6::MultimediaQuick)
      endif()
      if(TARGET Qt6::quickmultimedia)
        list(APPEND F4_REQUIRED_STATIC_QML_PLUGINS Qt6::quickmultimedia)
      elseif(EXISTS
          "${_f4_qml_plugin_cmake_dir}/Qt6quickmultimediaTargets.cmake")
        list(APPEND F4_REQUIRED_STATIC_QML_PLUGINS Qt6::quickmultimedia)
      elseif(TARGET Qt6::MultimediaQuick)
        list(APPEND F4_REQUIRED_STATIC_QML_PLUGINS Qt6::MultimediaQuick)
      endif()
    endif()

    # Qt's native Qt6Targets.cmake normally provides these interface-only
    # implementation-detail targets. Conan's generated Qt6 targets omit them,
    # while the preserved static QML plugin exports still reference them.
    # Recreate the small dependency chain from QtBaseGlobalTargets.cmake before
    # loading any plugin export so its generated dependency checks can pass.
    if(NOT TARGET Qt6::PlatformCommonInternal)
      add_library(Qt6::PlatformCommonInternal INTERFACE IMPORTED GLOBAL)
      set_target_properties(Qt6::PlatformCommonInternal PROPERTIES
        INTERFACE_LINK_LIBRARIES "Qt6::Platform")
    endif()
    foreach(_f4_platform_target IN ITEMS
        PlatformModuleInternal PlatformPluginInternal)
      if(NOT TARGET Qt6::${_f4_platform_target})
        add_library(Qt6::${_f4_platform_target} INTERFACE IMPORTED GLOBAL)
        set_target_properties(Qt6::${_f4_platform_target} PROPERTIES
          INTERFACE_LINK_LIBRARIES "Qt6::PlatformCommonInternal")
      endif()
    endforeach()

    function(_f4_import_conan_qt_qml_backing_module module_name)
      if(TARGET Qt6::${module_name})
        return()
      endif()
      set(_f4_archive_var "_f4_${module_name}_archive")
      find_library(${_f4_archive_var}
        NAMES Qt6${module_name}
        PATHS "${_f4_conan_qt_package_folder}/lib"
        NO_DEFAULT_PATH REQUIRED)
      add_library(Qt6::${module_name} STATIC IMPORTED GLOBAL)
      set_target_properties(Qt6::${module_name} PROPERTIES
        IMPORTED_LOCATION "${${_f4_archive_var}}"
        INTERFACE_LINK_LIBRARIES "${ARGN}")
      unset(${_f4_archive_var} CACHE)
    endfunction()

    _f4_import_conan_qt_qml_backing_module(QmlMeta
      Qt6::Core Qt6::Qml Qt6::QmlModels Qt6::QmlWorkerScript)
    _f4_import_conan_qt_qml_backing_module(QuickControls2Impl
      Qt6::Core Qt6::Gui Qt6::Quick Qt6::Qml Qt6::QuickTemplates2)
    _f4_import_conan_qt_qml_backing_module(QuickControls2BasicStyleImpl
      Qt6::Core Qt6::Gui Qt6::Qml Qt6::QuickControls2Impl Qt6::Quick
      Qt6::QuickTemplates2)
    _f4_import_conan_qt_qml_backing_module(QuickControls2Basic
      Qt6::Core Qt6::Gui Qt6::Qml Qt6::QuickControls2BasicStyleImpl
      Qt6::QuickControls2 Qt6::Quick Qt6::QuickTemplates2)
    _f4_import_conan_qt_qml_backing_module(QuickEffects
      Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
    _f4_import_conan_qt_qml_backing_module(QuickLayouts
      Qt6::Core Qt6::Qml Qt6::Gui Qt6::Quick)
    # Conan's generated Qt facade preserves the VectorImage plugin exports,
    # but may omit the corresponding static module targets.  ZoinGallery and
    # those plugin exports both link these archives, so recreate the two
    # interface targets from the package's installed libraries just as for
    # the other QML backing modules above.
    _f4_import_conan_qt_qml_backing_module(QuickVectorImage
      Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
    _f4_import_conan_qt_qml_backing_module(QuickVectorImageHelpers
      Qt6::Core Qt6::Gui Qt6::Qml Qt6::QuickVectorImage)
    if(F4_ENABLE_VIDEO_THUMBNAILS)
      # Qt Multimedia's static archive depends on this internal QtBase
      # allocator target, which Conan's generated facade omits.
      _f4_import_conan_qt_qml_backing_module(BundledTLSF Qt6::Core)
    endif()
    if(NOT TARGET Qt6::QOffscreenIntegrationPlugin)
      find_library(_f4_qoffscreen_archive
        NAMES qoffscreen
        PATHS "${_f4_conan_qt_package_folder}/plugins/platforms"
        NO_DEFAULT_PATH REQUIRED)
      add_library(Qt6::QOffscreenIntegrationPlugin STATIC IMPORTED GLOBAL)
      set_target_properties(Qt6::QOffscreenIntegrationPlugin PROPERTIES
        IMPORTED_LOCATION "${_f4_qoffscreen_archive}"
        INTERFACE_LINK_LIBRARIES "Qt6::Core;Qt6::Gui")
      unset(_f4_qoffscreen_archive CACHE)
    endif()

    # Static Qt intentionally gives qmlplugin a dependency on modelsplugin and
    # workerscriptplugin, while those plugins in turn depend on the QtQml
    # module represented by qmlplugin. CMake's generated export files support
    # such cross-export cycles when loaded by find_package(): they report a
    # package as not found instead of failing immediately, allowing the other
    # exports to be loaded. Reproduce that include context locally, then rely
    # on the explicit target validation below after every export exists.
    function(_f4_include_conan_qt_qml_plugin_export
        targets_file additional_info_file)
      set(CMAKE_FIND_PACKAGE_NAME F4ConanStaticQmlPluginExport)
      include("${targets_file}")
      if(EXISTS "${additional_info_file}")
        include("${additional_info_file}")
      endif()
    endfunction()

    foreach(plugin_target IN LISTS F4_REQUIRED_STATIC_QML_PLUGINS)
      if(NOT TARGET ${plugin_target} AND plugin_target MATCHES "^Qt6::(.+)$")
        set(_f4_plugin_name "${CMAKE_MATCH_1}")
        set(_f4_plugin_targets_file
          "${_f4_qml_plugin_cmake_dir}/Qt6${_f4_plugin_name}Targets.cmake")
        if(EXISTS "${_f4_plugin_targets_file}")
          set(_f4_plugin_info_file
            "${_f4_qml_plugin_cmake_dir}/Qt6${_f4_plugin_name}AdditionalTargetInfo.cmake")
          _f4_include_conan_qt_qml_plugin_export(
            "${_f4_plugin_targets_file}" "${_f4_plugin_info_file}")
        endif()
      endif()
    endforeach()

    # The preserved Conan plugin exports are loaded through a helper function.
    # Promote their imported targets before returning so sibling test targets
    # can link the same static QML plugin graph as f4-qt-host.
    get_property(_f4_imported_qml_targets DIRECTORY
      PROPERTY IMPORTED_TARGETS)
    foreach(_f4_imported_qml_target IN LISTS _f4_imported_qml_targets)
      if(_f4_imported_qml_target MATCHES "^Qt6::")
        set_property(TARGET ${_f4_imported_qml_target}
          PROPERTY IMPORTED_GLOBAL TRUE)
      endif()
    endforeach()

    # The Basic style plugin export also lists its backing archive as an
    # ordinary transitive link. The executable must retain that archive's QML
    # resources, so the project links the backing target with WHOLE_ARCHIVE
    # below. Remove only the duplicate ordinary form to keep CMake's link
    # feature validation deterministic.
    if(TARGET Qt6::qtquickcontrols2basicstyleplugin)
      get_target_property(_f4_basic_style_links
        Qt6::qtquickcontrols2basicstyleplugin INTERFACE_LINK_LIBRARIES)
      if(_f4_basic_style_links)
        list(REMOVE_ITEM _f4_basic_style_links
          "$<LINK_ONLY:Qt6::QuickControls2Basic>")
        set_target_properties(Qt6::qtquickcontrols2basicstyleplugin PROPERTIES
          INTERFACE_LINK_LIBRARIES "${_f4_basic_style_links}")
      endif()
    endif()

    # The Effects plugin export has the same duplicate ordinary backing-module
    # edge as the Basic style export. Remove it before the whole-archive link
    # below retains the shader resources.
    if(TARGET Qt6::effectsplugin)
      get_target_property(_f4_effects_links
        Qt6::effectsplugin INTERFACE_LINK_LIBRARIES)
      if(_f4_effects_links)
        list(REMOVE_ITEM _f4_effects_links
          "$<LINK_ONLY:Qt6::QuickEffects>")
        set_target_properties(Qt6::effectsplugin PROPERTIES
          INTERFACE_LINK_LIBRARIES "${_f4_effects_links}")
      endif()
    endif()
  endif()
  foreach(plugin_target IN LISTS F4_REQUIRED_STATIC_QML_PLUGINS)
    if(NOT TARGET ${plugin_target})
      message(FATAL_ERROR
        "Required static QML plugin target is missing: ${plugin_target}")
    endif()
  endforeach()
  # Qt 6.11 exports the QML backing libraries together with their generated
  # object-resource targets.  Those resources are pulled by an ordinary link
  # in that graph, while older Conan Qt exports need WHOLE_ARCHIVE to retain
  # them.  Keep the fallback for those older packages without applying a
  # feature to a target whose transitive graph already links it normally.
  set(F4_QT_QUICK_EFFECTS_LINK Qt6::QuickEffects)
  if(NOT TARGET Qt6::QuickEffects_resources_1)
    set(F4_QT_QUICK_EFFECTS_LINK
      "$<LINK_LIBRARY:WHOLE_ARCHIVE,Qt6::QuickEffects>")
  endif()
  set(F4_QT_QUICK_CONTROLS_BASIC_LINK Qt6::QuickControls2Basic)
  if(NOT TARGET Qt6::QuickControls2Basic_resources_1)
    set(F4_QT_QUICK_CONTROLS_BASIC_LINK
      "$<LINK_LIBRARY:WHOLE_ARCHIVE,Qt6::QuickControls2Basic>")
  endif()

  # Qt 6.11 normalized the ICO plugin class/target spelling to QICOPlugin,
  # while older Qt packages export QIcoPlugin. Keep the host graph portable
  # across both package generations; the C++ static import already uses the
  # current plugin class name.
  set(F4_QT_ICO_PLUGIN_TARGET Qt6::QIcoPlugin)
  if(NOT TARGET ${F4_QT_ICO_PLUGIN_TARGET} AND TARGET Qt6::QICOPlugin)
    set(F4_QT_ICO_PLUGIN_TARGET Qt6::QICOPlugin)
  endif()
  set(F4_REQUIRED_STATIC_QT_PLUGINS
    Qt6::QOffscreenIntegrationPlugin
    Qt6::QGifPlugin
    ${F4_QT_ICO_PLUGIN_TARGET}
    Qt6::QSvgPlugin
  )
  # Some Qt 6.11 static packages omit the optional JPEG image plugin while
  # still providing the rest of the imageformat set. Gallery decoding uses
  # ZoinGallery/libjpeg directly, so retain the plugin when the package ships
  # it but do not make the portable host depend on a missing archive.
  if(TARGET Qt6::QJpegPlugin)
    list(APPEND F4_REQUIRED_STATIC_QT_PLUGINS Qt6::QJpegPlugin)
    target_compile_definitions(f4-qt-host PRIVATE F4_QT_HAS_JPEG_PLUGIN=1)
  endif()
  if(WIN32)
    list(APPEND F4_REQUIRED_STATIC_QT_PLUGINS
      Qt6::QWindowsIntegrationPlugin)
  elseif(UNIX AND NOT APPLE)
    list(APPEND F4_REQUIRED_STATIC_QT_PLUGINS
      Qt6::QXcbIntegrationPlugin)
  endif()
  foreach(plugin_target IN LISTS F4_REQUIRED_STATIC_QT_PLUGINS)
    if(NOT TARGET ${plugin_target})
      message(FATAL_ERROR
        "Required static Qt plugin target is missing: ${plugin_target}")
    endif()
  endforeach()
  set(F4_QFFMPEG_PLUGIN_TARGET "")
  set(F4_QFFMPEG_PLUGIN_IMPL_TARGET "")
  # Do not let a path cached by an earlier FFmpeg-enabled configure leak into
  # a later no-video or native-backend configure of the same build directory.
  unset(F4_QFFMPEG_PLUGIN_LIBRARY)
  unset(F4_QFFMPEG_PLUGIN_LIBRARY CACHE)
  set(F4_QT_MEDIA_PLUGIN_TARGET "")
  set(F4_QT_NEEDS_FFMPEG OFF)
  set(F4_FFMPEG_TARGETS)
  if(F4_ENABLE_VIDEO_THUMBNAILS)
    if(F4_ENABLE_FFMPEG_BACKEND)
      # Conan's Qt 6.11 recipe does not currently expose the FFmpeg backend
      # archive as a CMake component, even though qtmultimedia builds it.
      # Locate the archive from the Qt package and link it explicitly; the
      # source-level Q_IMPORT_PLUGIN below then registers it in the static
      # host.
      if(TARGET Qt6::QFFmpegMediaPlugin)
        set(F4_QFFMPEG_PLUGIN_TARGET Qt6::QFFmpegMediaPlugin)
        set(F4_QT_MEDIA_PLUGIN_TARGET Qt6::QFFmpegMediaPlugin)
        set(F4_QT_NEEDS_FFMPEG ON)
        target_compile_definitions(f4-qt-host PRIVATE
          F4_QT_USE_FFMPEG_PLUGIN=1)
      elseif(TARGET Qt6::QWindowsMediaPlugin)
        # The official Conan Qt 6.11 Windows build may expose only the native
        # Media Foundation backend. Keep that fallback usable even when the
        # FFmpeg package is present in the Conan graph.
        set(F4_QT_MEDIA_PLUGIN_TARGET Qt6::QWindowsMediaPlugin)
        target_compile_definitions(f4-qt-host PRIVATE
          F4_QT_USE_WINDOWS_MEDIA_PLUGIN=1)
      else()
        if(NOT TARGET Qt6::MultimediaPrivate)
          add_library(Qt6::MultimediaPrivate INTERFACE IMPORTED GLOBAL)
          set_target_properties(Qt6::MultimediaPrivate PROPERTIES
            INTERFACE_LINK_LIBRARIES
              "Qt6::Multimedia;Qt6::BundledTLSF;Qt6::Core;Qt6::Gui;Qt6::Concurrent;Qt6::Network")
        endif()
        set(_f4_qt_ffmpeg_private_links
          Qt6::MultimediaPrivate
          Qt6::BundledTLSF
          Qt6::Multimedia
          Qt6::Core
          Qt6::Gui
          Qt6::Concurrent
          Qt6::Network)
        if(WIN32)
          list(APPEND _f4_qt_ffmpeg_private_links
            avrt
            ksuser
            propsys
            uuid
            mf
            mfplat
            mfreadwrite
            mfuuid
            Dwmapi
            Dxva2
            windowsapp)
        endif()
        if(NOT TARGET Qt6::FFmpegMediaPluginImplPrivate)
          find_library(_f4_ffmpeg_impl_archive
            # Qt 6.11 installs the archive without the Private suffix even
            # though its CMake component/target is named
            # FFmpegMediaPluginImplPrivate.  The generated component target
            # is not loaded by every platform's Qt package config, so retain
            # the explicit archive fallback for Windows and other static
            # packages that only expose the file.
            NAMES Qt6FFmpegMediaPluginImpl Qt6FFmpegMediaPluginImplPrivate
            PATHS "${_f4_conan_qt_package_folder}/lib"
            NO_DEFAULT_PATH REQUIRED)
          add_library(Qt6::FFmpegMediaPluginImplPrivate STATIC IMPORTED GLOBAL)
          set_target_properties(Qt6::FFmpegMediaPluginImplPrivate PROPERTIES
            IMPORTED_LOCATION "${_f4_ffmpeg_impl_archive}"
            INTERFACE_LINK_LIBRARIES "${_f4_qt_ffmpeg_private_links}")
          unset(_f4_ffmpeg_impl_archive CACHE)
        endif()
        unset(_f4_qt_ffmpeg_private_links)
        set(F4_QFFMPEG_PLUGIN_IMPL_TARGET
          Qt6::FFmpegMediaPluginImplPrivate)
        set(F4_QT_NEEDS_FFMPEG ON)
        find_library(F4_QFFMPEG_PLUGIN_LIBRARY
          NAMES ffmpegmediaplugin
          PATHS
            "${_f4_conan_qt_package_folder}/plugins/multimedia"
            "${qt_PACKAGE_FOLDER_RELWITHDEBINFO}/plugins/multimedia"
            "${qt_PACKAGE_FOLDER_RELEASE}/plugins/multimedia"
            NO_DEFAULT_PATH)
        if(NOT F4_QFFMPEG_PLUGIN_LIBRARY)
          message(FATAL_ERROR
            "Static Qt Multimedia was enabled, but the FFmpeg backend archive "
            "was not found in the Qt package")
        endif()
        set(F4_QT_MEDIA_PLUGIN_TARGET ${F4_QFFMPEG_PLUGIN_LIBRARY})
        target_compile_definitions(f4-qt-host PRIVATE
          F4_QT_USE_FFMPEG_PLUGIN=1)
      endif()
    elseif(TARGET Qt6::QWindowsMediaPlugin)
      # An explicit FFmpeg-off build is supported when Qt supplies the native
      # Windows Media Foundation backend.
      set(F4_QT_MEDIA_PLUGIN_TARGET Qt6::QWindowsMediaPlugin)
      target_compile_definitions(f4-qt-host PRIVATE
        F4_QT_USE_WINDOWS_MEDIA_PLUGIN=1)
    else()
      message(FATAL_ERROR
        "F4_ENABLE_FFMPEG_BACKEND=OFF requires Qt6::QWindowsMediaPlugin "
        "for a static Qt Multimedia host; disable F4_ENABLE_VIDEO_THUMBNAILS "
        "on platforms without a native Qt backend")
    endif()

    if(F4_QT_NEEDS_FFMPEG)
      find_package(ffmpeg CONFIG REQUIRED)
      foreach(ffmpeg_component IN ITEMS avcodec avformat avutil swresample swscale)
        if(TARGET ffmpeg::${ffmpeg_component})
          list(APPEND F4_FFMPEG_TARGETS ffmpeg::${ffmpeg_component})
        elseif(TARGET FFmpeg::${ffmpeg_component})
          list(APPEND F4_FFMPEG_TARGETS FFmpeg::${ffmpeg_component})
        endif()
      endforeach()
      if(NOT F4_FFMPEG_TARGETS)
        message(FATAL_ERROR
          "FFmpeg was found, but no avcodec/avformat component targets were exported")
      endif()
    endif()
  endif()
  target_sources(f4-qt-host PRIVATE
    "${F4_QT_HOST_ROOT}/src/StaticQtPluginImports.cpp"
    "${F4_QT_HOST_ROOT}/src/StaticQmlPluginImports.cpp")
  # The effects shader resources have no ordinary symbol references. Keep
  # them in the single-file host, including transitive plugin references.
  if(NOT TARGET Qt6::QuickEffects_resources_1)
    set_property(TARGET f4-qt-host APPEND PROPERTY LINK_LIBRARY_OVERRIDE
      "WHOLE_ARCHIVE,Qt6::QuickEffects")
  endif()
  if(NOT TARGET Qt6::QuickControls2Basic_resources_1)
    set_property(TARGET f4-qt-host APPEND PROPERTY LINK_LIBRARY_OVERRIDE
      "WHOLE_ARCHIVE,Qt6::QuickControls2Basic")
  endif()
  target_link_libraries(f4-qt-host PRIVATE
    ${F4_REQUIRED_STATIC_QML_PLUGINS}
    ${F4_REQUIRED_STATIC_QT_PLUGINS}
    ${F4_QFFMPEG_PLUGIN_TARGET}
    ${F4_QT_MEDIA_PLUGIN_TARGET}
    # The static FFmpeg plugin references QFFmpegMediaIntegration, which is
    # supplied by Qt6FFmpegMediaPluginImpl.  Put the plugin archive first so
    # GNU ld retains the implementation archive when it is scanned later;
    # the reverse order leaves the constructor undefined on Linux.
    ${F4_QFFMPEG_PLUGIN_IMPL_TARGET}
    ${F4_QFFMPEG_PLUGIN_LIBRARY}
    ${F4_FFMPEG_TARGETS}
    ${F4_QT_QUICK_CONTROLS_BASIC_LINK}
    Qt6::QuickControls2BasicStyleImpl
    Qt6::QuickControls2Impl
    ${F4_QT_QUICK_EFFECTS_LINK}
    Qt6::QuickLayouts)
  if(WIN32 AND F4_QT_USES_FFMPEG_BACKEND)
    target_link_libraries(f4-qt-host PRIVATE Usp10)
  endif()

  # Conan exposes Qt's Linux platform and graphics integrations as separate
  # static archives, but only creates a target for the base XCB plugin. Retain
  # native Wayland/EGL plus XCB's EGL/GLX fallbacks explicitly. The platform
  # archives have cycles through their private Qt modules, so rescan the group
  # until every plugin entry point and implementation symbol is resolved.
  if(UNIX AND NOT APPLE)
    find_library(_f4_qxcb_archive NAMES qxcb
      PATHS "${_f4_conan_qt_package_folder}/plugins/platforms"
      NO_DEFAULT_PATH REQUIRED)
    find_library(_f4_qxcb_egl_archive NAMES qxcb-egl-integration
      PATHS "${_f4_conan_qt_package_folder}/plugins/xcbglintegrations"
      NO_DEFAULT_PATH REQUIRED)
    find_library(_f4_qxcb_glx_archive NAMES qxcb-glx-integration
      PATHS "${_f4_conan_qt_package_folder}/plugins/xcbglintegrations"
      NO_DEFAULT_PATH REQUIRED)
    find_library(_f4_qwayland_archive NAMES qwayland
      PATHS "${_f4_conan_qt_package_folder}/plugins/platforms"
      NO_DEFAULT_PATH REQUIRED)
    find_library(_f4_qwayland_egl_archive NAMES qt-plugin-wayland-egl
      PATHS "${_f4_conan_qt_package_folder}/plugins/wayland-graphics-integration-client"
      NO_DEFAULT_PATH REQUIRED)
    find_library(_f4_qwayland_xdg_shell_archive NAMES xdg-shell
      PATHS "${_f4_conan_qt_package_folder}/plugins/wayland-shell-integration"
      NO_DEFAULT_PATH REQUIRED)
    find_library(_f4_xcb_qpa_archive NAMES Qt6XcbQpa
      PATHS "${_f4_conan_qt_package_folder}/lib"
      NO_DEFAULT_PATH REQUIRED)
    find_library(_f4_wayland_client_archive NAMES Qt6WaylandClient
      PATHS "${_f4_conan_qt_package_folder}/lib"
      NO_DEFAULT_PATH REQUIRED)
    find_library(_f4_gui_archive NAMES Qt6Gui
      PATHS "${_f4_conan_qt_package_folder}/lib"
      NO_DEFAULT_PATH REQUIRED)

    # Mesa's EGL/Vulkan drivers use the process-wide Wayland client ABI. Do
    # not embed Conan's static libwayland into the executable: that would
    # collide with the system copy loaded by the graphics driver and corrupt
    # Wayland protocol marshalling. Resolve shared Wayland libraries
    # explicitly while retaining static Qt and xkbcommon.
    set(_f4_saved_find_library_suffixes "${CMAKE_FIND_LIBRARY_SUFFIXES}")
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".so")
    find_library(_f4_wayland_client_shared NAMES wayland-client REQUIRED)
    find_library(_f4_wayland_cursor_shared NAMES wayland-cursor REQUIRED)
    find_library(_f4_wayland_egl_shared NAMES wayland-egl REQUIRED)
    set(CMAKE_FIND_LIBRARY_SUFFIXES "${_f4_saved_find_library_suffixes}")
    target_link_libraries(f4-qt-host PRIVATE
      "$<LINK_GROUP:RESCAN,${_f4_qxcb_archive},${_f4_qxcb_egl_archive},${_f4_qxcb_glx_archive},${_f4_qwayland_archive},${_f4_qwayland_egl_archive},${_f4_qwayland_xdg_shell_archive},${_f4_xcb_qpa_archive},${_f4_wayland_client_archive},${_f4_gui_archive}>"
      "${_f4_wayland_client_shared}"
      "${_f4_wayland_cursor_shared}"
      "${_f4_wayland_egl_shared}"
      xkbcommon::libxkbcommon)
    unset(_f4_qxcb_archive CACHE)
    unset(_f4_qxcb_egl_archive CACHE)
    unset(_f4_qxcb_glx_archive CACHE)
    unset(_f4_qwayland_archive CACHE)
    unset(_f4_qwayland_egl_archive CACHE)
    unset(_f4_qwayland_xdg_shell_archive CACHE)
    unset(_f4_xcb_qpa_archive CACHE)
    unset(_f4_wayland_client_archive CACHE)
    unset(_f4_gui_archive CACHE)
    unset(_f4_wayland_client_shared CACHE)
    unset(_f4_wayland_cursor_shared CACHE)
    unset(_f4_wayland_egl_shared CACHE)
    unset(_f4_saved_find_library_suffixes)
  endif()

  # The production host never enables QML debugging, so exclude the ordinary
  # debugger/profiler transport plugins supplied by Qt::Qml as well.
  # Qt 6.11's Conan package ships the Network List Manager initializer with
  # the dynamic MSVC CRT, while this portable static host and the rest of the
  # Qt archives use the static CRT. The network-information backend is
  # optional for F4, so leave that default plugin out of the single-file host
  # and avoid mixing CRTs at link time.
  # Multimedia is selected explicitly above. Exclude Qt's automatic import
  # here so a native-only build does not also pull in the FFmpeg plugin (and
  # its FFmpeg archives), while an FFmpeg build does not register the native
  # Windows backend as a second implementation.
  qt6_import_plugins(f4-qt-host
    EXCLUDE_BY_TYPE qmltooling networkinformation tls multimedia)
endif()

qt6_finalize_target(f4-qt-host)
