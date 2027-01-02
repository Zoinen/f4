cmake_minimum_required(VERSION 3.23)

if(POLICY CMP0091)
  cmake_policy(SET CMP0091 NEW)
endif()

set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS deployment target" FORCE)

option(F4_ENABLE_VIDEO_THUMBNAILS
  "Enable video thumbnails through Qt Multimedia" ON)
option(F4_ENABLE_FFMPEG_BACKEND
  "Use the Qt Multimedia FFmpeg backend for video thumbnails"
  ON)
option(F4_ENABLE_PDF "Render PDF pages with Qt PDF" ON)

project(F4QtHost LANGUAGES CXX)

if(APPLE)
  enable_language(OBJCXX)
endif()

option(USE_QWK "Use QWindowKit" ON)
option(F4_PORTABLE_STATIC
  "Build one self-contained Qt host (apart from system ABI libraries)" OFF)
if(NOT F4_ENABLE_VIDEO_THUMBNAILS AND F4_ENABLE_FFMPEG_BACKEND)
  message(STATUS
    "F4_ENABLE_VIDEO_THUMBNAILS=OFF disables the FFmpeg backend as well")
  set(F4_ENABLE_FFMPEG_BACKEND OFF CACHE BOOL
    "Use the Qt Multimedia FFmpeg backend for video thumbnails" FORCE)
endif()
include(CTest)

if(NOT EXISTS "${CMAKE_BINARY_DIR}/conan_toolchain.cmake")
  message(FATAL_ERROR "The file conan_toolchain.cmake does not exist. Run: conan install . --build=missing -s build_type=RelWithDebInfo -s compiler.cppstd=20 --output-folder=build")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

if(MSVC AND WIN32)
  # MSVC can truncate the leading argument of a long LF-only response line.
  # Normalize a temporary copy, retaining all CMake-generated link inputs.
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  if(NOT DEFINED CMAKE_CXX_LINKER_LAUNCHER AND
     DEFINED ENV{CMAKE_CXX_LINKER_LAUNCHER})
    set(CMAKE_CXX_LINKER_LAUNCHER "$ENV{CMAKE_CXX_LINKER_LAUNCHER}")
  endif()
  list(PREPEND CMAKE_CXX_LINKER_LAUNCHER
    "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../ci/msvc_link_response.py")
endif()

# Qt discovers its JPEG dependency from inside a helper function. Conan's
# generated FindJPEG module creates directory-scoped imported targets and
# then guards itself against a second include, so ZoinGallery cannot see
# JPEG::JPEG later in this sibling directory. Load both facades at the root
# first so their targets are visible to the complete build graph. This is
# needed for the macOS shared host too: Qt still exposes the libjpeg-turbo
# aggregate target even though the host itself is not statically linked.
#
# CMake does not search the Conan output directory for modules until one of
# the generated package configs adds it. Put it on the module path before the
# first JPEG lookup; otherwise this call resolves to CMake's host FindJPEG
# module, while Qt's later lookup creates a second, subdirectory-scoped
# JPEG::JPEG target and leaves libjpeg-turbo's interface dangling.
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_BINARY_DIR}")
find_package(JPEG REQUIRED)
find_package(libjpeg-turbo REQUIRED)

set(F4_QT_HOST_COMPONENTS
  Core Concurrent Gui Qml Quick QuickPrivate QuickControls2 Network Svg QuickVectorImage)
if(F4_ENABLE_VIDEO_THUMBNAILS)
  list(APPEND F4_QT_HOST_COMPONENTS Multimedia)
endif()
find_package(Qt6 COMPONENTS ${F4_QT_HOST_COMPONENTS} REQUIRED)
if(F4_ENABLE_PDF AND NOT TARGET Qt6::Pdf)
  find_package(Qt6Pdf ${Qt6_VERSION} EXACT CONFIG REQUIRED)
endif()
# Qt 6.11 exports the ICO image plugin as QICOPlugin (matching its class
# name), while the older Conan facade used QIcoPlugin. Keep one compatibility
# alias for the test and host link helpers below.
if(TARGET Qt6::QICOPlugin AND NOT TARGET Qt6::QIcoPlugin)
  add_library(Qt6::QIcoPlugin ALIAS Qt6::QICOPlugin)
endif()

# Conan's Qt facade can expose the VectorImage QML plugin exports without
# declaring the backing module targets. ZoinGallery links those modules while
# its subdirectory is configured, before the portable-host static-target
# repair in f4-qt-host-target/CMakeLists.txt can run. Recreate the targets
# here for both the classic shared host and the portable static host.
set(F4_QT_PACKAGE_FOLDER "")
# Prefer the Qt prefix selected by find_package(). Conan can leave several
# configurations in its package variables after a cache restore; choosing an
# unrelated configuration there can make the module library lookup silently
# miss a platform's VectorImage archive.
get_filename_component(F4_QT_SELECTED_PREFIX "${Qt6_DIR}/../../.." ABSOLUTE)
if(EXISTS "${F4_QT_SELECTED_PREFIX}/lib/cmake/Qt6Qml/QmlPlugins")
  set(F4_QT_PACKAGE_FOLDER "${F4_QT_SELECTED_PREFIX}")
endif()
foreach(F4_QT_PACKAGE_CONFIG RELEASE RELWITHDEBINFO MINSIZEREL DEBUG)
  if(NOT F4_QT_PACKAGE_FOLDER
     AND DEFINED qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}
     AND EXISTS
       "${qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}}/lib/cmake/Qt6Qml/QmlPlugins")
    set(F4_QT_PACKAGE_FOLDER
      "${qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}}")
    break()
  endif()
endforeach()
if(NOT F4_QT_PACKAGE_FOLDER)
  message(FATAL_ERROR
    "Conan's Qt package folder could not be located for VectorImage targets")
endif()
get_target_property(F4_QT_CORE_TARGET_TYPE Qt6::Core TYPE)
if(F4_PORTABLE_STATIC OR F4_QT_CORE_TARGET_TYPE STREQUAL "STATIC_LIBRARY")
  set(F4_QT_VECTOR_IMAGE_TARGET_TYPE STATIC)
else()
  set(F4_QT_VECTOR_IMAGE_TARGET_TYPE SHARED)
endif()
function(f4_import_qt_library_target target_name library_name)
  set(F4_QT_LIBRARY_TARGET "Qt6::${target_name}")
  set(F4_QT_LIBRARY_EXISTS FALSE)
  if(TARGET ${F4_QT_LIBRARY_TARGET})
    get_target_property(F4_QT_LIBRARY_TYPE
      ${F4_QT_LIBRARY_TARGET} TYPE)
    if(F4_QT_LIBRARY_TYPE STREQUAL "INTERFACE_LIBRARY")
      return()
    endif()
    get_target_property(F4_QT_LIBRARY_LOCATION
      ${F4_QT_LIBRARY_TARGET} IMPORTED_LOCATION)
    get_target_property(F4_QT_LIBRARY_RELEASE_LOCATION
      ${F4_QT_LIBRARY_TARGET} IMPORTED_LOCATION_RELEASE)
    if(F4_QT_LIBRARY_LOCATION OR F4_QT_LIBRARY_RELEASE_LOCATION)
      return()
    endif()
    set(F4_QT_LIBRARY_EXISTS TRUE)
  endif()
  # Use the package files directly rather than find_library(): the Conan Qt
  # archive has versioned macOS symlinks and find_library's cache can retain a
  # result from a different module during the same configure pass.
  file(GLOB F4_QT_LIBRARY_CANDIDATES
    "${F4_QT_PACKAGE_FOLDER}/lib/*Qt6${library_name}*.a"
    "${F4_QT_PACKAGE_FOLDER}/lib/*Qt6${library_name}*.dylib"
    "${F4_QT_PACKAGE_FOLDER}/lib/*Qt6${library_name}*.lib"
    "${F4_QT_PACKAGE_FOLDER}/lib/*Qt6${library_name}*.so*")
  list(SORT F4_QT_LIBRARY_CANDIDATES)
  if(NOT F4_QT_LIBRARY_CANDIDATES)
    message(FATAL_ERROR
      "Qt6::${target_name} library was not found in the Conan package")
  endif()
  list(GET F4_QT_LIBRARY_CANDIDATES 0 F4_QT_LIBRARY_ARCHIVE)
  if(NOT F4_QT_LIBRARY_EXISTS)
    add_library(${F4_QT_LIBRARY_TARGET}
      ${F4_QT_VECTOR_IMAGE_TARGET_TYPE} IMPORTED GLOBAL)
  endif()
  set_target_properties(${F4_QT_LIBRARY_TARGET} PROPERTIES
    IMPORTED_LOCATION "${F4_QT_LIBRARY_ARCHIVE}"
    IMPORTED_LOCATION_RELEASE "${F4_QT_LIBRARY_ARCHIVE}")
  if(WIN32)
    set_target_properties(${F4_QT_LIBRARY_TARGET} PROPERTIES
      IMPORTED_IMPLIB "${F4_QT_LIBRARY_ARCHIVE}"
      IMPORTED_IMPLIB_RELEASE "${F4_QT_LIBRARY_ARCHIVE}")
  endif()
  if(ARGN)
    set_target_properties(${F4_QT_LIBRARY_TARGET} PROPERTIES
      INTERFACE_LINK_LIBRARIES "${ARGN}")
  endif()
endfunction()
function(f4_import_qt_private_interface_target target_name module_name)
  if(TARGET Qt6::${target_name})
    return()
  endif()
  add_library(Qt6::${target_name} INTERFACE IMPORTED GLOBAL)
  set_target_properties(Qt6::${target_name} PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES
      "${F4_QT_PACKAGE_FOLDER}/include/Qt${module_name}/${Qt6_VERSION};${F4_QT_PACKAGE_FOLDER}/include/Qt${module_name}/${Qt6_VERSION}/Qt${module_name}"
    INTERFACE_LINK_LIBRARIES "${ARGN}")
endfunction()
f4_import_qt_library_target(QuickShapes QuickShapes
  Qt6::Core Qt6::Qml)
