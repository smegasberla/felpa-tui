from conan import ConanFile
from conan.tools.cmake import CMake, CMakeToolchain, cmake_layout


class FelpaConan(ConanFile):
    name = "felpa"
    version = "1.1.0"
    description = "Reactive terminal UI framework for C"
    settings = "os", "arch", "compiler", "build_type"
    package_type = "static-library"
    exports_sources = "CMakeLists.txt", "src/*", "include/*", "packaging/*"

    def layout(self):
        cmake_layout(self)

    def generate(self):
        tc = CMakeToolchain(self)
        tc.variables["FELPA_BUILD_EXAMPLES"] = "OFF"
        tc.variables["FELPA_BUILD_TESTS"] = "OFF"
        tc.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()

    def package(self):
        cmake = CMake(self)
        cmake.install()

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "felpa")
        self.cpp_info.set_property("cmake_target_name", "felpa::felpa")
        self.cpp_info.libs = ["felpa"]
        if self.settings.os in ("Linux", "FreeBSD", "Macos", "Android"):
            self.cpp_info.system_libs = ["m", "pthread"]
