# signal-gui: Slint (C++ API) HMI. Uses ONLY the Signal API
# (signal_api::SignalClient); links the node transport solely to construct it.
#
# Slint acquisition (two routes, tried in order):
#  1. Preferred: prebuilt binary package from the Slint GitHub releases
#     (asset Slint-cpp-<version>-Linux-x86_64.tar.gz). The tarball is a CMake
#     package (no top-level CMakeLists.txt), so it is populated with
#     FetchContent (from .deps/ when scripts/fetch-deps.sh has downloaded
#     it, otherwise from the URL) and then found with find_package(). The prebuilt
#     libslint_cpp.so has a hard DT_NEEDED on libinput.so.10, so this route
#     is only taken when libinput is present on the system. (The 1.9.2
#     package additionally needs Qt6; 1.19.1 no longer does.)
#  2. Fallback: build Slint from source via FetchContent. Needs a Rust
#     toolchain on PATH (cargo; e.g. PATH must include ~/.cargo/bin when
#     configuring). The Qt backend and the linuxkms backend are disabled:
#     Qt6 is not installed on the build machine and linuxkms is what pulls
#     in libinput — the winit X11/Wayland backend is used instead.
include(FetchContent)

set(SLINT_VERSION "1.19.1")
set(_slint_prebuilt_ok FALSE)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64")
  find_library(SLINT_LIBINPUT NAMES input libinput)
  if(SLINT_LIBINPUT)
    # scripts/fetch-deps.sh downloads the package to .deps/ with curl, and that
    # copy is used when it exists. CMake's own downloader is only the fallback:
    # behind an egress proxy that admits the release-asset host for curl only,
    # it gets no answer and the configure step never returns.
    set(_slint_pkg "Slint-cpp-${SLINT_VERSION}-Linux-x86_64.tar.gz")
    set(_slint_url "https://github.com/slint-ui/slint/releases/download/v${SLINT_VERSION}/${_slint_pkg}")
    if(EXISTS "${CMAKE_SOURCE_DIR}/.deps/${_slint_pkg}")
      set(_slint_url "${CMAKE_SOURCE_DIR}/.deps/${_slint_pkg}")
    endif()
    FetchContent_Declare(slint_prebuilt
      URL "${_slint_url}"
      URL_HASH SHA256=fd79df65ab912a27a8877fe1a7d1142f6569d92ac3aa8a35d1e67dfb647d9222)
    FetchContent_GetProperties(slint_prebuilt)
    if(NOT slint_prebuilt_POPULATED)
      FetchContent_Populate(slint_prebuilt)
    endif()
    # FetchContent's archive extraction strips the tarball's top-level
    # directory, so the package root is the source dir itself; keep the
    # nested form as well in case extraction behaviour differs.
    list(APPEND CMAKE_PREFIX_PATH
      "${slint_prebuilt_SOURCE_DIR}"
      "${slint_prebuilt_SOURCE_DIR}/Slint-cpp-${SLINT_VERSION}-Linux-x86_64")
    find_package(Slint QUIET)
    if(Slint_FOUND)
      set(_slint_prebuilt_ok TRUE)
      message(STATUS "signal-gui: using prebuilt Slint ${SLINT_VERSION} package")
    endif()
  else()
    message(STATUS "signal-gui: libinput not found; prebuilt Slint package cannot link here, using source build")
  endif()
endif()

if(NOT _slint_prebuilt_ok)
  message(STATUS "signal-gui: building Slint ${SLINT_VERSION} from source (needs Rust/cargo on PATH)")
  set(SLINT_FEATURE_BACKEND_QT OFF CACHE BOOL "" FORCE)
  set(SLINT_FEATURE_BACKEND_LINUXKMS OFF CACHE BOOL "" FORCE)
  set(SLINT_FEATURE_BACKEND_LINUXKMS_NOSEAT OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(Slint
    GIT_REPOSITORY https://github.com/slint-ui/slint.git
    GIT_TAG "v${SLINT_VERSION}"
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(Slint)
endif()

add_executable(signal-gui src/main.cpp)
target_link_libraries(signal-gui PRIVATE signal-api transport-uprotocol Slint::Slint)
slint_target_sources(signal-gui ui/app.slint)
# Compile the files app.slint imports (the bundled Inter fonts) into the
# binary. The Slint default stores their absolute source-tree path and reads
# them at run time, so the GUI would fall back to the host's default font once
# the source tree is moved or removed.
set_property(TARGET signal-gui PROPERTY SLINT_EMBED_RESOURCES embed-files)
target_compile_options(signal-gui PRIVATE -Wall -Wextra)