f4_import_qt_library_target(QuickVectorImage QuickVectorImage
  Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
f4_import_qt_library_target(QuickVectorImageHelpers QuickVectorImageHelpers
  Qt6::Core Qt6::Gui Qt6::Qml Qt6::QuickVectorImage)
f4_import_qt_library_target(QuickVectorImageGeneratorPrivate
  QuickVectorImageGenerator
  Qt6::Core Qt6::Gui Qt6::Qml Qt6::QuickVectorImage)
set_target_properties(Qt6::QuickVectorImageGeneratorPrivate PROPERTIES
  INTERFACE_INCLUDE_DIRECTORIES
    "${F4_QT_PACKAGE_FOLDER}/include/QtQuickVectorImageGenerator/${Qt6_VERSION};${F4_QT_PACKAGE_FOLDER}/include/QtQuickVectorImageGenerator/${Qt6_VERSION}/QtQuickVectorImageGenerator")
f4_import_qt_library_target(QmlMeta QmlMeta
  Qt6::Core Qt6::Qml Qt6::QmlModels Qt6::QmlWorkerScript)
set_target_properties(Qt6::QmlMeta PROPERTIES
  INTERFACE_INCLUDE_DIRECTORIES
    "${F4_QT_PACKAGE_FOLDER}/include/QtQmlMeta;${F4_QT_PACKAGE_FOLDER}/include/QtQmlMeta/${Qt6_VERSION};${F4_QT_PACKAGE_FOLDER}/include/QtQmlMeta/${Qt6_VERSION}/QtQmlMeta")
f4_import_qt_library_target(QuickControls2Impl QuickControls2Impl
  Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickTemplates2)
f4_import_qt_private_interface_target(QuickShapesPrivate QuickShapes
  Qt6::QuickPrivate Qt6::QuickShapes)
f4_import_qt_private_interface_target(QuickControls2ImplPrivate QuickControls2Impl
  Qt6::QuickControls2Impl Qt6::QuickPrivate)
find_package(msgpack-cxx REQUIRED)
if(USE_QWK)
  find_package(QWindowKit REQUIRED)
endif()

if(F4_PORTABLE_STATIC)
  # Qt's Conan facade omits Qt6::OpenGL from Qt6::Quick's static link
  # interface even though libQt6Quick.a contains the painter/FBO backend.
  # Append it transitively so every host and test target that consumes Quick
  # receives libQt6OpenGL in the correct archive order.
  find_package(Qt6 COMPONENTS OpenGL REQUIRED)
  set_property(TARGET Qt6::Quick APPEND PROPERTY
    INTERFACE_LINK_LIBRARIES Qt6::OpenGL)

  if(UNIX AND NOT APPLE)
    # The portable Linux host supports both native Wayland/EGL and the XCB
    # fallback. Conan packages the static Wayland module and its plugin
    # archives, but does not expose the platform plugins as Qt components.
    find_package(Qt6 COMPONENTS WaylandClient REQUIRED)
    find_package(wayland REQUIRED)
    find_package(xkbcommon REQUIRED)

    # Qt Multimedia uses shm_open on the Ubuntu 18.04/glibc-2.27 baseline.
    # The Conan Qt facade does not propagate librt, so static test targets
    # otherwise fail after the production host has already linked.
    set_property(TARGET Qt6::Core APPEND PROPERTY
      INTERFACE_LINK_LIBRARIES rt)
  endif()

  # A native Qt installation exposes Qt6::Core as STATIC_LIBRARY, while the
  # Conan package exposes the same static archives through an INTERFACE_LIBRARY
  # facade. Reject a directly shared target here; the portable CI audits the
  # final executable's imports to prove that no Qt or compiler runtime library
  # escaped into the result.
  get_target_property(F4_QT_CORE_TYPE Qt6::Core TYPE)
  if(NOT F4_QT_CORE_TYPE STREQUAL "STATIC_LIBRARY" AND
     NOT F4_QT_CORE_TYPE STREQUAL "INTERFACE_LIBRARY")
    message(FATAL_ERROR
      "F4_PORTABLE_STATIC requires a static Qt package; Qt6::Core is ${F4_QT_CORE_TYPE}")
  endif()
  if(USE_QWK)
    get_target_property(F4_QWK_QUICK_TYPE QWindowKit::Quick TYPE)
    if(NOT F4_QWK_QUICK_TYPE STREQUAL "STATIC_LIBRARY" AND
       NOT F4_QWK_QUICK_TYPE STREQUAL "INTERFACE_LIBRARY")
      message(FATAL_ERROR
        "F4_PORTABLE_STATIC requires static QWindowKit; QWindowKit::Quick is ${F4_QWK_QUICK_TYPE}")
    endif()
  endif()
endif()

get_target_property(F4_QT_CORE_TARGET_TYPE Qt6::Core TYPE)
set(F4_QT_STATIC OFF)
if(F4_PORTABLE_STATIC OR
   F4_QT_CORE_TARGET_TYPE STREQUAL "STATIC_LIBRARY")
  set(F4_QT_STATIC ON)
endif()

# The embedded playback QML and session controller are only compiled when the
# selected host configuration can actually select FFmpeg. Dynamic Qt modules
# are checked by QMediaPlayer at runtime after QT_MEDIA_BACKEND is forced;
# static packages must contain the FFmpeg backend archive rather than just a
# native Windows Multimedia plugin.
set(F4_QT_USES_FFMPEG_BACKEND OFF)
if(F4_ENABLE_VIDEO_THUMBNAILS AND F4_ENABLE_FFMPEG_BACKEND)
  if(NOT F4_QT_STATIC OR TARGET Qt6::QFFmpegMediaPlugin)
    set(F4_QT_USES_FFMPEG_BACKEND ON)
  elseif(NOT TARGET Qt6::QWindowsMediaPlugin)
    unset(_f4_qt_ffmpeg_media_plugin)
    unset(_f4_qt_ffmpeg_media_plugin CACHE)
    find_library(_f4_qt_ffmpeg_media_plugin
      NAMES ffmpegmediaplugin
      PATHS
        "${qt_PACKAGE_FOLDER_RELEASE}/plugins/multimedia"
        "${qt_PACKAGE_FOLDER_RELWITHDEBINFO}/plugins/multimedia"
      NO_DEFAULT_PATH)
    if(_f4_qt_ffmpeg_media_plugin)
      set(F4_QT_USES_FFMPEG_BACKEND ON)
    endif()
    unset(_f4_qt_ffmpeg_media_plugin CACHE)
  endif()
endif()

set(F4_ZOINGALLERY_SOURCE_DIR
  "${CMAKE_CURRENT_LIST_DIR}/../../third_party/ZoinGallery")
if(NOT EXISTS "${F4_ZOINGALLERY_SOURCE_DIR}/CMakeLists.txt")
  message(FATAL_ERROR
    "ZoinGallery submodule is missing. Run: git submodule update --init --recursive")
endif()

# ZoinGallery is pinned by the f4 Git tree and participates in the same CMake
# graph. Conan supplies its third-party dependencies, not a separately built
# zoingallery package.
set(ZOIN_BUILD_STANDALONE OFF CACHE BOOL
  "Build the standalone ZoinGallery application" FORCE)
set(ZOIN_BUILD_BENCHMARKS OFF CACHE BOOL
  "Build ZoinGallery performance audit tools" FORCE)
set(ZOIN_ENABLE_INSTALL OFF CACHE BOOL
  "Generate ZoinGallery package installation rules" FORCE)
set(ZOIN_ENABLE_PDF ${F4_ENABLE_PDF} CACHE BOOL "Render PDF pages with Qt PDF" FORCE)
set(ZOIN_ENABLE_VIDEO_THUMBNAILS ${F4_ENABLE_VIDEO_THUMBNAILS} CACHE BOOL
  "Enable video thumbnails through Qt Multimedia" FORCE)
set(ZOIN_ENABLE_FFMPEG_BACKEND ${F4_ENABLE_FFMPEG_BACKEND} CACHE BOOL
  "Use the Qt Multimedia FFmpeg backend for video thumbnails" FORCE)
set(ZOIN_ENABLE_VIDEO_PLAYBACK OFF CACHE BOOL
  "Enable embedded video playback when the FFmpeg backend is configured" FORCE)
if(F4_QT_USES_FFMPEG_BACKEND)
  set(ZOIN_ENABLE_VIDEO_PLAYBACK ON CACHE BOOL
    "Enable embedded video playback when the FFmpeg backend is configured" FORCE)
endif()
set(F4_ZOINGALLERY_BINARY_DIR
  "${CMAKE_CURRENT_BINARY_DIR}/ZoinGallery")

if(F4_QT_USES_FFMPEG_BACKEND)
  # ZoinGallery asks for this target while its subdirectory is configured.
  # Conan's Qt package provides the Multimedia archive and private headers,
  # but does not export the native Qt6::MultimediaPrivate facade.
  # Create the compatible interface before add_subdirectory() so Gallery's
  # video-playback target can resolve it during its own configure step.
  if(NOT TARGET Qt6::MultimediaPrivate)
    set(F4_QT_MULTIMEDIA_PACKAGE_ROOT "")
    foreach(F4_QT_PACKAGE_CONFIG RELEASE RELWITHDEBINFO MINSIZEREL DEBUG)
      if(DEFINED qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}
         AND EXISTS
           "${qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}}/include/QtMultimedia")
        set(F4_QT_MULTIMEDIA_PACKAGE_ROOT
          "${qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}}")
        break()
      endif()
    endforeach()
    if(NOT F4_QT_MULTIMEDIA_PACKAGE_ROOT)
      message(FATAL_ERROR
        "Qt Multimedia is enabled, but Conan's Qt package folder could "
        "not be located for its private headers")
    endif()

    set(F4_QT_MULTIMEDIA_PRIVATE_INCLUDE_DIR
      "${F4_QT_MULTIMEDIA_PACKAGE_ROOT}/include/QtMultimedia/${Qt6_VERSION}")
    if(NOT EXISTS
       "${F4_QT_MULTIMEDIA_PRIVATE_INCLUDE_DIR}/QtMultimedia/private")
      message(FATAL_ERROR
        "Qt Multimedia private headers are missing: "
        "${F4_QT_MULTIMEDIA_PRIVATE_INCLUDE_DIR}/QtMultimedia/private")
    endif()
    set(F4_QT_MULTIMEDIA_PRIVATE_LINKS
      Qt6::Multimedia
      Qt6::Core
      Qt6::Gui
      Qt6::Concurrent
      Qt6::Network)
    if(TARGET Qt6::BundledTLSF)
      list(APPEND F4_QT_MULTIMEDIA_PRIVATE_LINKS Qt6::BundledTLSF)
    endif()
    add_library(Qt6::MultimediaPrivate INTERFACE IMPORTED GLOBAL)
    set_target_properties(Qt6::MultimediaPrivate PROPERTIES
      INTERFACE_INCLUDE_DIRECTORIES
        "${F4_QT_MULTIMEDIA_PRIVATE_INCLUDE_DIR}"
      INTERFACE_LINK_LIBRARIES
        "${F4_QT_MULTIMEDIA_PRIVATE_LINKS}")
  endif()

  if(NOT TARGET Qt6::MultimediaQuickPrivate)
    set(F4_QT_MULTIMEDIA_QUICK_PRIVATE_LINKS Qt6::MultimediaPrivate)
    if(TARGET Qt6::QuickPrivate)
      list(APPEND F4_QT_MULTIMEDIA_QUICK_PRIVATE_LINKS Qt6::QuickPrivate)
    endif()
    add_library(Qt6::MultimediaQuickPrivate INTERFACE IMPORTED GLOBAL)
    set_target_properties(Qt6::MultimediaQuickPrivate PROPERTIES
      INTERFACE_LINK_LIBRARIES
        "${F4_QT_MULTIMEDIA_QUICK_PRIVATE_LINKS}")
  endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ZOIN_ENABLE_VIDEO_PLAYBACK)
  option(F4_ALLOW_AUDIOLESS_VIDEO
    "Allow a diagnostic video-only build with Qt lacking Linux audio support" OFF)
  # Test the installed headers, not Conan metadata or the presence of a sound
  # server in CI. Disabled Qt feature macros are -1, not zero.
  function(f4_check_linux_multimedia_features)
    include(CheckCXXSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    set(CMAKE_REQUIRED_LIBRARIES Qt6::MultimediaPrivate)
    if(F4_QT_MULTIMEDIA_PACKAGE_ROOT)
      list(APPEND CMAKE_REQUIRED_INCLUDES
        "${F4_QT_MULTIMEDIA_PACKAGE_ROOT}/include"
        "${F4_QT_MULTIMEDIA_PRIVATE_INCLUDE_DIR}")
    endif()
    unset(F4_QT_HAS_LINUX_AUDIO_AND_FFMPEG CACHE)
    check_cxx_source_compiles("
      #include <QtMultimedia/qtmultimedia-config.h>
      #include <QtMultimedia/private/qtmultimedia-config_p.h>
      #if QT_FEATURE_ffmpeg != 1
      #error Qt has no FFmpeg multimedia backend
      #endif
      #if QT_FEATURE_pulseaudio != 1
      #error Qt has no PulseAudio output backend
      #endif
      int main() { return 0; }
    " F4_QT_HAS_LINUX_AUDIO_AND_FFMPEG)
    cmake_pop_check_state()
  endfunction()
  f4_check_linux_multimedia_features()
  if(NOT F4_QT_HAS_LINUX_AUDIO_AND_FFMPEG)
    if(F4_ALLOW_AUDIOLESS_VIDEO)
      message(WARNING
        "Diagnostic video-only build: Qt lacks FFmpeg or PulseAudio support; "
        "video decoding or audio playback may be unavailable")
    else()
      message(FATAL_ERROR
        "Portable Linux video playback requires a prebuilt Qt package with both "
        "the FFmpeg and PulseAudio features enabled. The selected Qt binary is "
        "missing one or both. Do not compile a source fallback. "
        "F4_ALLOW_AUDIOLESS_VIDEO=ON is only for explicit video-only diagnostics.")
    endif()
  endif()
endif()

if(F4_PORTABLE_STATIC AND UNIX AND NOT APPLE)
  # Conan's static packages currently expose system C++ runtime libraries as
  # literal "stdc++" interface entries. Those entries are emitted as an
  # explicit dynamic -lstdc++ after the compiler driver's
  # -static-libstdc++ selection, defeating the portable host contract. Remove
  # only that metadata entry; the compiler still adds its static C++ runtime
  # because the host's link options request it. Recurse over the submodule
  # directory too, since its find_package calls own part of the dependency
  # graph.
  function(f4_strip_static_cpp_runtime_metadata directory)
    get_property(F4_CONAN_IMPORTED_TARGETS
      DIRECTORY "${directory}" PROPERTY IMPORTED_TARGETS)
    get_property(F4_CONAN_BUILDSYSTEM_TARGETS
      DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND F4_CONAN_IMPORTED_TARGETS ${F4_CONAN_BUILDSYSTEM_TARGETS})
    foreach(F4_CONAN_IMPORTED_TARGET IN LISTS F4_CONAN_IMPORTED_TARGETS)
      if(TARGET ${F4_CONAN_IMPORTED_TARGET})
        get_target_property(F4_CONAN_LINK_LIBRARIES
          ${F4_CONAN_IMPORTED_TARGET} INTERFACE_LINK_LIBRARIES)
        if(F4_CONAN_LINK_LIBRARIES)
          string(REPLACE "stdc++" "" F4_CONAN_LINK_LIBRARIES
            "${F4_CONAN_LINK_LIBRARIES}")
          set_target_properties(${F4_CONAN_IMPORTED_TARGET} PROPERTIES
            INTERFACE_LINK_LIBRARIES "${F4_CONAN_LINK_LIBRARIES}")
        endif()
      endif()
    endforeach()
    get_property(F4_CONAN_SUBDIRECTORIES
      DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(F4_CONAN_SUBDIRECTORY IN LISTS F4_CONAN_SUBDIRECTORIES)
      f4_strip_static_cpp_runtime_metadata("${F4_CONAN_SUBDIRECTORY}")
    endforeach()
  endfunction()

  # The callback is deferred from ZoinGallery's own project directory so its
  # directory-scoped imported Conan targets remain visible to TARGET checks.
  set(F4_PREVIOUS_CMAKE_PROJECT_INCLUDE "${CMAKE_PROJECT_INCLUDE}")
  set(CMAKE_PROJECT_INCLUDE
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/f4-zoin-gallery-portable-hook.cmake")
endif()
add_subdirectory(
  "${F4_ZOINGALLERY_SOURCE_DIR}"
  "${F4_ZOINGALLERY_BINARY_DIR}")
if(F4_PORTABLE_STATIC AND UNIX AND NOT APPLE)
  set(CMAKE_PROJECT_INCLUDE "${F4_PREVIOUS_CMAKE_PROJECT_INCLUDE}")
  unset(F4_PREVIOUS_CMAKE_PROJECT_INCLUDE)
endif()
if(NOT TARGET ZoinGallery::Core OR NOT TARGET ZoinGallery::Qml)
  message(FATAL_ERROR
    "The bundled ZoinGallery submodule must provide Core and Qml targets")
endif()
# ZoinGalleryCore contains VideoPlaybackController when embedded video playback
# is enabled.  Its implementation calls ViewerVideoFrameSource, whose
# moc-generated implementation lives in ZoinGallery::Qml.  The Core-only
# Gallery tests need that companion archive too, because the static archive can
# pull VideoPlaybackController even when the test does not exercise video.
if(ZOIN_ENABLE_VIDEO_PLAYBACK)
  foreach(F4_ZOIN_VIDEO_CORE_TEST_TARGET IN ITEMS
      ViewerDecodeSourceTests
      ZoinGalleryEmbeddedImageProbeTests
      ZoinGallerySelectionTests
      ZoinGalleryViewerCacheTests
      ZoinGalleryThumbnailMemoryCacheTests
      ZoinGalleryPersistentDerivedImageCacheTests
      ZoinGalleryDecodeLifecycleTests
      ZoinGalleryDecodeSizePolicyTests
      ZoinGalleryLayoutEngineTests
      ZoinGalleryGroupIndexTests
      ZoinGalleryQuickSearchIndexTests
      ZoinGalleryThumbnailPlannerTests
      ZoinGalleryIconResolverTests
      ZoinGalleryPanelControllerTests)
    if(TARGET ${F4_ZOIN_VIDEO_CORE_TEST_TARGET})
      target_link_libraries(${F4_ZOIN_VIDEO_CORE_TEST_TARGET} PRIVATE
        ZoinGallery::Qml)
    endif()
  endforeach()
endif()
if(F4_QT_STATIC AND F4_QT_USES_FFMPEG_BACKEND)
  # Qt's Conan package installs the QtMultimedia QML module beside the
  # package's QML tree, but does not expose its qmldir/Video.qml as a static
  # resource target. Embed those files into the library linked by the host
  # and QML tests; StaticQmlPluginImports.cpp references this initializer.
  set(F4_QT_MULTIMEDIA_QML_DIR "")
  foreach(F4_QT_PACKAGE_CONFIG RELEASE RELWITHDEBINFO MINSIZEREL DEBUG)
    if(DEFINED qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}
       AND EXISTS
         "${qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}}/qml/QtMultimedia/qmldir")
      set(F4_QT_MULTIMEDIA_QML_DIR
        "${qt_PACKAGE_FOLDER_${F4_QT_PACKAGE_CONFIG}}/qml/QtMultimedia")
      break()
    endif()
  endforeach()
  if(NOT F4_QT_MULTIMEDIA_QML_DIR)
    # CMakeDeps also places the target package prefix in CMAKE_PREFIX_PATH.
    # Qt6_DIR may instead point at Conan's generated facade directory, so it
    # is not a reliable way to locate package-owned QML files.
    foreach(F4_QT_PREFIX IN LISTS CMAKE_PREFIX_PATH)
      if(EXISTS "${F4_QT_PREFIX}/qml/QtMultimedia/qmldir")
        set(F4_QT_MULTIMEDIA_QML_DIR
          "${F4_QT_PREFIX}/qml/QtMultimedia")
        break()
      endif()
    endforeach()
  endif()
  foreach(F4_QT_MULTIMEDIA_QML_FILE IN ITEMS qmldir Video.qml)
    if(NOT F4_QT_MULTIMEDIA_QML_DIR OR NOT EXISTS
       "${F4_QT_MULTIMEDIA_QML_DIR}/${F4_QT_MULTIMEDIA_QML_FILE}")
      message(FATAL_ERROR
        "Static Qt Multimedia QML file is missing: "
        "${F4_QT_MULTIMEDIA_QML_DIR}/${F4_QT_MULTIMEDIA_QML_FILE}")
    endif()
  endforeach()
  qt6_add_resources(ZoinGalleryQml qmake_QtMultimedia
    PREFIX "/qt/qml/QtMultimedia"
    BASE "${F4_QT_MULTIMEDIA_QML_DIR}"
    FILES
      "${F4_QT_MULTIMEDIA_QML_DIR}/qmldir"
      "${F4_QT_MULTIMEDIA_QML_DIR}/Video.qml"
  )
endif()
set(ZoinGallery_QML_IMPORT_PATH "${F4_ZOINGALLERY_BINARY_DIR}")
if(F4_PORTABLE_STATIC AND UNIX AND NOT APPLE)
  f4_strip_static_cpp_runtime_metadata("${CMAKE_CURRENT_SOURCE_DIR}")
endif()

function(f4_link_static_zoingallery_plugin target)
  if(NOT TARGET ZoinGalleryQmlplugin)
    return()
  endif()
  get_target_property(F4_ZOIN_QML_PLUGIN_TYPE ZoinGalleryQmlplugin TYPE)
  if(F4_ZOIN_QML_PLUGIN_TYPE STREQUAL "STATIC_LIBRARY")
    target_link_libraries(${target} PRIVATE ZoinGalleryQmlplugin)
    if(TARGET ZoinGalleryQmlplugin_init)
      target_link_libraries(${target} PRIVATE ZoinGalleryQmlplugin_init)
    endif()
  endif()
endfunction()

# ZoinGallery's own QML-facing tests are created by add_subdirectory() before
# this point.  A static QML module has no loadable plugin file beside qmldir,
# so each executable must carry both the plugin and its generated Q_IMPORT
# initializer.  Otherwise QQmlEngine rejects the in-tree module and may fall
# through to an unrelated ZoinGallery installation on the import path.
foreach(F4_ZOIN_QML_TEST_TARGET IN ITEMS
    ZoinGallerySessionTests
    ZoinGalleryQmlInteractionTests
    ZoinGalleryReusableViewerPrimitivesTests
    ViewerResampleGpuTests
    ZoinGalleryEntryHoverTests
    ZoinGalleryPanelGestureTests
    ZoinGalleryMasonryLayoutModesTests
    ZoinGalleryStandaloneShellSmokeTests
    ZoinGalleryLayoutInteractionBenchmark)
  if(TARGET ${F4_ZOIN_QML_TEST_TARGET})
    f4_link_static_zoingallery_plugin(${F4_ZOIN_QML_TEST_TARGET})
  endif()
endforeach()

if(COMMAND qt_policy)
  qt_policy(SET QTP0004 NEW)
endif()

set(F4_QT_HOST_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/MarkdownDocument.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/MarkdownDocument.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/MarkdownCode.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/OfficeCanvas.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/OfficeCanvas.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/SemanticChildrenModel.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/SemanticOverlayModel.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/SemanticChildrenModel.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/SemanticOverlayModel.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ScenePixelAlignment.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ScenePixelAlignment.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/WindowScreen.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4ApplicationIcon.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4ApplicationIcon.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/DummyQWK.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtShellController.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtShellController.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtShellControllerFrameApply.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtShellControllerFrameApply.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtShellControllerSceneFrames.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtShellControllerPanelFrames.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtShellControllerFrameTrace.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtShellControllerStateStores.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiProtocol.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiProtocol.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiMessageDecoder.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiMessageDecoder.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiSceneReducer.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiSceneReducer.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiScenePatchReducer.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiSnapshotReducer.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiTransport.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiTransport.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ShellStateStore.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ShellStateStore.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiStateStores.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ExtUiStateStores.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtMediaClient.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtMediaClient.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtMediaClientWire.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/QtMediaClientWire.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4ImageSourceProvider.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4ImageSourceProvider.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4DirectoryPreviewProvider.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4PackageIconProvider.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4PackageIconProvider.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridge.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridge.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeFileFields.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeDragDrop.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeFileMenu.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeSceneSync.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeCatalogAppend.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgePanelState.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeBenchmark.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeCatalog.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgePanelSync.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeIntents.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4QuickViewPreferences.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4PanelPreferences.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeQuickView.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeProtocol.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeRowsResponse.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeGroupPage.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4GalleryBridgeMetadataResponse.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/PanelCatalogModel.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/PanelCatalogModel.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/PanelSessionRegistry.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/PanelSessionRegistry.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/PanelIntentController.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/PanelIntentController.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ViewerCoordinator.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/ViewerCoordinator.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4IconProvider.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4IconProvider.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/WindowGeometryPersistence.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/WindowGeometryPersistence.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4ThemePersistence.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4ThemePersistence.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4TextRenderingPolicy.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4TextRenderingPolicy.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4WorktreeIdentity.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/F4WorktreeIdentity.cpp"
)

if(APPLE)
  if(USE_QWK)
    list(APPEND F4_QT_HOST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/MacSystemButtonLayout.mm")
  endif()
  list(APPEND F4_QT_HOST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/MacVirtualFileDrag.mm"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/MacApplicationMenu.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/MacApplicationMenu.mm"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/MacPlatformServices.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/MacPlatformServices.mm"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/MacScrollDiagnostics.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/MacScrollDiagnostics.mm"
  )
endif()

set(F4_LUCIDE_ICON_NAMES
  archive-restore.svg
  cloud-download.svg
  cloud-sync.svg
  cloud-upload.svg
  file-output.svg
  monitor-cog.svg
  package-check.svg
  package-open.svg
  package-plus.svg
  replace.svg
  save-pen.svg
  info.svg
  archive.svg
  arrow-down.svg
  arrow-left.svg
  arrow-down-a-z.svg
  arrow-down-up.svg
  arrow-down-wide-narrow.svg
  arrow-up.svg
  binary.svg
  book-open.svg
  check.svg
  calendar-plus.svg
  circle-check.svg
  circle-pause.svg
  circle-play.svg
  circle-question-mark.svg
  circle-x.svg
  chevron-down.svg
  chevron-left.svg
  chevron-up.svg
  chevron-right.svg
  slash.svg
  clock-3.svg
  cloud.svg
  columns-2.svg
  columns-3.svg
  copy.svg
  undo-2.svg
  redo-2.svg
  scissors.svg
  clipboard-paste.svg
  text-cursor-input.svg
  database.svg
  eye.svg
  eye-off.svg
  file.svg
  file-clock.svg
  file-code.svg
  file-archive.svg
  file-terminal.svg
  file-cog.svg
  file-lock.svg
  lock-keyhole.svg
  lock-keyhole-open.svg
  file-pen-line.svg
  file-plus.svg
  file-text.svg
  file-type.svg
  flask-conical.svg
  folder.svg
  folder-clock.svg
  folder-input.svg
  folder-kanban.svg
  folder-lock.svg
  folder-plus.svg
  folder-root.svg
  folder-up.svg
  git-fork.svg
  globe.svg
  image.svg
  images.svg
  grid-3x3.svg
  disc.svg
  memory-stick.svg
  folder-symlink.svg
  usb-flash-drive.svg
  blocks.svg
  hard-drive.svg
  house.svg
  keyboard.svg
  layout-dashboard.svg
  languages.svg
  library.svg
  list.svg
  list-checks.svg
  list-restart.svg
  list-tree.svg
  loader-circle.svg
  locate-fixed.svg
  log-out.svg
  arrow-right-from-line.svg
  arrow-left-from-line.svg
  maximize-2.svg
  menu.svg
  monitor.svg
  music.svg
  network.svg
  panels-top-left.svg
  panel-left.svg
  panel-right.svg
  palette.svg
  app-window.svg
  pencil.svg
  plug.svg
  plus.svg
  pause.svg
  play.svg
  play-filled.svg
  refresh-cw.svg
  repeat.svg
  rotate-ccw.svg
  rows-3.svg
  rows-4.svg
  save.svg
  search.svg
  sparkles.svg
  space.svg
  smartphone.svg
  square-terminal.svg
  tablet.svg
  text-wrap.svg
  trash-2.svg
  settings-2.svg
  triangle-alert.svg
  user-round.svg
  users-round.svg
  video.svg
  audio-lines.svg
  captions.svg
  volume-2.svg
  volume-x.svg
  x.svg
  arrow-down-to-line.svg
  arrow-left-right.svg
  arrow-right.svg
  arrow-up-to-line.svg
  bookmark-plus.svg
  calendar-days.svg
  calendar-minus.svg
  chevron-first.svg
  chevron-last.svg
  chevrons-down.svg
  chevrons-up.svg
  clock-arrow-left.svg
  clock.svg
  copy-plus.svg
  corner-down-left.svg
  delete.svg
  eraser.svg
  external-link.svg
  file-diff.svg
  focus.svg
  fold-vertical.svg
  folder-open.svg
  folder-search.svg
  git-branch-plus.svg
  git-branch.svg
  git-merge.svg
  keyboard-off.svg
  link.svg
  list-end.svg
  list-filter.svg
  list-minus.svg
  list-plus.svg
  list-x.svg
  maximize.svg
  minimize.svg
  minus.svg
  notebook-pen.svg
  panel-right-open.svg
  pilcrow.svg
  pin.svg
  repeat-2.svg
  ruler.svg
  settings.svg
  shield-minus.svg
  skip-forward.svg
  square.svg
  star-off.svg
  star.svg
  text-align-start.svg
  toggle-left.svg
  toggle-right.svg
  unfold-vertical.svg
  arrow-left-to-line.svg
  arrow-right-to-line.svg
  calculator.svg
)
set(F4_LUCIDE_ICONS ${F4_LUCIDE_ICON_NAMES})
list(TRANSFORM F4_LUCIDE_ICONS PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/icons/lucide/")

set(F4_STREAMLINE_ICON_NAMES
  android-logo.svg
  apple-logo.svg
  microsoft-windows-logo.svg
)
add_executable(F4PrepareFileIcons EXCLUDE_FROM_ALL tools/PrepareFileIcons.cpp)
target_link_libraries(F4PrepareFileIcons PRIVATE Qt6::Core Qt6::Gui Qt6::Svg)
add_executable(F4PrepareZoinIcons EXCLUDE_FROM_ALL tools/PrepareZoinIcons.cpp)
target_link_libraries(F4PrepareZoinIcons PRIVATE Qt6::Core Qt6::Gui Qt6::Svg)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/icons/files/names.txt" F4_FILE_ICON_NAMES)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/GroupIconResources.cmake")
set(F4_FILE_ICONS "${CMAKE_CURRENT_SOURCE_DIR}/icons/files/names.txt"
  "${F4_LUCIDE_GROUP_ICON_NAMES_FILE}")
file(GLOB F4_ZOIN_ICONS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/icons/zoin/*.svg")
list(APPEND F4_ZOIN_ICONS
  "${CMAKE_CURRENT_SOURCE_DIR}/icons/zoin/manifest.json"
  "${CMAKE_CURRENT_SOURCE_DIR}/icons/zoin/ICON_LICENSES.txt")
foreach(stroke_step RANGE 1 8)
  foreach(icon_name IN LISTS F4_FILE_ICON_NAMES)
    f4_prepared_file_icon_name("${icon_name}" prepared_name)
    list(APPEND F4_FILE_ICONS "${CMAKE_CURRENT_SOURCE_DIR}/icons/files/${stroke_step}/${prepared_name}.svg")
  endforeach()
endforeach()
set(F4_STREAMLINE_ICONS ${F4_STREAMLINE_ICON_NAMES})
list(TRANSFORM F4_STREAMLINE_ICONS PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/icons/streamline/")

# Gallery renders the same icons at a much larger size. Keep a second,
# thinner set from the vendored Lucide SVGs at configure time for static and
# non-host embedders; the Qt host can override its stroke per rendered size.
set(F4_GALLERY_LUCIDE_STROKE_WIDTH "1" CACHE STRING
  "Stroke width used by the large Lucide icons in Gallery")
set(F4_GALLERY_LUCIDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/lucide-gallery")
file(MAKE_DIRECTORY "${F4_GALLERY_LUCIDE_DIR}")
set(F4_GALLERY_LUCIDE_ICONS)
foreach(icon_name IN LISTS F4_LUCIDE_ICON_NAMES)
  set(icon_source "${CMAKE_CURRENT_SOURCE_DIR}/icons/lucide/${icon_name}")
  set(icon_output "${F4_GALLERY_LUCIDE_DIR}/${icon_name}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${icon_source}")
  file(READ "${icon_source}" icon_svg)
  string(REGEX REPLACE "stroke-width=\"[0-9.]+\""
    "stroke-width=\"${F4_GALLERY_LUCIDE_STROKE_WIDTH}\""
    gallery_icon_svg "${icon_svg}")
  if(gallery_icon_svg STREQUAL icon_svg)
    message(FATAL_ERROR "Lucide icon ${icon_name} has no numeric stroke-width")
  endif()
  file(WRITE "${icon_output}" "${gallery_icon_svg}")
  list(APPEND F4_GALLERY_LUCIDE_ICONS "${icon_output}")
endforeach()

# Static imports are explicit, so evaluate the target here to keep MSVC/Ninja
# object paths rooted at the top-level build directory. Shared builds retain a
# clean scanner root so unrelated build/test QML cannot pollute deployment.
if(F4_QT_STATIC)
  include(cmake/f4-qt-host-target/CMakeLists.txt)
else()
  add_subdirectory(cmake/f4-qt-host-target)
endif()

if(F4_PORTABLE_STATIC AND UNIX AND NOT APPLE)
  # The host target can cause Qt's generated package facades to be completed
  # while its transitive link interface is assembled.  Strip once more after
  # that evaluation so a late Conan system-library entry cannot reintroduce a
  # shared libstdc++ dependency after -static-libstdc++.
  f4_strip_static_cpp_runtime_metadata("${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if(F4_QT_STATIC)
  # ZoinGallery's targets live in a subdirectory.  Adding these source files
  # directly to those targets makes CMake encode the absolute checkout path in
  # each MSVC/Ninja object path; the long path is then truncated by link.exe on
  # the Windows amd64 runner.  Compile the small import units once at the
  # top-level and inject their objects into every static test instead.
  add_library(F4StaticQtTestPluginImports OBJECT
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/StaticQtTestPluginImports.cpp")
  add_library(F4StaticQtImagePluginImports OBJECT
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/StaticQtImagePluginImports.cpp")
  add_library(F4StaticQmlPluginImports OBJECT
    "${CMAKE_CURRENT_SOURCE_DIR}/src/StaticQmlPluginImports.cpp")
  set(F4_STATIC_QT_TEST_IMPORT_TARGET F4StaticQtTestPluginImports)
  foreach(F4_STATIC_IMPORT_TARGET IN ITEMS
      F4StaticQtTestPluginImports
      F4StaticQtImagePluginImports
      F4StaticQmlPluginImports)
    target_link_libraries(${F4_STATIC_IMPORT_TARGET} PRIVATE Qt6::Core)
  endforeach()
  if(F4_QT_NEEDS_FFMPEG)
    add_library(F4StaticQtTestPluginImportsFfmpeg OBJECT
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/StaticQtTestPluginImports.cpp")
    target_link_libraries(F4StaticQtTestPluginImportsFfmpeg PRIVATE Qt6::Core)
    target_compile_definitions(F4StaticQtTestPluginImportsFfmpeg PRIVATE
      F4_QT_USE_FFMPEG_PLUGIN=1)
    set(F4_STATIC_QT_TEST_IMPORT_TARGET F4StaticQtTestPluginImportsFfmpeg)
  elseif(F4_QT_MEDIA_PLUGIN_TARGET STREQUAL "Qt6::QWindowsMediaPlugin")
    add_library(F4StaticQtTestPluginImportsWindowsMedia OBJECT
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/StaticQtTestPluginImports.cpp")
    target_link_libraries(F4StaticQtTestPluginImportsWindowsMedia PRIVATE
      Qt6::Core)
    target_compile_definitions(F4StaticQtTestPluginImportsWindowsMedia PRIVATE
      F4_QT_USE_WINDOWS_MEDIA_PLUGIN=1)
    set(F4_STATIC_QT_TEST_IMPORT_TARGET F4StaticQtTestPluginImportsWindowsMedia)
  endif()
  if(F4_QT_USES_FFMPEG_BACKEND)
    target_compile_definitions(F4StaticQmlPluginImports PRIVATE
      F4_QT_HAS_MULTIMEDIA_QML=1)
  endif()
  if(TARGET Qt6::QJpegPlugin)
    target_compile_definitions(F4StaticQtImagePluginImports PRIVATE
      F4_QT_HAS_JPEG_PLUGIN=1)
  endif()
  set(F4_REQUIRED_STATIC_QML_TEST_PLUGINS
    ${F4_REQUIRED_STATIC_QML_PLUGINS})
endif()

if(F4_QT_STATIC)
  # Conan's imported Qt facade does not preserve the Svg dependency cycle on
  # GNU ld.  Use the package aliases here, as the generated Qt6 targets can
  # otherwise expand LINK_GROUP to an empty group.
  if(NOT TARGET CONAN_LIB::qt_Qt6_Svg_Qt6Svg_RELEASE OR
     NOT TARGET CONAN_LIB::qt_Qt6_QSvgPlugin_qsvg_RELEASE)
    set(F4_QT_STATIC_SVG_LINKS Qt6::Svg Qt6::QSvgPlugin)
  elseif(MSVC)
    set(F4_QT_STATIC_SVG_LINKS
      CONAN_LIB::qt_Qt6_Svg_Qt6Svg_RELEASE
      CONAN_LIB::qt_Qt6_QSvgPlugin_qsvg_RELEASE)
  else()
    set(F4_QT_STATIC_SVG_LINKS
      "$<LINK_GROUP:RESCAN,CONAN_LIB::qt_Qt6_Svg_Qt6Svg_RELEASE,CONAN_LIB::qt_Qt6_QSvgPlugin_qsvg_RELEASE>")
  endif()

  # Qt's VectorImage generator and Svg archives form a dependency cycle on
  # GNU ld: Svg references the generator and the generator references the
  # VectorImage backing module.  The generated Conan interfaces expose the
  # archives in a one-pass order, so rescan the complete group explicitly for
  # the production host and static QML tests.
  set(F4_QT_STATIC_VECTOR_IMAGE_LINKS)
  set(F4_QT_STATIC_VECTOR_IMAGE_SVG_TARGET Qt6::Svg)
  if(TARGET CONAN_LIB::qt_Qt6_Svg_Qt6Svg_RELEASE)
    # Qt6::Svg is an INTERFACE facade in the Conan package.  CMake drops an
    # INTERFACE target from LINK_GROUP, so use the archive-level alias here to
    # keep Svg inside the GNU ld rescan cycle.
    set(F4_QT_STATIC_VECTOR_IMAGE_SVG_TARGET
      CONAN_LIB::qt_Qt6_Svg_Qt6Svg_RELEASE)
  endif()
  if(TARGET Qt6::Svg AND TARGET Qt6::QuickVectorImageGeneratorPrivate
     AND TARGET Qt6::QuickVectorImage
     AND TARGET Qt6::QuickVectorImageHelpers)
    if(MSVC)
      set(F4_QT_STATIC_VECTOR_IMAGE_LINKS
        ${F4_QT_STATIC_VECTOR_IMAGE_SVG_TARGET}
        Qt6::QuickVectorImageGeneratorPrivate
        Qt6::QuickVectorImage
        Qt6::QuickVectorImageHelpers)
    else()
      set(F4_QT_STATIC_VECTOR_IMAGE_TARGETS
        ${F4_QT_STATIC_VECTOR_IMAGE_SVG_TARGET}
        Qt6::QuickVectorImageGeneratorPrivate
        Qt6::QuickVectorImage
        Qt6::QuickVectorImageHelpers)
      string(REPLACE ";" "," F4_QT_STATIC_VECTOR_IMAGE_GROUP_ARGS
        "${F4_QT_STATIC_VECTOR_IMAGE_TARGETS}")
      set(F4_QT_STATIC_VECTOR_IMAGE_LINKS
        "$<LINK_GROUP:RESCAN,${F4_QT_STATIC_VECTOR_IMAGE_GROUP_ARGS}>")
    endif()
  endif()
  if(TARGET f4-qt-host AND F4_QT_STATIC_VECTOR_IMAGE_LINKS)
    target_link_libraries(f4-qt-host PRIVATE
      ${F4_QT_STATIC_VECTOR_IMAGE_LINKS})
  endif()

  # Qt Multimedia's static archive has private dependencies that are missing
  # from some Conan-generated test-target interfaces.  Test executables use
  # the same video-enabled Qt graph as the host, so carry those dependencies
  # explicitly whenever the video option is enabled.
  set(F4_QT_STATIC_VIDEO_LINKS)
  if(F4_ENABLE_VIDEO_THUMBNAILS)
    if(MSVC)
      if(TARGET Qt6::MultimediaQuick)
        list(APPEND F4_QT_STATIC_VIDEO_LINKS Qt6::MultimediaQuick)
      endif()
      list(APPEND F4_QT_STATIC_VIDEO_LINKS
        Qt6::Multimedia
        Qt6::BundledTLSF)
    else()
      # GNU ld scans an archive only once. QtMultimedia's archive references
      # TLSF. MultimediaQuick is intentionally kept outside the group: its
      # Conan dependency target points back to Qt6::Multimedia, and putting it
      # in the group creates a CMake inter-target dependency cycle. The group
      # is emitted after MultimediaQuick, so it still closes those references.
      set(F4_QT_STATIC_VIDEO_GROUP_TARGETS)
      if(TARGET CONAN_LIB::qt_Qt6_Multimedia_Qt6Multimedia_RELEASE)
        list(APPEND F4_QT_STATIC_VIDEO_GROUP_TARGETS
          CONAN_LIB::qt_Qt6_Multimedia_Qt6Multimedia_RELEASE)
      else()
        list(APPEND F4_QT_STATIC_VIDEO_GROUP_TARGETS Qt6::Multimedia)
      endif()
      if(TARGET CONAN_LIB::qt_Qt6_BundledTLSF_Qt6BundledTLSF_RELEASE)
        list(APPEND F4_QT_STATIC_VIDEO_GROUP_TARGETS
          CONAN_LIB::qt_Qt6_BundledTLSF_Qt6BundledTLSF_RELEASE)
      else()
        list(APPEND F4_QT_STATIC_VIDEO_GROUP_TARGETS Qt6::BundledTLSF)
      endif()
      string(REPLACE ";" "," F4_QT_STATIC_VIDEO_GROUP_ARGS
        "${F4_QT_STATIC_VIDEO_GROUP_TARGETS}")
      list(APPEND F4_QT_STATIC_VIDEO_LINKS
        "$<LINK_GROUP:RESCAN,${F4_QT_STATIC_VIDEO_GROUP_ARGS}>")
    endif()
    if(WIN32)
      list(APPEND F4_QT_STATIC_VIDEO_LINKS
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
endif()

# ZoinGallery's QML tests are created before the host target is included, so
# they cannot use the static-test helpers declared in the BUILD_TESTING block
# below.  Give their executables the same self-contained Qt platform and QML
# plugin set as the production host; otherwise a static test falls back to
# runtime plugin discovery and can block on Qt's platform-plugin error dialog.
if(F4_QT_STATIC)
  foreach(F4_ZOIN_STATIC_QML_TEST_TARGET IN ITEMS
      ZoinGallerySessionTests
      ZoinGalleryQmlInteractionTests
      ZoinGalleryReusableViewerPrimitivesTests
      ViewerResampleGpuTests
      ZoinGalleryEntryHoverTests
      ZoinGalleryPanelGestureTests
      ZoinGalleryMasonryLayoutModesTests
      ZoinGalleryStandaloneShellSmokeTests
      ZoinGalleryComponentHostStagingTests)
    if(TARGET ${F4_ZOIN_STATIC_QML_TEST_TARGET})
      target_sources(${F4_ZOIN_STATIC_QML_TEST_TARGET} PRIVATE
        $<TARGET_OBJECTS:${F4_STATIC_QT_TEST_IMPORT_TARGET}>
        $<TARGET_OBJECTS:F4StaticQtImagePluginImports>
        $<TARGET_OBJECTS:F4StaticQmlPluginImports>)
      if(TARGET Qt6::QJpegPlugin)
        target_compile_definitions(${F4_ZOIN_STATIC_QML_TEST_TARGET} PRIVATE
          F4_QT_HAS_JPEG_PLUGIN=1)
      endif()
      target_link_libraries(${F4_ZOIN_STATIC_QML_TEST_TARGET} PRIVATE
        ${F4_REQUIRED_STATIC_QT_PLUGINS}
        ${F4_REQUIRED_STATIC_QML_TEST_PLUGINS}
        ${F4_QT_STATIC_SVG_LINKS}
        ${F4_QT_STATIC_VECTOR_IMAGE_LINKS}
        ${F4_QT_STATIC_VIDEO_LINKS}
        ${F4_QT_QUICK_EFFECTS_LINK}
        ${F4_QT_QUICK_CONTROLS_BASIC_LINK})
      if(F4_QT_USES_FFMPEG_BACKEND)
        target_compile_definitions(${F4_ZOIN_STATIC_QML_TEST_TARGET} PRIVATE
          F4_QT_HAS_MULTIMEDIA_QML=1)
      endif()
      if(F4_ENABLE_VIDEO_THUMBNAILS AND F4_QT_MEDIA_PLUGIN_TARGET)
        target_link_libraries(${F4_ZOIN_STATIC_QML_TEST_TARGET} PRIVATE
          ${F4_QT_MEDIA_PLUGIN_TARGET}
          ${F4_QFFMPEG_PLUGIN_TARGET}
          ${F4_QFFMPEG_PLUGIN_IMPL_TARGET}
          ${F4_FFMPEG_TARGETS})
        if(F4_QT_NEEDS_FFMPEG)
          target_compile_definitions(${F4_ZOIN_STATIC_QML_TEST_TARGET} PRIVATE
            F4_QT_USE_FFMPEG_PLUGIN=1)
        elseif(F4_QT_MEDIA_PLUGIN_TARGET STREQUAL
               "Qt6::QWindowsMediaPlugin")
          target_compile_definitions(${F4_ZOIN_STATIC_QML_TEST_TARGET} PRIVATE
            F4_QT_USE_WINDOWS_MEDIA_PLUGIN=1)
        endif()
      endif()
      if(WIN32 AND F4_QT_USES_FFMPEG_BACKEND)
        target_link_libraries(${F4_ZOIN_STATIC_QML_TEST_TARGET} PRIVATE Usp10)
      endif()
      if(NOT TARGET Qt6::QuickEffects_resources_1)
        set_property(TARGET ${F4_ZOIN_STATIC_QML_TEST_TARGET}
          APPEND PROPERTY LINK_LIBRARY_OVERRIDE
          "WHOLE_ARCHIVE,Qt6::QuickEffects")
      endif()
      if(NOT TARGET Qt6::QuickControls2Basic_resources_1)
        set_property(TARGET ${F4_ZOIN_STATIC_QML_TEST_TARGET}
          APPEND PROPERTY LINK_LIBRARY_OVERRIDE
          "WHOLE_ARCHIVE,Qt6::QuickControls2Basic")
      endif()
    endif()
  endforeach()
endif()

# The Core-only ZoinGallery tests use QTEST_MAIN, which selects a GUI
# application when the library graph exposes QtGui.  Static Qt cannot discover
# the offscreen platform or image-format plugins at runtime, so carry those
# plugin imports into the tests that the submodule creates before this file's
# BUILD_TESTING helpers are declared.
if(F4_QT_STATIC)
  foreach(F4_ZOIN_STATIC_CORE_TEST_TARGET IN ITEMS
      ViewerResamplerTests
      ViewerDecodeSourceTests
      ZoinGallerySelectionTests
      ZoinGalleryViewerCacheTests
      ZoinGalleryThumbnailMemoryCacheTests
      ZoinGalleryEmbeddedImageProbeTests
      ZoinGalleryDecodeSizePolicyTests
      ZoinGalleryPersistentDerivedImageCacheTests
      ZoinGalleryDecodeLifecycleTests
      ZoinGalleryLayoutEngineTests
      ZoinGalleryGroupIndexTests
      ZoinGalleryQuickSearchIndexTests
      ZoinGalleryThumbnailPlannerTests
      ZoinGalleryIconResolverTests
      ZoinGalleryPanelControllerTests)
    if(TARGET ${F4_ZOIN_STATIC_CORE_TEST_TARGET})
      target_sources(${F4_ZOIN_STATIC_CORE_TEST_TARGET} PRIVATE
        $<TARGET_OBJECTS:F4StaticQtTestPluginImports>
        $<TARGET_OBJECTS:F4StaticQtImagePluginImports>)
      if(TARGET Qt6::QJpegPlugin)
        target_compile_definitions(${F4_ZOIN_STATIC_CORE_TEST_TARGET} PRIVATE
          F4_QT_HAS_JPEG_PLUGIN=1)
      endif()
      if(WIN32)
        target_link_libraries(${F4_ZOIN_STATIC_CORE_TEST_TARGET} PRIVATE
          Qt6::QWindowsIntegrationPlugin)
      endif()
      target_link_libraries(${F4_ZOIN_STATIC_CORE_TEST_TARGET} PRIVATE
        Qt6::QOffscreenIntegrationPlugin
        Qt6::QGifPlugin
        ${F4_QT_ICO_PLUGIN_TARGET}
        ${F4_QT_STATIC_SVG_LINKS}
        ${F4_QT_STATIC_VECTOR_IMAGE_LINKS}
        ${F4_QT_STATIC_VIDEO_LINKS})
      if(TARGET Qt6::QJpegPlugin)
        target_link_libraries(${F4_ZOIN_STATIC_CORE_TEST_TARGET} PRIVATE
          Qt6::QJpegPlugin)
      endif()
    endif()
  endforeach()
endif()

if(F4_PORTABLE_STATIC)
  if(MSVC)
    set_property(TARGET f4-qt-host PROPERTY
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  elseif(UNIX AND NOT APPLE)
    target_compile_options(f4-qt-host PRIVATE
      -fPIE -ffunction-sections -fdata-sections -fstack-protector-strong)
    target_link_options(f4-qt-host PRIVATE
      -pie
      -static-libstdc++
      -static-libgcc
      -Wl,--gc-sections
      -Wl,--exclude-libs,ALL
      -Wl,-z,relro,-z,now,-z,noexecstack)
  endif()
endif()

install(TARGETS f4-qt-host RUNTIME DESTINATION bin)
if(APPLE)
  install(DIRECTORY
    "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/f4-qt-host.app"
    DESTINATION bin
    USE_SOURCE_PERMISSIONS
  )
  install(SCRIPT
    "${CMAKE_CURRENT_LIST_DIR}/cmake/repair-macos-app-rpath.cmake"
  )
endif()
install(FILES icons/lucide/LICENSE
  DESTINATION licenses
  RENAME Lucide-LICENSE.txt
)
if(TARGET F4PsdDecoder)
  get_target_property(F4_PSD_PACKAGE_DIR F4PsdDecoder F4_PSD_PACKAGE_DIR)
  install(DIRECTORY "${F4_PSD_PACKAGE_DIR}/licenses/"
    DESTINATION licenses/KImageFormats)
  install(DIRECTORY "${F4_PSD_PACKAGE_DIR}/src/"
    DESTINATION licenses/KImageFormats/source)
endif()
if(USE_QWK AND NOT F4_QT_STATIC)
  set(F4_QWK_RUNTIME_TARGETS)
  foreach(F4_QWK_TARGET IN ITEMS QWindowKit::Core QWindowKit::Quick)
    get_target_property(F4_QWK_TARGET_TYPE ${F4_QWK_TARGET} TYPE)
    if(F4_QWK_TARGET_TYPE STREQUAL "SHARED_LIBRARY" OR
       F4_QWK_TARGET_TYPE STREQUAL "MODULE_LIBRARY")
      list(APPEND F4_QWK_RUNTIME_TARGETS ${F4_QWK_TARGET})
    endif()
  endforeach()
  if(F4_QWK_RUNTIME_TARGETS)
    install(IMPORTED_RUNTIME_ARTIFACTS ${F4_QWK_RUNTIME_TARGETS}
      RUNTIME DESTINATION bin
      LIBRARY DESTINATION lib
    )
  endif()
endif()

if(APPLE)
  configure_file(packaging/qt.conf.in "${CMAKE_BINARY_DIR}/qt.conf" @ONLY)
  install(FILES "${CMAKE_BINARY_DIR}/qt.conf" DESTINATION bin)
  install(DIRECTORY "${CMAKE_BINARY_DIR}/lib/$<CONFIG>/"
    DESTINATION lib
    USE_SOURCE_PERMISSIONS
  )
  install(DIRECTORY "${CMAKE_BINARY_DIR}/qml/"
    DESTINATION qml
    USE_SOURCE_PERMISSIONS
  )
  install(DIRECTORY "${CMAKE_BINARY_DIR}/plugins/"
    DESTINATION plugins
    USE_SOURCE_PERMISSIONS
  )
elseif(NOT F4_QT_STATIC)
  qt_generate_deploy_qml_app_script(
    TARGET f4-qt-host
    OUTPUT_SCRIPT F4_QT_HOST_DEPLOY_SCRIPT
  )
  # Conan's Qt package intentionally leaves Qt's original install layout
  # variables empty. Supply the sidecar layout explicitly so deployment does
  # not fail with an empty QML_DIR and emits a relocatable qt.conf.
  install(CODE "
    set(QT_DEPLOY_BIN_DIR bin)
    set(QT_DEPLOY_LIBEXEC_DIR bin)
    set(QT_DEPLOY_LIB_DIR lib)
    set(QT_DEPLOY_PLUGINS_DIR plugins)
    set(QT_DEPLOY_QML_DIR qml)
    set(QT_DEPLOY_TRANSLATIONS_DIR translations)
    include(\"${F4_QT_HOST_DEPLOY_SCRIPT}\")
  ")
endif()

if(BUILD_TESTING)
  find_package(Qt6 COMPONENTS Test REQUIRED)
  # CTest capture paths are generated under the build tree, not the checkout.
  file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/.diagnostics"
                      "${CMAKE_BINARY_DIR}/artifacts")

  find_program(F4_ARCHITECTURE_PYTHON NAMES python3 python)
  if(F4_ARCHITECTURE_PYTHON)
    add_test(NAME F4QtArchitectureCheck
      COMMAND ${F4_ARCHITECTURE_PYTHON}
        ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/ZoinGallery/tools/check_architecture.py
        --root ${CMAKE_CURRENT_SOURCE_DIR}/../..
        --qml-root qt/host/qml
        --cpp-root qt/host/src
        --require-bound-qml
        --fail-on-file-limit
        --fail-on-function-limit)
  endif()

  # Shared Qt tests need the platform and image plugins from the selected
  # Conan package. Portable static tests register those plugins in the test
  # executable, so they retain the build-tree path used by the static graph.
  set(F4_HOST_QT_PLUGIN_PATH "${CMAKE_BINARY_DIR}/plugins")
  if(NOT F4_QT_STATIC)
    set(F4_HOST_QT_PLUGIN_PATH "${F4_QT_PACKAGE_FOLDER}/plugins")
  endif()

  add_executable(ExtUiProtocolTests
    tests/ExtUiProtocolTests.cpp
    src/ExtUiProtocol.h
    src/ExtUiProtocol.cpp
    src/ExtUiMessageDecoder.h
    src/ExtUiMessageDecoder.cpp
  )
  target_include_directories(ExtUiProtocolTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(ExtUiProtocolTests PRIVATE
    Qt6::Core
    Qt6::Test
  )
  target_compile_definitions(ExtUiProtocolTests PRIVATE
    F4_EXTUI_GOLDEN_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/extui/testdata/v4_envelopes.msgpack"
  )
  if(TARGET msgpack-cxx)
    target_link_libraries(ExtUiProtocolTests PRIVATE msgpack-cxx)
  elseif(TARGET msgpack-cxx::msgpack-cxx)
    target_link_libraries(ExtUiProtocolTests PRIVATE msgpack-cxx::msgpack-cxx)
  endif()
  add_test(NAME ExtUiProtocolTest COMMAND ExtUiProtocolTests)

  add_executable(ShellStateStoreTests
    tests/ShellStateStoreTests.cpp
    src/ShellStateStore.h
    src/ShellStateStore.cpp
    src/ExtUiStateStores.h
    src/ExtUiStateStores.cpp
  )
  target_include_directories(ShellStateStoreTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(ShellStateStoreTests PRIVATE
    Qt6::Core
    Qt6::Test
  )
  add_test(NAME ShellStateStoreTest COMMAND ShellStateStoreTests)

  add_executable(ExtUiSceneReducerTests
    tests/ExtUiSceneReducerTests.cpp
    src/ExtUiSceneReducer.h
    src/ExtUiSceneReducer.cpp
    src/ExtUiScenePatchReducer.cpp
    src/ExtUiSnapshotReducer.cpp
  )
  target_include_directories(ExtUiSceneReducerTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(ExtUiSceneReducerTests PRIVATE
    Qt6::Core
    Qt6::Test
  )
  add_test(NAME ExtUiSceneReducerTest COMMAND ExtUiSceneReducerTests)

  add_executable(ViewerCoordinatorTests
    tests/ViewerCoordinatorTests.cpp
    src/ViewerCoordinator.h
    src/ViewerCoordinator.cpp
  )
  target_include_directories(ViewerCoordinatorTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(ViewerCoordinatorTests PRIVATE
    Qt6::Core
    Qt6::Test
  )
  add_test(NAME ViewerCoordinatorTest COMMAND ViewerCoordinatorTests)

  add_executable(PanelCatalogModelTests
    tests/PanelCatalogModelTests.cpp
    src/PanelCatalogModel.h
    src/PanelCatalogModel.cpp
  )
  target_include_directories(PanelCatalogModelTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(PanelCatalogModelTests PRIVATE
    Qt6::Core
    Qt6::Test
  )
  add_test(NAME PanelCatalogModelTest COMMAND PanelCatalogModelTests)

  add_executable(PanelSessionRegistryTests
    tests/PanelSessionRegistryTests.cpp
    src/PanelCatalogModel.h
    src/PanelCatalogModel.cpp
    src/PanelSessionRegistry.h
    src/PanelSessionRegistry.cpp
  )
  target_include_directories(PanelSessionRegistryTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(PanelSessionRegistryTests PRIVATE
    Qt6::Core
    Qt6::Test
  )
  add_test(NAME PanelSessionRegistryTest COMMAND PanelSessionRegistryTests)

  add_executable(PanelIntentControllerTests
    tests/PanelIntentControllerTests.cpp
    src/PanelIntentController.h
    src/PanelIntentController.cpp
  )
  target_include_directories(PanelIntentControllerTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(PanelIntentControllerTests PRIVATE
    Qt6::Core
    Qt6::Test
  )
  add_test(NAME PanelIntentControllerTest COMMAND PanelIntentControllerTests)

  if(APPLE)
    if(USE_QWK)
      add_executable(MacSystemButtonLayoutTests tests/MacSystemButtonLayoutTests.mm src/MacSystemButtonLayout.mm)
      target_include_directories(MacSystemButtonLayoutTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
      target_link_libraries(MacSystemButtonLayoutTests PRIVATE
        Qt6::Quick Qt6::Test QWindowKit::Quick "-framework AppKit")
      add_test(NAME MacSystemButtonLayoutTest COMMAND MacSystemButtonLayoutTests)
      # AppKit traffic-light assertions require Cocoa's native NSView handle;
      # an inherited offscreen platform supplies no AppKit window to inspect.
      set_tests_properties(MacSystemButtonLayoutTest PROPERTIES
        LABELS "native-macos"
        ENVIRONMENT "QT_QPA_PLATFORM=cocoa"
      )
    endif()
    add_executable(MacVirtualFilePromiseTests
      tests/MacVirtualFilePromiseTests.mm src/MacVirtualFileDrag.mm)
    target_include_directories(MacVirtualFilePromiseTests PRIVATE src)
    target_link_libraries(MacVirtualFilePromiseTests PRIVATE Qt6::Gui Qt6::Test
      "-framework AppKit" "-framework UniformTypeIdentifiers" "-framework CoreGraphics")
    add_test(NAME MacVirtualFilePromiseTest COMMAND MacVirtualFilePromiseTests)

    add_executable(MacApplicationIconTests
      tests/MacApplicationIconTests.mm
      src/F4ApplicationIcon.h
      src/F4ApplicationIcon.cpp
    )
    target_include_directories(MacApplicationIconTests PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(MacApplicationIconTests PRIVATE
      Qt6::Core
      Qt6::Gui
      Qt6::Test
      "-framework AppKit"
    )
    target_compile_definitions(MacApplicationIconTests PRIVATE
      F4_MACOS_APP_BUNDLE="$<TARGET_FILE_DIR:f4-qt-host>/f4-qt-host.app"
    )
    add_dependencies(MacApplicationIconTests f4-qt-host)
    add_test(NAME MacApplicationIconTest COMMAND MacApplicationIconTests)
    set_tests_properties(MacApplicationIconTest PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
    )
    add_test(NAME MacImageColorSpaceTest COMMAND MacApplicationIconTests
      nativeImageFormatKeepsColorSpaceAlive nativeImageKeepsColorSpaceAlive)
    set_tests_properties(MacImageColorSpaceTest PROPERTIES
      LABELS "native-macos"
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;DYLD_INSERT_LIBRARIES=/usr/lib/libgmalloc.dylib"
    )

    add_executable(MacApplicationMenuTests
      tests/MacApplicationMenuTests.mm
      src/MacApplicationMenu.h
      src/MacApplicationMenu.mm
    )
    target_include_directories(MacApplicationMenuTests PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(MacApplicationMenuTests PRIVATE
      Qt6::Core
      Qt6::Test
      "-framework AppKit"
    )
    add_test(NAME MacApplicationMenuTest COMMAND MacApplicationMenuTests)

    add_executable(MacPlatformServicesTests
      tests/MacPlatformServicesTests.mm
    )
    target_include_directories(MacPlatformServicesTests PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(MacPlatformServicesTests PRIVATE
      Qt6::Core
      Qt6::Test
      "-framework AppKit"
      "-framework NetFS"
      "-framework Network"
    )
    add_test(NAME MacPlatformServicesTest COMMAND MacPlatformServicesTests)
    add_executable(MacScrollDiagnosticsTests
      tests/MacScrollDiagnosticsTests.cpp
      src/MacScrollDiagnostics.h
      src/MacScrollDiagnostics.mm
    )
    target_include_directories(MacScrollDiagnosticsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(MacScrollDiagnosticsTests PRIVATE
      Qt6::Core Qt6::Gui Qt6::Quick Qt6::Test "-framework AppKit")
    add_test(NAME MacScrollDiagnosticsTest COMMAND MacScrollDiagnosticsTests)
  endif()

  function(f4_add_icon_test_resources target)
    f4_add_group_icon_resources(${target})
    qt6_add_resources(${target} ${target}_file_group_defaults
      PREFIX "/F4QtHost/icons"
      BASE "${CMAKE_CURRENT_SOURCE_DIR}/icons"
      FILES "${CMAKE_CURRENT_SOURCE_DIR}/icons/filegroups.default.ini"
    )
    qt6_add_resources(${target} ${target}_f4_zoin_icons
      PREFIX "/F4QtHost/icons/zoin"
      BASE "${CMAKE_CURRENT_SOURCE_DIR}/icons/zoin"
      FILES ${F4_ZOIN_ICONS}
    )
    qt6_add_resources(${target} ${target}_f4_file_icons
      PREFIX "/F4QtHost/icons/files"
      BASE "${CMAKE_CURRENT_SOURCE_DIR}/icons/files"
      FILES ${F4_FILE_ICONS}
    )
    qt6_add_resources(${target} ${target}_f4_lucide_icons
      PREFIX "/F4QtHost/icons/lucide"
      BASE "${CMAKE_CURRENT_SOURCE_DIR}/icons/lucide"
      FILES ${F4_LUCIDE_ICONS}
    )
    qt6_add_resources(${target} ${target}_f4_gallery_lucide_icons
      PREFIX "/F4QtHost/icons/lucide-gallery"
      BASE "${F4_GALLERY_LUCIDE_DIR}"
      FILES ${F4_GALLERY_LUCIDE_ICONS}
    )
    qt6_add_resources(${target} ${target}_f4_streamline_icons
      PREFIX "/F4QtHost/icons/streamline"
      BASE "${CMAKE_CURRENT_SOURCE_DIR}/icons/streamline"
      FILES ${F4_STREAMLINE_ICONS}
    )
    qt6_add_resources(${target} ${target}_f4_app_icon
      PREFIX "/F4QtHost/icons/app"
      BASE "${CMAKE_CURRENT_SOURCE_DIR}/../../internal/gui/assets/icon"
      FILES "${CMAKE_CURRENT_SOURCE_DIR}/../../internal/gui/assets/icon/f4.svg"
    )
  endfunction()

  add_executable(F4GroupIconResourceTests tests/F4GroupIconResourceTests.cpp)
  target_link_libraries(F4GroupIconResourceTests PRIVATE Qt6::Core)
  target_compile_definitions(F4GroupIconResourceTests PRIVATE
    F4_ICON_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/icons")
  f4_add_icon_test_resources(F4GroupIconResourceTests)
  add_test(NAME F4GroupIconResourceTest COMMAND F4GroupIconResourceTests)

  if(TARGET ZoinGalleryMasonryLayoutModesTests)
    f4_add_icon_test_resources(ZoinGalleryMasonryLayoutModesTests)
    add_test(NAME ZoinGalleryLucideTintFractionalDprTest
      COMMAND ZoinGalleryMasonryLayoutModesTests
        columnsAndDetailsUseIdenticalCompactLucideIcons)
    set_tests_properties(ZoinGalleryLucideTintFractionalDprTest PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_SCALE_FACTOR=1.75;QT_QUICK_CONTROLS_STYLE=Basic;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
    )
  endif()

  function(f4_link_static_test_platform target)
    if(F4_QT_STATIC)
      set(F4_STATIC_TEST_MEDIA OFF)
      if(ARGC GREATER 1)
        if(ARGV1)
          set(F4_STATIC_TEST_MEDIA ON)
        endif()
      endif()
      if(F4_STATIC_TEST_MEDIA)
        target_sources(${target} PRIVATE
          $<TARGET_OBJECTS:${F4_STATIC_QT_TEST_IMPORT_TARGET}>)
      else()
        target_sources(${target} PRIVATE
          $<TARGET_OBJECTS:F4StaticQtTestPluginImports>)
      endif()
      target_link_libraries(${target} PRIVATE
        Qt6::QOffscreenIntegrationPlugin)
      if(F4_STATIC_TEST_MEDIA AND F4_ENABLE_VIDEO_THUMBNAILS
         AND F4_QT_MEDIA_PLUGIN_TARGET)
        target_link_libraries(${target} PRIVATE
          ${F4_QT_MEDIA_PLUGIN_TARGET}
          ${F4_QFFMPEG_PLUGIN_TARGET}
          ${F4_QFFMPEG_PLUGIN_IMPL_TARGET}
          ${F4_FFMPEG_TARGETS})
        if(F4_QT_NEEDS_FFMPEG)
          target_compile_definitions(${target} PRIVATE
            F4_QT_USE_FFMPEG_PLUGIN=1)
        elseif(F4_QT_MEDIA_PLUGIN_TARGET STREQUAL
               "Qt6::QWindowsMediaPlugin")
          target_compile_definitions(${target} PRIVATE
            F4_QT_USE_WINDOWS_MEDIA_PLUGIN=1)
        endif()
      endif()
      if(F4_ENABLE_VIDEO_THUMBNAILS)
        target_link_libraries(${target} PRIVATE
          ${F4_QT_STATIC_VIDEO_LINKS})
        if(F4_QT_USES_FFMPEG_BACKEND)
          # The static Multimedia graph needs the codec targets' complete
          # dependency closure (including iconv), even in non-player tests.
          target_link_libraries(${target} PRIVATE ${F4_FFMPEG_TARGETS})
        endif()
      endif()
      if(WIN32)
        target_link_libraries(${target} PRIVATE
          Qt6::QWindowsIntegrationPlugin)
        if(F4_QT_USES_FFMPEG_BACKEND)
          target_link_libraries(${target} PRIVATE Usp10)
        endif()
      endif()
    endif()
  endfunction()

  function(f4_link_static_test_qml_plugins target)
    if(F4_QT_STATIC)
      target_sources(${target} PRIVATE
        $<TARGET_OBJECTS:F4StaticQmlPluginImports>)
      if(F4_QT_USES_FFMPEG_BACKEND)
        target_compile_definitions(${target} PRIVATE
          F4_QT_HAS_MULTIMEDIA_QML=1)
      endif()
      target_link_libraries(${target} PRIVATE
        ${F4_REQUIRED_STATIC_QML_TEST_PLUGINS}
        ${F4_QT_STATIC_VECTOR_IMAGE_LINKS}
        ${F4_QT_QUICK_EFFECTS_LINK}
        ${F4_QT_QUICK_CONTROLS_BASIC_LINK})
      if(NOT TARGET Qt6::QuickEffects_resources_1)
        set_property(TARGET ${target} APPEND PROPERTY LINK_LIBRARY_OVERRIDE
          "WHOLE_ARCHIVE,Qt6::QuickEffects")
      endif()
      if(NOT TARGET Qt6::QuickControls2Basic_resources_1)
        set_property(TARGET ${target} APPEND PROPERTY LINK_LIBRARY_OVERRIDE
          "WHOLE_ARCHIVE,Qt6::QuickControls2Basic")
      endif()
    endif()
  endfunction()

  function(f4_link_static_test_image_plugins target)
    if(F4_QT_STATIC)
      target_sources(${target} PRIVATE
        $<TARGET_OBJECTS:F4StaticQtImagePluginImports>)
      if(TARGET Qt6::QJpegPlugin)
        target_compile_definitions(${target} PRIVATE
          F4_QT_HAS_JPEG_PLUGIN=1)
        target_link_libraries(${target} PRIVATE Qt6::QJpegPlugin)
      endif()
      target_link_libraries(${target} PRIVATE
        Qt6::QGifPlugin
        ${F4_QT_ICO_PLUGIN_TARGET}
        ${F4_QT_STATIC_SVG_LINKS})
    endif()
  endfunction()

  if(WIN32)
    add_executable(F4WindowsApplicationIconTests
      tests/F4WindowsApplicationIconTests.cpp
      src/F4ApplicationIcon.cpp)
    target_include_directories(F4WindowsApplicationIconTests PRIVATE src)
    target_link_libraries(F4WindowsApplicationIconTests PRIVATE
      Qt6::Core Qt6::Gui Qt6::Svg Qt6::Test)
    f4_add_windows_app_icon(F4WindowsApplicationIconTests)
    # Exercise the same native LoadImage resource path as the host.
    set(F4_WINDOWS_ICON_FILE "${CMAKE_CURRENT_SOURCE_DIR}/../../internal/gui/assets/icon/generated/f4.ico")
    configure_file(packaging/f4-qt-host.rc.in
      "${CMAKE_CURRENT_BINARY_DIR}/f4-icon-test.rc" @ONLY)
    target_sources(F4WindowsApplicationIconTests PRIVATE
      "${CMAKE_CURRENT_BINARY_DIR}/f4-icon-test.rc")
    f4_link_static_test_platform(F4WindowsApplicationIconTests)
    f4_link_static_test_image_plugins(F4WindowsApplicationIconTests)
    target_compile_definitions(F4WindowsApplicationIconTests PRIVATE
      F4_ICON_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/../../internal/gui/assets/icon/generated/f4.ico"
      F4_ICON_HOST="$<TARGET_FILE:f4-qt-host>")
    add_dependencies(F4WindowsApplicationIconTests f4-qt-host)
    add_test(NAME F4WindowsApplicationIconTest COMMAND F4WindowsApplicationIconTests)
    set_tests_properties(F4WindowsApplicationIconTest PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.75")
    add_test(NAME F4WindowsNativeTaskbarIconTest
      COMMAND F4WindowsApplicationIconTests nativeTaskbarUsesGoIconSize)
    set_tests_properties(F4WindowsNativeTaskbarIconTest PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=windows;QT_SCALE_FACTOR_ROUNDING_POLICY=PassThrough"
      LABELS "native-windows")
  endif()

  if(USE_QWK AND UNIX AND NOT APPLE)
    add_executable(QWindowKitTitleBarTests
      tests/QWindowKitTitleBarTests.cpp
    )
    target_link_libraries(QWindowKitTitleBarTests PRIVATE
      Qt6::Core
      Qt6::Gui
      Qt6::Quick
      Qt6::Test
      QWindowKit::Quick
    )
    f4_link_static_test_platform(QWindowKitTitleBarTests)
    add_test(NAME QWindowKitTitleBarTest COMMAND QWindowKitTitleBarTests)
    set_tests_properties(QWindowKitTitleBarTest PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
    )
  endif()

  add_executable(F4IconProviderTests
    tests/F4IconProviderTests.cpp
    src/F4IconProvider.h
    src/F4IconProvider.cpp
  )
  target_include_directories(F4IconProviderTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  f4_add_icon_test_resources(F4IconProviderTests)
  target_link_libraries(F4IconProviderTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::Svg
    Qt6::Test
  )
  f4_link_static_test_platform(F4IconProviderTests)
  f4_link_static_test_qml_plugins(F4IconProviderTests)
  add_test(NAME F4IconProviderTest COMMAND F4IconProviderTests)
  set_tests_properties(F4IconProviderTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
  )
  add_test(NAME F4IconProviderFractionalDprFramebufferTest
    COMMAND F4IconProviderTests lucideFramebufferMatchesDirectSvgRender)
  set_tests_properties(F4IconProviderFractionalDprFramebufferTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_SCALE_FACTOR=1.75;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
  )
  # Windows CI runs in headless Session 0, where the Shell file-icon provider
  # can block indefinitely. The PE audit plus the offscreen production-host
  # smoke cover the static Windows QPA path; exercise real desktop icons on
  # macOS, where the runner has a native window-server session.
  if(APPLE)
    add_test(NAME F4IconProviderNativeSmoke
      COMMAND F4IconProviderTests nativePlatformFileIconSmoke)
  set_tests_properties(F4IconProviderNativeSmoke PROPERTIES
      ENVIRONMENT "QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
    )
  endif()

  add_executable(F4TextRenderingPolicyTests
    tests/F4TextRenderingPolicyTests.cpp
    src/F4TextRenderingPolicy.h
    src/F4TextRenderingPolicy.cpp
  )
  target_include_directories(F4TextRenderingPolicyTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(F4TextRenderingPolicyTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::Test
  )
  f4_link_static_test_platform(F4TextRenderingPolicyTests)
  f4_link_static_test_qml_plugins(F4TextRenderingPolicyTests)
  add_test(NAME F4TextRenderingPolicyTest COMMAND F4TextRenderingPolicyTests)
  set_tests_properties(F4TextRenderingPolicyTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
  )

  add_executable(F4WorktreeIdentityTests
    tests/F4WorktreeIdentityTests.cpp
    src/F4WorktreeIdentity.h
    src/F4WorktreeIdentity.cpp
  )
  target_include_directories(F4WorktreeIdentityTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(F4WorktreeIdentityTests PRIVATE
    Qt6::Core
    Qt6::Test
  )
  add_test(NAME F4WorktreeIdentityTest COMMAND F4WorktreeIdentityTests)

  add_executable(F4PanelSplitterTests
    tests/F4PanelSplitterTests.cpp
  )
  qt6_add_resources(F4PanelSplitterTests f4_panel_splitter_test_qml
    PREFIX "/F4QtHost"
    FILES qml/PanelSplitter.qml
  )
  target_link_libraries(F4PanelSplitterTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::Test
  )
  f4_link_static_test_platform(F4PanelSplitterTests)
  f4_link_static_test_qml_plugins(F4PanelSplitterTests)
  add_test(NAME F4PanelSplitterTest COMMAND F4PanelSplitterTests)
  set_tests_properties(F4PanelSplitterTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
  )

  # Tests that instantiate the shell use the same component graph as the
  # production host. Keep one resource manifest so extracting a QML type can
  # never silently leave one of the fixture executables with an incomplete
  # lexical module.
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/F4HostQmlFiles.cmake")
  set(F4_HOST_TEST_QML_FILES ${F4_HOST_QML_FILES})

  add_executable(F4DocumentSurfaceTests
    tests/F4DocumentSurfaceTests.cpp
    tests/TestExtUiStateController.h
    tests/TestExtUiStateController.cpp
    src/DummyQWK.h
    src/ShellStateStore.h
    src/ShellStateStore.cpp
    src/ExtUiStateStores.h
    src/ExtUiStateStores.cpp
  )
  if(WIN32)
    target_sources(F4DocumentSurfaceTests PRIVATE
      src/WindowsTerminalZoomShortcut.h
      src/WindowsTerminalZoomShortcut.cpp
    )
    target_link_libraries(F4DocumentSurfaceTests PRIVATE user32)
  endif()
  target_include_directories(F4DocumentSurfaceTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  qt6_add_resources(F4DocumentSurfaceTests f4_document_surface_test_qml
    PREFIX "/F4QtHost"
    FILES ${F4_HOST_TEST_QML_FILES}
  )
  f4_add_icon_test_resources(F4DocumentSurfaceTests)
  target_link_libraries(F4DocumentSurfaceTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Svg
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Test
    ZoinGallery::Qml
  )
  f4_link_static_zoingallery_plugin(F4DocumentSurfaceTests)
  f4_link_static_test_platform(F4DocumentSurfaceTests)
  f4_link_static_test_image_plugins(F4DocumentSurfaceTests)
  f4_link_static_test_qml_plugins(F4DocumentSurfaceTests)
  set(F4_HOST_TEST_QML_PATH "${CMAKE_BINARY_DIR}/ZoinGallery")
  if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND NOT F4_QT_STATIC)
    string(APPEND F4_HOST_TEST_QML_PATH ":${F4_QT_PACKAGE_FOLDER}/qml")
  endif()
  set(F4_HOST_QML_TEST_ENV
    "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH};QML_IMPORT_PATH=${F4_HOST_TEST_QML_PATH}"
  )
  set(F4_HOST_QML_DPR_TEST_ENV
    "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_SCALE_FACTOR=1.75;QT_SCALE_FACTOR_ROUNDING_POLICY=PassThrough;QT_QUICK_CONTROLS_STYLE=Basic;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH};QML_IMPORT_PATH=${F4_HOST_TEST_QML_PATH}"
  )
  if(WIN32)
    list(APPEND F4_HOST_QML_TEST_ENV "QT_QPA_FONTDIR=$ENV{WINDIR}/Fonts")
    list(APPEND F4_HOST_QML_DPR_TEST_ENV "QT_QPA_FONTDIR=$ENV{WINDIR}/Fonts")
  endif()
  add_test(NAME F4PanelExpandPixelGridTest COMMAND F4QuickViewSurfaceTests
    panelExpandButtonsShareHoverAndRestore
    panelPathBarsToggleWithoutLosingContent
    panelSplitterIgnoresDelayedGridResizes
    panelSplitterCoalescesGoUpdates)
  set_tests_properties(F4PanelExpandPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}")
  add_test(NAME F4CommandLineAutoHidePixelGridTest COMMAND F4QuickViewSurfaceTests
    commandLineAutoHideRevealsUpward
    commandLinePanelToggleIsImmediate)
  set_tests_properties(F4CommandLineAutoHidePixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}")
  add_test(NAME F4DocumentSurfaceTest COMMAND F4DocumentSurfaceTests)
  set_tests_properties(F4DocumentSurfaceTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_TEST_ENV}"
  )
  add_test(NAME F4DocumentSurfacePixelGridTest COMMAND F4DocumentSurfaceTests
    viewerModeMenu
    nativeOfficeDocument
    quickViewDocuments
    officeSelectionAcrossWhitespace
    nativeMarkdownDocument
    markdownCodeBlocks
    markdownSelectionInLongDocument
    markdownScrollBackAcrossTable
    markdownPanelScrolling
    markdownOutlineScrolling
    documentLeavesStayOnPhysicalPixelGridAt175Percent
    terminalZoomChangesFontAndPtyViewport
    primaryTerminalZoomWithCommandEditorFocus
    terminalSelectionRepaintRetainsRunItems
    terminalPanelBoxStrokesJoinAcrossCells
    terminalLiveStyledRowsUpdateInPlace
    terminalShortOutputHasNoScrollRange)
  set_tests_properties(F4DocumentSurfacePixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  if(WIN32)
    # The offscreen font database does not discover Windows' system fonts.
    # Real glyphs, not missing-font boxes, are required for this visual test.
    set_property(TEST F4DocumentSurfacePixelGridTest APPEND PROPERTY
      ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
  endif()

  add_executable(F4OperationsQueueTests
    tests/F4OperationsQueueTests.cpp
    src/F4IconProvider.h
    src/F4IconProvider.cpp
    tests/TestExtUiStateController.h
    tests/TestExtUiStateController.cpp
    src/DummyQWK.h
    src/ShellStateStore.h
    src/ShellStateStore.cpp
    src/ExtUiStateStores.h
    src/ExtUiStateStores.cpp
  )
  target_include_directories(F4OperationsQueueTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  qt6_add_resources(F4OperationsQueueTests f4_operations_queue_test_qml
    PREFIX "/F4QtHost"
    FILES ${F4_HOST_TEST_QML_FILES}
  )
  f4_add_icon_test_resources(F4OperationsQueueTests)
  target_link_libraries(F4OperationsQueueTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Svg
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Test
    ZoinGallery::Qml
  )
  option(F4_QML_PROFILE_TESTS "Enable Qt QML profiler in the replay test executable" OFF)
  if(F4_QML_PROFILE_TESTS)
    target_compile_definitions(F4OperationsQueueTests PRIVATE QT_QML_DEBUG)
    if(F4_QT_STATIC)
      # Conan exposes Qml but not its optional profiling service targets.
      set(F4_QML_TOOLING_ROOT "${qt_PACKAGE_FOLDER_RELEASE}" CACHE PATH "Static Qt package with QML tooling")
      foreach(plugin IN ITEMS qmldbg_tcp qmldbg_server qmldbg_profiler qmldbg_quickprofiler)
        target_link_libraries(F4OperationsQueueTests PRIVATE "${F4_QML_TOOLING_ROOT}/plugins/qmltooling/${CMAKE_STATIC_LIBRARY_PREFIX}${plugin}${CMAKE_STATIC_LIBRARY_SUFFIX}")
      endforeach()
      target_link_libraries(F4OperationsQueueTests PRIVATE "${F4_QML_TOOLING_ROOT}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}Qt6PacketProtocol${CMAKE_STATIC_LIBRARY_SUFFIX}" Qt6::Network)
      target_sources(F4OperationsQueueTests PRIVATE tests/QmlProfilerPlugins.cpp)
    endif()
  endif()
  f4_link_static_zoingallery_plugin(F4OperationsQueueTests)
  f4_link_static_test_image_plugins(F4OperationsQueueTests)
  f4_link_static_test_platform(F4OperationsQueueTests)
  f4_link_static_test_qml_plugins(F4OperationsQueueTests)
  f4_link_static_test_image_plugins(F4OperationsQueueTests)
  add_test(NAME F4OperationsQueueTest COMMAND F4OperationsQueueTests)
  add_test(NAME F4QueueDropdownPixelGridTest COMMAND F4OperationsQueueTests
    queueDropdownKeepsPanelsAndAlignsLeaves queueShowsMixedOperations queueButtonTracksBatchProgress)
  set_tests_properties(F4QueueDropdownPixelGridTest PROPERTIES ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}")
  set_tests_properties(F4OperationsQueueTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_TEST_ENV}"
  )
  add_test(NAME F4EnvironmentProfilesPixelGridTest COMMAND F4OperationsQueueTests
    environmentProfilesFitDuringResize environmentProfilesHeldResizeKeepsMouseGrab
    semanticDialogKeyHintsStayVisibleAndPixelAligned semanticListCheckboxesAndDimming)
  set_tests_properties(F4EnvironmentProfilesPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4SemanticDialogControlsPixelGridTest
    COMMAND F4OperationsQueueTests
      searchMessageStaysInDocumentAndOnlyBlocksTab messageBodyWrapsToGuiWidth
      semanticDialogRowsExpandForNativeControls environmentManagerDialogUsesExpandedRows
      semanticDialogControlsUseWindowFontAndStayPixelAligned
      semanticDialogComboBoxFollowsGoOwnedMenuState)
  set_tests_properties(F4SemanticDialogControlsPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4SettingsCategoryInteractionPixelGridTest
    COMMAND F4OperationsQueueTests settingsResizeKeepsChromeAndScrollsContent adaptiveChoicesAndFilledFields multilineDialogEditor
      settingsDecorationsAndViewportStayPixelAligned settingsRadiosExpandAndStayPixelAligned
      qtUpdateSettingsAndOffer
      fileGroupEditorMatrixAndPinnedPreview fileGroupEditorCombinesAppearanceInRightColumn
      settingsCategoryListSelectsDuringMouseDrag
      settingsListScrollingAndTouch
      settingsCategoryIconsStayPixelAligned)
  set_tests_properties(F4SettingsCategoryInteractionPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  if(WIN32)
    set_property(TEST F4SemanticDialogControlsPixelGridTest F4SettingsCategoryInteractionPixelGridTest APPEND PROPERTY
      ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
  endif()

  qt_add_executable(F4QtChildWindowStackingTests
    tests/F4QtChildWindowStackingTests.cpp)
  set_property(TARGET F4QtChildWindowStackingTests PROPERTY
    QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
  qt_import_plugins(F4QtChildWindowStackingTests NO_DEFAULT)
  target_link_libraries(F4QtChildWindowStackingTests PRIVATE
    Qt6::Quick
    Qt6::QuickPrivate
    Qt6::Test)
  if(F4_QT_STATIC)
    target_sources(F4QtChildWindowStackingTests PRIVATE
      $<TARGET_OBJECTS:F4StaticQtTestPluginImports>)
    target_link_libraries(F4QtChildWindowStackingTests PRIVATE
      Qt6::QOffscreenIntegrationPlugin)
    if(WIN32)
      target_link_libraries(F4QtChildWindowStackingTests PRIVATE
        Qt6::QWindowsIntegrationPlugin Usp10 Rpcrt4)
    endif()
  endif()
  add_test(NAME F4QtChildWindowStackingTest COMMAND F4QtChildWindowStackingTests)
  set_tests_properties(F4QtChildWindowStackingTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic")

  qt_add_executable(F4QtBatchRootOrdersTests
    tests/F4QtBatchRootOrdersTests.cpp)
  # This native scene fixture has no QML; scanning the host directory would
  # import the application's controls and multimedia plugins into it.
  set_property(TARGET F4QtBatchRootOrdersTests PROPERTY
    QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
  qt_import_plugins(F4QtBatchRootOrdersTests NO_DEFAULT)
  target_link_libraries(F4QtBatchRootOrdersTests PRIVATE
    Qt6::Quick
    Qt6::QuickPrivate
    Qt6::Test)
  if(F4_QT_STATIC)
    target_sources(F4QtBatchRootOrdersTests PRIVATE
      $<TARGET_OBJECTS:F4StaticQtTestPluginImports>)
    target_link_libraries(F4QtBatchRootOrdersTests PRIVATE
      Qt6::QOffscreenIntegrationPlugin)
    if(WIN32)
      target_link_libraries(F4QtBatchRootOrdersTests PRIVATE
        Qt6::QWindowsIntegrationPlugin Usp10 Rpcrt4)
    endif()
  endif()
  add_test(NAME F4QtBatchRootOrdersTest COMMAND F4QtBatchRootOrdersTests)
  set_tests_properties(F4QtBatchRootOrdersTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_SCALE_FACTOR=1.75;QT_SCALE_FACTOR_ROUNDING_POLICY=PassThrough")

  qt_add_executable(F4QtQmlSignalMaskTests
    tests/F4QtQmlSignalMaskTests.cpp
    tests/QmlSignalSource.h)
  # The fixture registers its two QML types directly and uses QCoreApplication.
  set_property(TARGET F4QtQmlSignalMaskTests PROPERTY
    QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
  qt_import_plugins(F4QtQmlSignalMaskTests NO_DEFAULT)
  target_link_libraries(F4QtQmlSignalMaskTests PRIVATE
    Qt6::QuickPrivate
    Qt6::QmlMeta
    Qt6::Test)
  add_test(NAME F4QtQmlSignalMaskTest COMMAND F4QtQmlSignalMaskTests)

  qt_add_executable(F4QtCurvePreprocessTests
    tests/F4QtCurvePreprocessTests.cpp)
  # The Qt 6.11 private stroke material header concatenates QStringView values.
  target_compile_definitions(F4QtCurvePreprocessTests PRIVATE QT_USE_QSTRINGBUILDER)
  # This native scene fixture has no QML; scanning the host directory would
  # import the application's controls and multimedia plugins into it.
  set_property(TARGET F4QtCurvePreprocessTests PROPERTY
    QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
  qt_import_plugins(F4QtCurvePreprocessTests NO_DEFAULT)
  target_link_libraries(F4QtCurvePreprocessTests PRIVATE
    Qt6::Quick
    Qt6::QuickPrivate
    Qt6::Test)
  if(F4_QT_STATIC)
    target_sources(F4QtCurvePreprocessTests PRIVATE
      $<TARGET_OBJECTS:F4StaticQtTestPluginImports>)
    target_link_libraries(F4QtCurvePreprocessTests PRIVATE
      Qt6::QOffscreenIntegrationPlugin)
    if(WIN32)
      target_link_libraries(F4QtCurvePreprocessTests PRIVATE
        Qt6::QWindowsIntegrationPlugin Usp10 Rpcrt4)
    endif()
  endif()
  add_test(NAME F4QtCurvePreprocessTest COMMAND F4QtCurvePreprocessTests)
  set_tests_properties(F4QtCurvePreprocessTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic;QT_SCALE_FACTOR=1.75;QT_SCALE_FACTOR_ROUNDING_POLICY=PassThrough")

  add_executable(F4QuickViewSurfaceTests
    tests/F4QuickViewSurfaceTests.cpp
    src/WindowGeometryPersistence.h
    src/WindowGeometryPersistence.cpp
    src/F4IconProvider.h
    src/F4IconProvider.cpp
    tests/TestExtUiStateController.h
    tests/TestExtUiStateController.cpp
    src/DummyQWK.h
    src/F4PanelPreferences.h
    src/F4QuickViewPreferences.h
    src/F4TextRenderingPolicy.h
    src/F4TextRenderingPolicy.cpp
    src/ShellStateStore.h
    src/ShellStateStore.cpp
    src/ExtUiStateStores.h
    src/ExtUiStateStores.cpp
  )
  if(MSVC)
    # The combined QtTest surface suite exceeds the standard COFF section limit.
    set_property(SOURCE tests/F4QuickViewSurfaceTests.cpp APPEND PROPERTY COMPILE_OPTIONS /bigobj)
  endif()
  target_include_directories(F4QuickViewSurfaceTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  qt6_add_resources(F4QuickViewSurfaceTests f4_quick_view_surface_test_qml
    PREFIX "/F4QtHost"
    FILES
      ${F4_HOST_TEST_QML_FILES}
      tests/TestGalleryPanel.qml
  )
  f4_add_icon_test_resources(F4QuickViewSurfaceTests)
  target_link_libraries(F4QuickViewSurfaceTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::GuiPrivate
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Svg
    Qt6::Test
    ZoinGallery::Qml
  )
  if(APPLE)
    target_sources(F4QuickViewSurfaceTests PRIVATE
      "${F4_ZOINGALLERY_SOURCE_DIR}/tests/MacHdrWindowCapture.mm")
    target_include_directories(F4QuickViewSurfaceTests PRIVATE
      "${F4_ZOINGALLERY_SOURCE_DIR}/tests")
    target_link_libraries(F4QuickViewSurfaceTests PRIVATE Qt6::CorePrivate
      "-framework AppKit" "-framework CoreGraphics" "-framework ImageIO" "-framework ScreenCaptureKit")
    add_test(NAME F4MacHdrPhotoAtRestTest
      COMMAND F4QuickViewSurfaceTests galleryHdrPhotoKeepsHighlightsAtRest)
    add_test(NAME F4MacHdrPhotoPrefetchTest
      COMMAND F4QuickViewSurfaceTests galleryAdjacentHdrPhotosUsePreparedTexturesOnKeyPress)
    add_test(NAME F4MacHdrPhotoNavigationTest
      COMMAND F4QuickViewSurfaceTests galleryPhotoNavigationPresentsHdrOnItsFirstFrame
        galleryHdrPhotoKeepsOutgoingFrameUntilReplacementIsReady)
    set_tests_properties(F4MacHdrPhotoAtRestTest F4MacHdrPhotoPrefetchTest F4MacHdrPhotoNavigationTest PROPERTIES
      LABELS "native-macos;gpu"
      SKIP_REGULAR_EXPRESSION "SKIP .*gallery((Adjacent)?HdrPhoto|PhotoNavigation)"
      ENVIRONMENT "QT_QPA_PLATFORM=cocoa;QT_QUICK_BACKEND=rhi;QSG_RHI_BACKEND=metal;QSG_RENDER_LOOP=threaded;ZOIN_TEST_NATIVE_RENDERER=1;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH};QML_IMPORT_PATH=${F4_HOST_TEST_QML_PATH}")
  endif()
  f4_link_static_zoingallery_plugin(F4QuickViewSurfaceTests)
  f4_link_static_test_platform(F4QuickViewSurfaceTests TRUE)
  f4_link_static_test_qml_plugins(F4QuickViewSurfaceTests)
  f4_link_static_test_image_plugins(F4QuickViewSurfaceTests)
  if(F4_QT_USES_FFMPEG_BACKEND)
    target_compile_definitions(F4QuickViewSurfaceTests PRIVATE
      F4_QT_HAS_MULTIMEDIA_QML=1)
    add_test(NAME F4GalleryVideoControlsPixelGridTest
      COMMAND F4QuickViewSurfaceTests
        galleryVideoControlsStayOnPhysicalPixelGridAt175Percent focusedVideoSeekSurvivesShellRefresh)
    set_tests_properties(F4GalleryVideoControlsPixelGridTest PROPERTIES
      ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV};F4_GALLERY_VIDEO_CONTROLS_CAPTURE=${CMAKE_BINARY_DIR}/.diagnostics/gallery-video-controls-175.png")
  endif()
  add_test(NAME F4QuickViewSurfaceTest COMMAND F4QuickViewSurfaceTests)
  add_test(NAME F4DetailsFileIconPixelGridTest
    COMMAND F4QuickViewSurfaceTests rightPanelFileIconsKeepNativeRasterAt175Percent)
  set_tests_properties(F4DetailsFileIconPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}")
  # The aggregate includes regressions whose contract requires DPR 1.75.
  set_tests_properties(F4QuickViewSurfaceTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4GalleryVideoSettingsPixelGridTest
    COMMAND F4QuickViewSurfaceTests nativeSettingsPagePreservesConfigurator)
  set_tests_properties(F4GalleryVideoSettingsPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV};F4_GALLERY_SETTINGS_CAPTURE=${CMAKE_BINARY_DIR}/.diagnostics/gallery-video-settings-175.png")
  add_test(NAME F4QuickViewIconPixelGridTest
    COMMAND F4QuickViewSurfaceTests chromeIconsUseMatchingPhysicalTargetSizes
      panelIconsFollowLiveDpiChanges workspaceOverflowButtonsAndActiveReveal)
  set_tests_properties(F4QuickViewIconPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewThumbnailsTogglePixelGridTest
    COMMAND F4QuickViewSurfaceTests
      rendererThumbnailsToggleMatchesMenuAndPersistsPerSide)
  set_tests_properties(F4QuickViewThumbnailsTogglePixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4PanelStatusOverlayTest COMMAND F4QuickViewSurfaceTests
    panelStatusFitsLongestRowWithoutWrapping
    branchParentFollowsVisualCursorAt175Percent
    liveSelectionStatusUsesCompactPatches
    panelStatusLeavesStayOnPhysicalPixelGrid
    panelFileInfoSettingKeepsStatusOverlayAndContentGeometry
    fastFindOverlayIsIndependentFromPanelFooter
    fastFindOverlayAvoidsStatusAndStaysPixelAligned)
  set_tests_properties(F4PanelStatusOverlayTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4KeyBarPixelGridTest
    COMMAND F4QuickViewSurfaceTests
      packedPopupShortcutRowAt175Percent
      popupMenuMnemonicsStayOnMenuRows
      panelDropdownsPreserveFocusAndFunctionBar
      focusedFilterFieldsKeepTheirEditingKeysOffThePopupBar
      functionBarSameCountUpdatesPreserveDelegates
      functionBarLeavesStaySharpAndThemeLiveAt175Percent)
  set_tests_properties(F4KeyBarPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  if(WIN32)
    set_property(TEST F4KeyBarPixelGridTest APPEND PROPERTY
      ENVIRONMENT "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
  endif()
  add_test(NAME F4ViewerWorkspaceChromeTest
    COMMAND F4QuickViewSurfaceTests expandedViewerKeepsWorkspaceChromeAccessible)
  set_tests_properties(F4ViewerWorkspaceChromeTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewPanelDriveButtonTest
    COMMAND F4QuickViewSurfaceTests
      panelDriveButtonUsesPathIconAndRequestsDriveMenu)
  set_tests_properties(F4QuickViewPanelDriveButtonTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewDriveMenuIconsTest
    COMMAND F4QuickViewSurfaceTests
      driveMenuIconsUseSemanticModelAndLiveTheme)
  set_tests_properties(F4QuickViewDriveMenuIconsTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4RendererFileFieldChoicePixelGridTest
    COMMAND F4QuickViewSurfaceTests
      rendererFileFieldChoiceLeavesStayOnPhysicalPixelGridAt175Percent
      detailsHeaderUsesSortMenuAndToolbarIcon
      sortMenuLeavesStayOnPhysicalPixelGrid)
  set_tests_properties(F4RendererFileFieldChoicePixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4FileFieldEditorsPixelGridTest
    COMMAND F4QuickViewSurfaceTests
      fileFieldEditorsStayOnPhysicalPixelGridAt175Percent)
  set_tests_properties(F4FileFieldEditorsPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewNestedMenuPixelGridTest
    COMMAND F4QuickViewSurfaceTests
      nestedMenuAnchorsHeadersTagsAndChevronsOnPhysicalPixels
      nestedMenuHoverUsesDelayedSubmenuAction
      menuIndicatorColumnsAndActivePanel
      appIconMenuUsesSemanticCategoriesAndCommands)
  set_tests_properties(F4QuickViewNestedMenuPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewNestedMenuHoverTest
    COMMAND F4QuickViewSurfaceTests nestedMenuHoverUsesDelayedSubmenuAction)
  set_tests_properties(F4QuickViewNestedMenuHoverTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_TEST_ENV}"
  )
  add_test(NAME F4QuickViewTextPixelGridTest
    COMMAND F4QuickViewSurfaceTests
      workspaceTabTextParentsStayOnPhysicalPixelGrid workspaceTabContextMenu workspaceTabHoverTiming)
  set_tests_properties(F4QuickViewTextPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4NativeFontPolicyPixelGridTest
    COMMAND F4QuickViewSurfaceTests
      nativeFontRolesUsePlatformDefaultsAt175Percent
      guiFontDefaultsAndResetFollowSystemSizes
      guiFontsLinkPersistAndPreview)
  set_tests_properties(F4NativeFontPolicyPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewWorktreeBranchTitleTest
    COMMAND F4QuickViewSurfaceTests worktreeBranchAppearsCenteredInTitleBar)
  set_tests_properties(F4QuickViewWorktreeBranchTitleTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewPathBreadcrumbPixelGridTest
    COMMAND F4QuickViewSurfaceTests
      pathBreadcrumbTextStaysFixedWhenNavigatingDeeper)
  set_tests_properties(F4QuickViewPathBreadcrumbPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4NativeSettingsPixelGridTest
    COMMAND F4QuickViewSurfaceTests nativeSettingsPagePreservesConfigurator)
  set_tests_properties(F4NativeSettingsPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../.."
  )
  add_test(NAME F4GalleryCellPaddingPixelGridTest
    COMMAND F4QuickViewSurfaceTests galleryCellPaddingTitleBarControlIsLiveAndPersisted)
  set_tests_properties(F4GalleryCellPaddingPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4AttributesTimePixelGridTest
    COMMAND F4QuickViewSurfaceTests attributesModificationTimeRowAt175Percent)
  set_tests_properties(F4AttributesTimePixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}")
  if(APPLE)
    add_test(NAME F4MacHdrInfoPixelGridTest
      COMMAND F4QuickViewSurfaceTests galleryViewerHdrInfoStaysOnPhysicalPixelGridAt175Percent)
    set_tests_properties(F4MacHdrInfoPixelGridTest PROPERTIES
      ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
      SKIP_REGULAR_EXPRESSION "SKIP .*galleryViewerHdrInfo")
  endif()
  add_test(NAME F4DialogSeparatorsPixelGridTest
    COMMAND F4QuickViewSurfaceTests dialogSeparatorsRenderOnPhysicalPixels)
  set_tests_properties(F4DialogSeparatorsPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewIconSetSettingsTest
    COMMAND F4QuickViewSurfaceTests themeDialogIconSetControlIsLiveAndPersisted)
  set_tests_properties(F4QuickViewIconSetSettingsTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )
  add_test(NAME F4QuickViewThemeDialogPixelGridTest
    COMMAND F4QuickViewSurfaceTests
      themeDialogControlsStayOnPhysicalPixelGridAt175Percent)
  set_tests_properties(F4QuickViewThemeDialogPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV}"
  )

  add_executable(QtShellControllerTests
    tests/QtShellControllerTests.cpp
    src/QtShellController.h
    src/QtShellController.cpp
    src/QtShellControllerFrameApply.h
    src/QtShellControllerFrameApply.cpp
    src/QtShellControllerSceneFrames.cpp
    src/QtShellControllerPanelFrames.cpp
    src/QtShellControllerFrameTrace.cpp
    src/QtShellControllerStateStores.cpp
    src/ExtUiProtocol.h
    src/ExtUiProtocol.cpp
    src/ExtUiMessageDecoder.h
    src/ExtUiMessageDecoder.cpp
    src/ExtUiSceneReducer.h
    src/ExtUiSceneReducer.cpp
    src/ExtUiScenePatchReducer.cpp
    src/ExtUiSnapshotReducer.cpp
    src/ExtUiTransport.h
    src/ExtUiTransport.cpp
    src/ShellStateStore.h
    src/ShellStateStore.cpp
    src/ExtUiStateStores.h
    src/ExtUiStateStores.cpp
  )
  target_include_directories(QtShellControllerTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(QtShellControllerTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Test
  )
  target_compile_definitions(QtShellControllerTests PRIVATE
    F4_QT_HOST_TEST_EXECUTABLE="$<TARGET_FILE:f4-qt-host>"
    F4_QT_HOST_BUILD_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}"
    F4_EXTUI_REDUCER_TEST_HARNESS=1
  )

  # Conan's CMakeDeps generator represents shared package components with an
  # INTERFACE facade which links an internal imported dylib target. Such a
  # facade has no TARGET_FILE_DIR of its own. The built host already carries
  # the required rpaths on these configurations, so leave the optional test
  # PATH hint empty instead of evaluating an invalid generator expression.
  function(f4_test_runtime_directory out_variable target)
    get_target_property(target_type ${target} TYPE)
    if(target_type STREQUAL "INTERFACE_LIBRARY")
      set(${out_variable} "" PARENT_SCOPE)
    else()
      set(${out_variable} "$<TARGET_FILE_DIR:${target}>" PARENT_SCOPE)
    endif()
  endfunction()
  if(F4_QT_STATIC)
    target_compile_definitions(QtShellControllerTests PRIVATE
      F4_QT_RUNTIME_DIRECTORY=""
    )
  else()
    f4_test_runtime_directory(F4_QT_CORE_RUNTIME_DIRECTORY Qt6::Core)
    target_compile_definitions(QtShellControllerTests PRIVATE
      F4_QT_RUNTIME_DIRECTORY="${F4_QT_CORE_RUNTIME_DIRECTORY}"
    )
  endif()
  if(USE_QWK)
    f4_test_runtime_directory(F4_QWK_RUNTIME_DIRECTORY QWindowKit::Quick)
    target_compile_definitions(QtShellControllerTests PRIVATE
      F4_QWK_RUNTIME_DIRECTORY="${F4_QWK_RUNTIME_DIRECTORY}"
    )
  endif()
  if(TARGET libraw::libraw_)
    f4_test_runtime_directory(F4_LIBRAW_RUNTIME_DIRECTORY libraw::libraw_)
    target_compile_definitions(QtShellControllerTests PRIVATE
      F4_LIBRAW_RUNTIME_DIRECTORY="${F4_LIBRAW_RUNTIME_DIRECTORY}"
    )
  endif()
  add_dependencies(QtShellControllerTests f4-qt-host)
  if(TARGET msgpack-cxx)
    target_link_libraries(QtShellControllerTests PRIVATE msgpack-cxx)
  elseif(TARGET msgpack-cxx::msgpack-cxx)
    target_link_libraries(QtShellControllerTests PRIVATE msgpack-cxx::msgpack-cxx)
  endif()
  add_test(NAME QtShellControllerTest COMMAND QtShellControllerTests)

  # Compiles the controller through its real production branch (without the
  # legacy reducer-test oracle) and proves that independent v4 streams never
  # assemble or retain a complete application scene.
  add_executable(QtShellControllerProductionTests
    tests/QtShellControllerProductionTests.cpp
    src/QtShellController.h
    src/QtShellController.cpp
    src/QtShellControllerFrameApply.h
    src/QtShellControllerFrameApply.cpp
    src/QtShellControllerSceneFrames.cpp
    src/QtShellControllerPanelFrames.cpp
    src/QtShellControllerFrameTrace.cpp
    src/QtShellControllerStateStores.cpp
    src/ExtUiProtocol.h
    src/ExtUiProtocol.cpp
    src/ExtUiMessageDecoder.h
    src/ExtUiMessageDecoder.cpp
    src/ExtUiSceneReducer.h
    src/ExtUiSceneReducer.cpp
    src/ExtUiScenePatchReducer.cpp
    src/ExtUiSnapshotReducer.cpp
    src/ExtUiTransport.h
    src/ExtUiTransport.cpp
    src/ShellStateStore.h
    src/ShellStateStore.cpp
    src/ExtUiStateStores.h
    src/ExtUiStateStores.cpp
  )
  target_include_directories(QtShellControllerProductionTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_compile_definitions(QtShellControllerProductionTests PRIVATE
    F4_EXTUI_PRODUCTION_TESTING=1
  )
  target_link_libraries(QtShellControllerProductionTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Test
  )
  if(TARGET msgpack-cxx)
    target_link_libraries(QtShellControllerProductionTests PRIVATE msgpack-cxx)
  elseif(TARGET msgpack-cxx::msgpack-cxx)
    target_link_libraries(QtShellControllerProductionTests PRIVATE
      msgpack-cxx::msgpack-cxx)
  endif()
  add_test(NAME QtShellControllerProductionTest
    COMMAND QtShellControllerProductionTests)

  add_executable(QtMediaClientTests
    tests/QtMediaClientTests.cpp
    src/F4DirectoryPreviewProvider.cpp
    src/QtMediaClient.h
    src/QtMediaClient.cpp
    src/QtMediaClientWire.h
    src/QtMediaClientWire.cpp
    src/QtShellController.h
    src/QtShellController.cpp
    src/QtShellControllerFrameApply.h
    src/QtShellControllerFrameApply.cpp
    src/QtShellControllerSceneFrames.cpp
    src/QtShellControllerPanelFrames.cpp
    src/QtShellControllerFrameTrace.cpp
    src/QtShellControllerStateStores.cpp
    src/ExtUiProtocol.h
    src/ExtUiProtocol.cpp
    src/ExtUiMessageDecoder.h
    src/ExtUiMessageDecoder.cpp
    src/ExtUiSceneReducer.h
    src/ExtUiSceneReducer.cpp
    src/ExtUiScenePatchReducer.cpp
    src/ExtUiSnapshotReducer.cpp
    src/ExtUiTransport.h
    src/ExtUiTransport.cpp
    src/ShellStateStore.h
    src/ShellStateStore.cpp
    src/ExtUiStateStores.h
    src/ExtUiStateStores.cpp
  )
  target_include_directories(QtMediaClientTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_compile_definitions(QtMediaClientTests PRIVATE
    F4_MEDIA_CLIENT_TESTING=1
  )
  target_link_libraries(QtMediaClientTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Test
    ZoinGallery::Core
  )
  if(TARGET msgpack-cxx)
    target_link_libraries(QtMediaClientTests PRIVATE msgpack-cxx)
  elseif(TARGET msgpack-cxx::msgpack-cxx)
    target_link_libraries(QtMediaClientTests PRIVATE msgpack-cxx::msgpack-cxx)
  endif()
  add_test(NAME QtMediaClientTest COMMAND QtMediaClientTests)

  add_executable(WindowGeometryPersistenceTests
    tests/WindowGeometryPersistenceTests.cpp
    src/WindowGeometryPersistence.h
    src/WindowGeometryPersistence.cpp
  )
  target_include_directories(WindowGeometryPersistenceTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
  )
  target_link_libraries(WindowGeometryPersistenceTests PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Test
  )
  f4_link_static_test_platform(WindowGeometryPersistenceTests)
  add_test(NAME WindowGeometryPersistenceTest
    COMMAND WindowGeometryPersistenceTests)
  set_tests_properties(WindowGeometryPersistenceTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH}"
  )

  add_executable(F4GalleryBridgeTests
    tests/F4GalleryBridgeTests.cpp
    src/F4PackageIconProvider.cpp
    src/F4PackageIconProvider.h
    src/QtMediaClient.h
    src/QtMediaClient.cpp
    src/QtMediaClientWire.h
    src/QtMediaClientWire.cpp
    src/F4ImageSourceProvider.h
    src/F4ImageSourceProvider.cpp
    src/F4DirectoryPreviewProvider.cpp
    src/F4GalleryBridge.h
    $<$<PLATFORM_ID:Darwin>:${CMAKE_CURRENT_SOURCE_DIR}/src/MacVirtualFileDrag.mm>
    src/F4GalleryBridgeDragDrop.cpp
    src/F4GalleryBridgeFileMenu.cpp
    src/F4GalleryBridge.cpp
    src/F4GalleryBridgeFileFields.cpp
    src/F4GalleryBridgeSceneSync.cpp
    src/F4GalleryBridgeCatalogAppend.cpp
    src/F4GalleryBridgePanelState.cpp
    src/F4GalleryBridgeBenchmark.cpp
    src/F4GalleryBridgeCatalog.cpp
    src/F4GalleryBridgePanelSync.cpp
    src/F4GalleryBridgeQuickView.cpp
    src/F4QuickViewPreferences.h
    src/F4PanelPreferences.h
    src/F4GalleryBridgeIntents.cpp
    src/F4GalleryBridgeProtocol.cpp
    src/F4GalleryBridgeRowsResponse.cpp
    src/F4GalleryBridgeGroupPage.cpp
    src/F4GalleryBridgeMetadataResponse.cpp
    src/PanelCatalogModel.h
    src/PanelCatalogModel.cpp
    src/PanelSessionRegistry.h
    src/PanelSessionRegistry.cpp
    src/PanelIntentController.h
    src/PanelIntentController.cpp
    src/ViewerCoordinator.h
    src/ViewerCoordinator.cpp
    src/F4IconProvider.h
    src/F4IconProvider.cpp
  )
  target_include_directories(F4GalleryBridgeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  f4_add_icon_test_resources(F4GalleryBridgeTests)
  target_link_libraries(F4GalleryBridgeTests PRIVATE
    "$<$<PLATFORM_ID:Darwin>:-framework UniformTypeIdentifiers>"
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Network
    Qt6::Svg
    Qt6::Test
  )
  qt6_add_resources(F4GalleryBridgeTests f4_gallery_bridge_test_qml
    PREFIX "/F4QtHost"
    FILES
	  qml/F4ToolTip.qml
      qml/GalleryPanelHost.qml
      qml/GalleryPanelHostAdapter.qml
      qml/GalleryPanelInputRouter.qml
      qml/ViewerKeys.js
      qml/GalleryViewerHost.qml
  )
  target_link_libraries(F4GalleryBridgeTests PRIVATE
    ZoinGallery::Core
    ZoinGallery::Qml
  )
  if(TARGET msgpack-cxx)
    target_link_libraries(F4GalleryBridgeTests PRIVATE msgpack-cxx)
  elseif(TARGET msgpack-cxx::msgpack-cxx)
    target_link_libraries(F4GalleryBridgeTests PRIVATE msgpack-cxx::msgpack-cxx)
  endif()
  f4_link_static_zoingallery_plugin(F4GalleryBridgeTests)
  f4_link_static_test_platform(F4GalleryBridgeTests)
  f4_link_static_test_qml_plugins(F4GalleryBridgeTests)
  add_test(NAME F4GalleryBridgeTest COMMAND F4GalleryBridgeTests)
  add_test(NAME F4NativeIconFallbackPixelGridTest COMMAND F4GalleryBridgeTests
    nativeFileIconsSurviveFailedThumbnail)
  set_tests_properties(F4NativeIconFallbackPixelGridTest PROPERTIES
    ENVIRONMENT "${F4_HOST_QML_DPR_TEST_ENV};QT_QUICK_BACKEND=software")
  add_test(NAME F4GalleryMixedDpiPixelTest COMMAND F4GalleryBridgeTests
    panelIconsKeepNativeRasterAtMixedDpi)
  set_tests_properties(F4GalleryMixedDpiPixelTest PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen:configfile=tests/data/mixed-dpi-screens.json;QT_SCALE_FACTOR=1;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic"
  )
  set_tests_properties(F4GalleryBridgeTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH};QML_IMPORT_PATH=${ZoinGallery_QML_IMPORT_PATH}"
  )

  add_executable(F4GalleryPointerTests
    tests/F4GalleryPointerTests.cpp
    src/QtMediaClient.h
    src/QtMediaClient.cpp
    src/QtMediaClientWire.h
    src/QtMediaClientWire.cpp
    src/F4ImageSourceProvider.h
    src/F4ImageSourceProvider.cpp
    src/F4DirectoryPreviewProvider.cpp
    src/F4GalleryBridge.h
    $<$<PLATFORM_ID:Darwin>:${CMAKE_CURRENT_SOURCE_DIR}/src/MacVirtualFileDrag.mm>
    src/F4GalleryBridgeDragDrop.cpp
    src/F4GalleryBridgeFileMenu.cpp
    src/F4GalleryBridge.cpp
    src/F4GalleryBridgeFileFields.cpp
    src/F4GalleryBridgeSceneSync.cpp
    src/F4GalleryBridgeCatalogAppend.cpp
    src/F4GalleryBridgePanelState.cpp
    src/F4GalleryBridgeBenchmark.cpp
    src/F4GalleryBridgeCatalog.cpp
    src/F4GalleryBridgePanelSync.cpp
    src/F4GalleryBridgeQuickView.cpp
    src/F4QuickViewPreferences.h
    src/F4PanelPreferences.h
    src/F4GalleryBridgeIntents.cpp
    src/F4GalleryBridgeProtocol.cpp
    src/F4GalleryBridgeRowsResponse.cpp
    src/F4GalleryBridgeGroupPage.cpp
    src/F4GalleryBridgeMetadataResponse.cpp
    src/PanelCatalogModel.h
    src/PanelCatalogModel.cpp
    src/PanelSessionRegistry.h
    src/PanelSessionRegistry.cpp
    src/PanelIntentController.h
    src/PanelIntentController.cpp
    src/ViewerCoordinator.h
    src/ViewerCoordinator.cpp
    src/F4IconProvider.h
    src/F4IconProvider.cpp
    src/VtuiGridItem.h
    src/VtuiGridItem.cpp
    src/QtShellController.h
    src/QtShellController.cpp
    src/QtShellControllerFrameApply.h
    src/QtShellControllerFrameApply.cpp
    src/QtShellControllerSceneFrames.cpp
    src/QtShellControllerPanelFrames.cpp
    src/QtShellControllerFrameTrace.cpp
    src/QtShellControllerStateStores.cpp
    src/ExtUiProtocol.h
    src/ExtUiProtocol.cpp
    src/ExtUiMessageDecoder.h
    src/ExtUiMessageDecoder.cpp
    src/ExtUiSceneReducer.h
    src/ExtUiSceneReducer.cpp
    src/ExtUiScenePatchReducer.cpp
    src/ExtUiSnapshotReducer.cpp
    src/ExtUiTransport.h
    src/ExtUiTransport.cpp
    src/ShellStateStore.h
    src/ShellStateStore.cpp
    src/ExtUiStateStores.h
    src/ExtUiStateStores.cpp
  )
  target_include_directories(F4GalleryPointerTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  f4_add_icon_test_resources(F4GalleryPointerTests)
  qt6_add_resources(F4GalleryPointerTests f4_gallery_pointer_test_qml
    PREFIX "/F4QtHost"
    FILES
	  qml/F4ToolTip.qml
      qml/QuickViewController.qml
      qml/GalleryPanelHost.qml
      qml/GalleryPanelHostAdapter.qml
      qml/GalleryPanelInputRouter.qml
      qml/ViewerKeys.js
      qml/GalleryViewerHost.qml
  )
  target_link_libraries(F4GalleryPointerTests PRIVATE
    "$<$<PLATFORM_ID:Darwin>:-framework UniformTypeIdentifiers>"
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Network
    Qt6::Svg
    Qt6::Test
    ZoinGallery::Core
    ZoinGallery::Qml
  )
  f4_link_static_zoingallery_plugin(F4GalleryPointerTests)
  f4_link_static_test_platform(F4GalleryPointerTests)
  f4_link_static_test_qml_plugins(F4GalleryPointerTests)
  f4_link_static_test_image_plugins(F4GalleryPointerTests)
  if(TARGET msgpack-cxx)
    target_link_libraries(F4GalleryPointerTests PRIVATE msgpack-cxx)
  elseif(TARGET msgpack-cxx::msgpack-cxx)
    target_link_libraries(F4GalleryPointerTests PRIVATE msgpack-cxx::msgpack-cxx)
  endif()
  add_test(NAME F4GalleryPointerTest COMMAND F4GalleryPointerTests)
  set_tests_properties(F4GalleryPointerTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH};QML_IMPORT_PATH=${ZoinGallery_QML_IMPORT_PATH}"
  )
  add_test(NAME F4FileMenuHoldDpr175Test COMMAND F4GalleryPointerTests fileContextMenuHold)
  add_test(NAME F4FileMenuAnchorDpr175Test COMMAND F4QuickViewSurfaceTests standaloneMenuTitleLeavesStaySharpAt175Percent)
  set_tests_properties(F4FileMenuHoldDpr175Test F4FileMenuAnchorDpr175Test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_SCALE_FACTOR=1.75;QT_SCALE_FACTOR_ROUNDING_POLICY=PassThrough;QT_QUICK_CONTROLS_STYLE=Basic;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH};QML_IMPORT_PATH=${ZoinGallery_QML_IMPORT_PATH}"
  )
  add_test(NAME F4GalleryPreviewResizeDpr175Test COMMAND F4GalleryPointerTests
    iconsArtworkFillsSlotAfterLargeRasterArrives
    galleryEntryPreviewRetainsOnlySameEntryDuringAsyncResize
    compactThumbnailRetainsSameEntryDuringAsyncResize)
  set_tests_properties(F4GalleryPreviewResizeDpr175Test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=software;QT_SCALE_FACTOR=1.75;QT_SCALE_FACTOR_ROUNDING_POLICY=PassThrough;QT_QUICK_CONTROLS_STYLE=Basic;QT_PLUGIN_PATH=${F4_HOST_QT_PLUGIN_PATH};QML_IMPORT_PATH=${ZoinGallery_QML_IMPORT_PATH}"
  )
endif()

if(BUILD_TESTING)
  foreach(target IN ITEMS F4DocumentSurfaceTests F4OperationsQueueTests F4QuickViewSurfaceTests)
    target_sources(${target} PRIVATE src/SemanticChildrenModel.h src/SemanticChildrenModel.cpp src/SemanticOverlayModel.h src/SemanticOverlayModel.cpp
      src/MarkdownDocument.h src/MarkdownDocument.cpp src/MarkdownCode.cpp
      src/OfficeCanvas.h src/OfficeCanvas.cpp
      src/ScenePixelAlignment.h src/ScenePixelAlignment.cpp
      src/WindowScreen.h
      tests/SemanticPresentationTypes.cpp)
    target_link_libraries(${target} PRIVATE Qt6::Concurrent Qt6::QuickPrivate)
    if(F4_ENABLE_PDF)
      target_link_libraries(${target} PRIVATE Qt6::Pdf)
    endif()
  endforeach()
endif()
