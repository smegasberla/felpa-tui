# vcpkg port for felpa. The port reads the sources from the repository it lives in
# (packaging/vcpkg/ports/felpa), so use an overlay:
#   vcpkg install felpa --overlay-ports=<repo>/packaging/vcpkg/ports
# Untested here: vcpkg is not installed in the development sandbox.
get_filename_component(FELPA_ROOT "${CURRENT_PORT_DIR}/../../../.." ABSOLUTE)

vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_cmake_configure(
    SOURCE_PATH "${FELPA_ROOT}"
    OPTIONS
        -DFELPA_BUILD_EXAMPLES=OFF
        -DFELPA_BUILD_TESTS=OFF
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME felpa CONFIG_PATH lib/cmake/felpa)
vcpkg_fixup_pkgconfig()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
file(INSTALL "${FELPA_ROOT}/README.md" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}" RENAME copyright)
