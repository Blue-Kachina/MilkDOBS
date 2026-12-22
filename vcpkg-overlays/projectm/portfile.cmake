# SPDX-License-Identifier: GPL-3.0-or-later
#
# Overlay port for projectM 4.2 (pre-release), ADR-0008 / D15. Adapted from the
# vcpkg registry's projectm 4.1.7 port. Differences from that port:
#   - REF is a pinned upstream master commit, not a release tag.
#   - No GLEW dependency: 4.2 resolves GL functions itself via vendored glad.
#   - No macos-pkgconfig.patch: master no longer adds the "opengl" pkg-config
#     requirement that the patch removed on Apple.
#   - Our own patches, never submitted upstream (ADR-0012):
#     0001 adds projectm_set_preset_variable() (Phase 8.7).
# To bump: change REF, set SHA512 to 0, run the install once, and copy the
# actual hash from the error message. Then re-apply the patches (regenerate
# any that no longer apply), and update ADR-0008 and roadmap 2.12.
# The pin must be a full commit hash, never a branch name.

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO projectM-visualizer/projectm
    REF 569b46e305eeb7c4c23ba09cd24a471c1e940d90 # master, 2026-12-16
    SHA512 1b2e0ef2af0fed476de0a975504c29aa194f8e61fc90eaeb0701560269ab43262a3944cb44fc77818b5eeae12e408f6d6557f7b12f1bce9a2b324699706c5104
    HEAD_REF master
    PATCHES
        0001-set-preset-variable.patch
)

vcpkg_check_features(OUT_FEATURE_OPTIONS FEATURE_OPTIONS
    FEATURES
        "boost-filesystem" ENABLE_BOOST_FILESYSTEM
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        ${FEATURE_OPTIONS}

        # Use projectm-eval and GLM from ports. GitHub archives omit the
        # vendor/projectm-eval submodule, so the external copy is required.
        -DENABLE_SYSTEM_PROJECTM_EVAL=ON
        -DENABLE_SYSTEM_GLM=ON

        -DENABLE_PLAYLIST=ON
        -DENABLE_SDL_UI=OFF
        -DBUILD_TESTING=OFF
        -DBUILD_DOCS=OFF
)

vcpkg_cmake_install()

vcpkg_cmake_config_fixup(
    PACKAGE_NAME "projectM4"
    CONFIG_PATH "lib/cmake/projectM4"
    DO_NOT_DELETE_PARENT_CONFIG_PATH
)

vcpkg_cmake_config_fixup(
    PACKAGE_NAME "projectM4Playlist"
    CONFIG_PATH "lib/cmake/projectM4Playlist"
)

vcpkg_fixup_pkgconfig()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/share")

vcpkg_install_copyright(
    COMMENT "Pre-release build of upstream commit 569b46e305eeb7c4c23ba09cd24a471c1e940d90. The bundled stb_image sources (from SOIL2) include MIT-0 code; upstream does not provide its complete license text as a separate file. The vendored glad loader is (WTFPL OR CC0-1.0) AND Apache-2.0 per its SPDX headers."
    FILE_LIST
        "${SOURCE_PATH}/LICENSE.txt"
        "${SOURCE_PATH}/vendor/hlslparser/LICENSE"
)
file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
