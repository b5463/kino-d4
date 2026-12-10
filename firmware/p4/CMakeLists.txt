cmake_minimum_required(VERSION 3.16)

list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")

# The signed variant (docs/RELEASE_TRUST.md): an sdkconfig.signed fragment in
# SDKCONFIG_DEFAULTS carries the release public key, and only then is the
# verifier component and its libsodium dependency part of the build. Same
# switch, for the same two-pass reason, as the radio in main/CMakeLists.txt.
if(SDKCONFIG_DEFAULTS MATCHES "sdkconfig\\.signed")
  list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/signing")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(kino-p4)
