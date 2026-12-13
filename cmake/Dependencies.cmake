# Third-party dependencies, fetched at configure time.
#
# Purpose: download nlohmann/json and GoogleTest as pinned release archives.
# Why it exists: FetchContent with URL + SHA-256 makes the build reproducible and needs no
# package manager. If an archive ever changes on the server, the hash check fails loudly instead
# of silently building different code.
# How it fits: included by CMakeLists.txt before any target links against these libraries.

include(FetchContent)

# CMake 4 refuses projects that declare cmake_minimum_required() below 3.5. Some dependency
# CMakeLists still do, so we tell CMake which policy level to assume for them.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

# GoogleTest options: do not install it with our project, use the shared C runtime on MSVC,
# and skip GoogleMock because the tests only need GoogleTest.
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)

FetchContent_Declare(googletest
  URL https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz
  URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

FetchContent_MakeAvailable(nlohmann_json googletest)

# Treat dependency headers as SYSTEM headers: the compiler then does not report warnings that
# come from inside them, so our strict flags only judge our own code. (Copying the include
# directories into INTERFACE_SYSTEM_INCLUDE_DIRECTORIES works on every CMake >= 3.24.)
foreach(dependency nlohmann_json gtest gtest_main)
  get_target_property(dependency_includes ${dependency} INTERFACE_INCLUDE_DIRECTORIES)
  if(dependency_includes)
    set_target_properties(${dependency} PROPERTIES
      INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${dependency_includes}")
  endif()
endforeach()
