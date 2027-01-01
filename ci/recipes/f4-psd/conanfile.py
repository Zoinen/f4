from pathlib import Path

from conan import ConanFile
from conan.tools.files import copy, get, replace_in_file


class F4PsdConan(ConanFile):
    name = "f4-psd"
    version = "6.21.0"
    description = "KDE KImageFormats PSD decoder sources for the host's Qt build"
    url = "https://github.com/KDE/kimageformats"
    license = ("LGPL-2.0-or-later", "LGPL-2.1-or-later", "BSD-3-Clause")
    package_type = "header-library"
    exports_sources = "F4PsdSources.cmake"

    def source(self):
        get(
            self,
            url="https://download.kde.org/stable/frameworks/6.21/kimageformats-6.21.0.tar.xz",
            sha256="9c756b81e61d8b5ecca6e756269454cec3619a1a13a43803cb2104796cbff850",
            strip_root=True,
        )
        # The Qt global limit rejects the 322 MiB raster of a 42 MP 16-bit
        # image. Keep a PSD-specific bound without raising it for all plugins.
        replace_in_file(
            self, str(Path(self.source_folder) / "src" / "imageformats" / "psd.cpp"),
            "    img = imageAlloc(d->size(), format);",
            """    const quint64 pixels = quint64(header.width) * header.height;
    const int bytesPerPixel = (QImage::toPixelFormat(format).bitsPerPixel() + 7) / 8;
    if (!bytesPerPixel || pixels > (512ULL * 1024 * 1024) / bytesPerPixel)
        return false;
    img = QImage(d->size(), format);""",
        )

    def package(self):
        source = Path(self.source_folder)
        destination = Path(self.package_folder)
        for filename in (
            "psd.cpp", "psd_p.h", "psd.json", "fastmath_p.h", "microexif.cpp",
            "microexif_p.h", "packbits_p.h", "scanlineconverter.cpp",
            "scanlineconverter_p.h", "util_p.h",
        ):
            copy(self, filename, str(source / "src" / "imageformats"), str(destination / "src"))
        for license_id in self.license:
            copy(self, f"{license_id}.txt", str(source / "LICENSES"), str(destination / "licenses"))
        copy(self, "F4PsdSources.cmake", str(source), str(destination / "cmake"))

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "F4Psd")
        self.cpp_info.set_property("cmake_build_modules", ["cmake/F4PsdSources.cmake"])
        self.cpp_info.includedirs = []
        self.cpp_info.libdirs = []
        self.cpp_info.bindirs = []
