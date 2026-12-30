from conan import ConanFile
from conan.errors import ConanInvalidConfiguration
from conan.tools.cmake import CMakeDeps, CMakeToolchain
from conan.tools.files import copy, save
from conan.tools.scm import Version
import os
import textwrap


class F4QtHostConan(ConanFile):
    settings = "os", "compiler", "build_type", "arch"
    options = {
        "with_pdf": [True, False],
        "with_video_thumbnails": [True, False],
        "with_ffmpeg_backend": [True, False],
    }
    default_options = {
        "with_pdf": True,
        "with_video_thumbnails": False,
        "with_ffmpeg_backend": False,
        "qt/*:shared": True,
        "libyuv/*:with_jpeg": False,
        "qt/*:qtdeclarative": True,
        "qt/*:qtsvg": True,
        "qt/*:qtmultimedia": True,
        "qt/*:qtshadertools": True,
        # The portable host excludes Qt's TLS plugin and does not make
        # network requests.  Disable OpenSSL so the static Windows package
        # stays self-contained without pulling a large crypto toolchain.
        "qt/*:openssl": False,
        "qt/*:with_libjpeg": "libjpeg-turbo",
        "qt/*:with_pq": False,
        "qt/*:with_odbc": False,
        "msgpack-cxx/*:use_boost": False,
        # HarfBuzz does not need GLib on Windows; disabling this integration
        # avoids the legacy gettext/GLib toolchain that is not MSVC portable.
        "harfbuzz/*:with_glib": False,
        "libtiff/*:jpeg": "libjpeg-turbo",
        "libraw/*:shared": True,
        "libraw/*:with_jpeg": "libjpeg-turbo",
        "libwebp/*:shared": False,
        "libjpeg-turbo/*:shared": False,
        "jasper/*:with_libjpeg": "libjpeg-turbo",
        "ffmpeg/*:shared": False,
        "ffmpeg/*:with_ssl": False,
        "ffmpeg/*:with_programs": False,
        # Qt only consumes decoder libraries. Avoid pulling optional encoder
        # stacks (and their GPL/size-heavy transitive graph) into the host.
        "ffmpeg/*:with_libx264": False,
        "ffmpeg/*:with_libx265": False,
        "ffmpeg/*:with_libfdk_aac": False,
        "ffmpeg/*:with_libsvtav1": False,
        "ffmpeg/*:with_libaom": False,
        # Keep the codec set broad without requiring a separate dav1d source
        # download; FFmpeg still retains its native AV1 decoder.
        "ffmpeg/*:with_libdav1d": False,
        "ffmpeg/*:with_openh264": False,
        "ffmpeg/*:with_libwebp": False,
    }

    def configure(self):
        if self.options.with_pdf:
            self.options["qt/*"].with_pdf = True
        video_thumbnails = bool(self.options.with_video_thumbnails)
        if not video_thumbnails:
            self.options.with_ffmpeg_backend = False
        self.options["qt/*"].qtmultimedia = video_thumbnails
        # ci/patch-qt-recipe.sh adds this option to ConanCenter's Qt recipe.
        # Keep the consumer option and Qt's own backend selection coupled so a
        # video-enabled graph cannot accidentally use Qt Multimedia without
        # the FFmpeg implementation.
        self.options["qt/*"].with_ffmpeg = bool(
            video_thumbnails and self.options.with_ffmpeg_backend
        )

    def requirements(self):
        self.requires("qt/6.11.1")
        if (self.options.with_video_thumbnails and
                self.options.with_ffmpeg_backend):
            # Match the platform-specific recipe selected by Qt's own
            # Multimedia requirement so Conan resolves one FFmpeg reference
            # throughout the dependency graph.
            if self.settings.os == "Macos":
                ffmpeg_reference = "ffmpeg/7.1.5@f4/macos"
            elif self.settings.os == "Windows":
                ffmpeg_reference = "ffmpeg/7.1.5@f4/windows"
            else:
                ffmpeg_reference = "ffmpeg/7.1.5"
            self.requires(ffmpeg_reference)
        self.requires("msgpack-cxx/7.0.0")
        # ZoinGallery is built from the pinned Git submodule. Keep its native
        # dependencies in this single Conan graph so the host and module share
        # one Qt runtime and one deployment ABI.
        # harfbuzz/8.3.0 still pins freetype/2.13.2 while Qt exposes a
        # compatible version range that otherwise resolves to 2.13.3. Keep
        # the graph deterministic until Conan Center removes that mismatch.
        self.requires("freetype/2.13.2", override=True)
        # freetype/2.13.2 accepts brotli >=1.1.1, while Qt 6.11.1 still
        # pins brotli/1.1.0. Resolve the compatible version at this graph
        # root so Conan does not reject the otherwise valid dependency set.
        self.requires("brotli/1.1.1", override=True, force=True)
        self.requires("libtiff/4.7.0")
        self.requires("libraw/0.21.3")
        self.requires("libpng/1.6.45")
        # ZoinGallery uses the current WebP API directly. Keep libwebp as a
        # direct requirement so Conan generates its CMake package-folder
        # variable and the submodule can locate webp/decode.h. libtiff still
        # declares an older compatible WebP requirement transitively; this
        # direct requirement selects the intended ABI for both link modes.
        self.requires("libwebp/1.6.0")
        self.requires("libheif/1.20.1")
        self.requires("libavif/1.4.1")
        self.requires("f4-psd/6.21.0")
        self.requires("libjpeg-turbo/3.0.2", override=True)
        self.requires("jasper/4.2.0", override=True)
        # The already-published portable Qt/FFmpeg graph was built against
        # zlib/1.3.2. Conan Center's current Qt dependency range resolves to
        # zlib/1.4 in a cold cache, changing the package IDs of Qt and most of
        # its multimedia/font/image dependency graph. Keep release jobs on
        # the audited graph until that complete graph is intentionally rebuilt.
        self.requires("zlib/1.3.2", override=True, force=True)

    def build_requirements(self):
        # Windows ARM is cross-compiled by the x64 GitHub runner. Keep a
        # native Qt package in this consumer graph as well as the target Qt
        # requirement so CMake's AUTOGEN/QML tools can run during configure.
        # The Qt recipe already uses the same build-context package while it
        # builds the target Qt libraries; making it explicit here exposes its
        # package folder to the f4-qt and QWindowKit generators too.
        if str(self.settings.os) == "Windows" and str(self.settings.arch) == "armv8":
            self.tool_requires("qt/6.11.1", options={"with_pdf": True}
                               if self.options.with_pdf else None)

    def validate(self):
        if str(self.settings.os) != "Macos":
            return

        deployment_target = self.settings.get_safe("os.version")
        if deployment_target is None or Version(str(deployment_target)) != Version("13.0"):
            raise ConanInvalidConfiguration(
                "f4-qt-host requires Macos os.version=13.0 so Qt, codecs, "
                "the bundled ZoinGallery module and host share one deployment target; "
                "pass '-s:h os.version=13.0' to conan install")

    def layout(self):
        self.cpp.build.libdirs = "lib"
        self.cpp.build.bindirs = "bin"

    def generate(self):
        build_type = str(self.settings.build_type)
        compiler = str(self.settings.compiler)
        operating_system = str(self.settings.os)

        dependencies = CMakeDeps(self)
        dependencies.generate()
        toolchain = CMakeToolchain(self)
        toolchain.cache_variables["F4_ENABLE_PDF"] = bool(self.options.with_pdf)
        toolchain.cache_variables["ZOIN_REQUIRE_CONAN_PSD"] = True
        if operating_system == "Macos":
            toolchain.variables["CMAKE_OSX_DEPLOYMENT_TARGET"] = str(
                self.settings.os.version)

        # In a cross build Conan exposes Qt's native build-context package
        # through the transitive build requirements of the target Qt package.
        # Prefer its QML/shader tool configs explicitly: the target package
        # can contain same-named metadata whose qsb/qml executables have the
        # target architecture and cannot run on the build runner.
        visited_dependencies = set()

        def find_native_qt(dependencies):
            for dep in dependencies.values():
                dependency_key = (
                    str(dep.ref),
                    str(dep.package_folder),
                    str(dep.context),
                )
                if dependency_key in visited_dependencies:
                    continue
                visited_dependencies.add(dependency_key)

                if (
                    dep.ref is not None
                    and dep.ref.name == "qt"
                    and dep.is_build_context
                    and dep.package_folder
                ):
                    return dep

                nested = find_native_qt(dep.dependencies.build)
                if nested is not None:
                    return nested
                nested = find_native_qt(dep.dependencies.host)
                if nested is not None:
                    return nested
            return None

        native_qt = find_native_qt(self.dependencies.build)
        if native_qt is None:
            native_qt = find_native_qt(self.dependencies.host)
        if native_qt is not None:
            self.output.info(
                f"Using native Qt build-context tools from {native_qt.package_folder}"
            )
            native_qt_cmake_dir = os.path.join(native_qt.package_folder, "lib", "cmake")
            toolchain.cache_variables["Qt6QmlTools_DIR"] = os.path.join(
                native_qt_cmake_dir, "Qt6QmlTools"
            )
            toolchain.cache_variables["Qt6ShaderToolsTools_DIR"] = os.path.join(
                native_qt_cmake_dir, "Qt6ShaderToolsTools"
            )

            # Keep the native executable target list for the pre-project
            # include below. It must not be added to CMakeDeps' build-module
            # list: that list is also propagated into link metadata by the
            # Conan Qt facade, where a .cmake path becomes a linker input.
            native_qt_prefix = native_qt.package_folder.replace("\\", "/")
            native_tool_names = (
                "moc",
                "qlalr",
                "rcc",
                "tracegen",
                "cmake_automoc_parser",
                "qmake",
                "qtpaths",
                "syncqt",
                "tracepointgen",
                "qvkgen",
                "uic",
                "windeployqt",
                "wasmdeployqt",
                "qsb",
                "qmltyperegistrar",
                "qmlcachegen",
                "qmllint",
                "qmlimportscanner",
                "qmlformat",
                "qml",
                "qmlprofiler",
                "qmlpreview",
                "qmltc",
                "qmlaotstats",
            )

        # CMakeDeps puts the native Qt build-context prefixes before the
        # target prefixes in CMAKE_PREFIX_PATH, but Qt's own package config
        # can still select the target package's same-named tool metadata.
        # Resolve the first prefix containing each tool config before any
        # project() call. This keeps native qsb/qml tools on the build runner
        # while preserving the target package for libraries and headers.
        cross_tools_file = os.path.join(
            self.generators_folder, "f4-qt-cross-tools.cmake"
        )
        cross_tools_text = textwrap.dedent(
            """
            foreach(_f4_qt_prefix IN LISTS CMAKE_PREFIX_PATH)
              if(NOT Qt6QmlTools_DIR AND EXISTS "${_f4_qt_prefix}/Qt6QmlToolsConfig.cmake")
                set(Qt6QmlTools_DIR "${_f4_qt_prefix}" CACHE PATH "Native Qt QML tools" FORCE)
              endif()
              if(NOT Qt6ShaderToolsTools_DIR AND EXISTS "${_f4_qt_prefix}/Qt6ShaderToolsToolsConfig.cmake")
                set(Qt6ShaderToolsTools_DIR "${_f4_qt_prefix}" CACHE PATH "Native Qt shader tools" FORCE)
              endif()
            endforeach()
            """
        )
        if native_qt is not None:
            # Conan's Qt package build module declares Qt6::moc/rcc/uic and
            # the other executable targets with an ``if(NOT TARGET ...)``
            # guard. Declare those imported targets before Qt's package is
            # loaded so the target package cannot install ARM64 executables
            # which the x64 build runner cannot execute. The target package
            # still supplies all headers and libraries; only the host tools
            # come from the native build-context package.
            native_tools_body = [
                f'set(_f4_qt_native_prefix "{native_qt_prefix}")',
                '  set(_f4_qt_native_bin "${_f4_qt_native_prefix}/bin")',
            ]
            native_tool_suffix = ".exe" if operating_system == "Windows" else ""
            for tool_name in native_tool_names:
                native_tools_body.extend(
                    [
                        f'  set(_f4_qt_native_tool "${{_f4_qt_native_bin}}/{tool_name}{native_tool_suffix}")',
                        f'  if(NOT TARGET Qt6::{tool_name})',
                        f'    add_executable(Qt6::{tool_name} IMPORTED GLOBAL)',
                        f'    set_property(TARGET Qt6::{tool_name} PROPERTY IMPORTED_LOCATION "${{_f4_qt_native_tool}}")',
                        f'    set_property(TARGET Qt6::{tool_name} PROPERTY IMPORTED_LOCATION_{build_type.upper()} "${{_f4_qt_native_tool}}")',
                        "  endif()",
                    ]
                )
            # QtDeclarative's in-tree cross build tests Qt::qsb, while the
            # Conan executable export is namespaced as Qt6::qsb. Mirror the
            # versionless tool target provided by Qt's native Tools config.
            native_tools_body.extend(
                [
                    '  if(NOT TARGET Qt::qsb AND TARGET Qt6::qsb)',
                    '    add_executable(Qt::qsb IMPORTED GLOBAL)',
                    '    get_target_property(_f4_qt_native_qsb Qt6::qsb IMPORTED_LOCATION)',
                    '    set_property(TARGET Qt::qsb PROPERTY IMPORTED_LOCATION "${_f4_qt_native_qsb}")',
                    '  endif()',
                ]
            )
            native_tools_body.extend(
                [
                    "  unset(_f4_qt_native_tool)",
                    "  unset(_f4_qt_native_bin)",
                    "unset(_f4_qt_native_prefix)",
                ]
            )
            cross_tools_text += "\n" + "\n".join(native_tools_body) + "\n"
        save(
            self,
            cross_tools_file,
            cross_tools_text,
        )
        toolchain.cache_variables["CMAKE_PROJECT_INCLUDE_BEFORE"] = cross_tools_file

        toolchain.generate()

        for dep in self.dependencies.values():
            if compiler == "apple-clang":
                for libdir in dep.cpp_info.libdirs:
                    copy(self, "*.dylib", src=libdir, dst=os.path.join(self.cpp.build.libdirs, build_type), keep_path=False)
            elif compiler == "gcc":
                for libdir in dep.cpp_info.libdirs:
                    copy(self, "*.so", src=libdir, dst=os.path.join(self.cpp.build.libdirs, build_type), keep_path=False)
            elif compiler == "msvc":
                for bindir in dep.cpp_info.bindirs:
                    copy(self, "*.dll", src=bindir, dst=os.path.join(self.cpp.build.bindirs, build_type), keep_path=False)

            if dep.ref is not None:
                dependency_name = dep.ref.name
                package_folder = dep.package_folder
                if dependency_name == "qt":
                    plugin_source = os.path.join(package_folder, "plugins")
                    if os.path.isdir(plugin_source):
                        plugin_pattern = {
                            "apple-clang": "*.dylib",
                            "gcc": "*.so*",
                            "msvc": "*.dll",
                        }.get(compiler)
                        if plugin_pattern:
                            copy(self, plugin_pattern, src=plugin_source,
                                 dst="plugins", keep_path=True)

                    # Conan's Qt CMake metadata does not expose Qt's original
                    # QML install prefix. Stage the import tree on every
                    # platform so qmlimportscanner and the deploy helper can
                    # resolve the required Qt Quick modules without a
                    # development Qt installation.
                    qml_source = os.path.join(package_folder, "qml")
                    if os.path.isdir(qml_source):
                        copy(self, "*", src=qml_source, dst="qml", keep_path=True)
