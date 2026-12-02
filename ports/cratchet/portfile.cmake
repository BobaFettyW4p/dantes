# The only line to edit when bumping cratchet is REF below (a full commit SHA on main).
vcpkg_from_git(
  OUT_SOURCE_PATH SOURCE_PATH
  URL https://github.com/BobaFettyW4p/cratchet.git
  REF c30db53ddcbc1963cc2f0ec2f151fe2f58352355
)

vcpkg_cmake_configure(
  SOURCE_PATH "${SOURCE_PATH}"
  OPTIONS
    -DCRATCHET_BUILD_TESTS=OFF
    -DCRATCHET_BUILD_BENCH=OFF
    -DCRATCHET_BUILD_FUZZ=OFF
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(PACKAGE_NAME cratchet CONFIG_PATH lib/cmake/cratchet)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
