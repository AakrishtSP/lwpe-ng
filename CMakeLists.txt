cmake_minimum_required(VERSION 3.14)
project(linux-wallpaperengine)

# prevent installing to /usr by default so we don't bork anything
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "/opt/${PROJECT_NAME}" CACHE PATH "..." FORCE)
endif()

set_property(GLOBAL PROPERTY OS_FOLDERS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/CMakeModules")
set(OpenGL_GL_PREFERENCE "LEGACY")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# puts the app in demomode, which records a 5 second webm video and quits
if(NOT DEMOMODE)
    set(DEMOMODE 0)
endif()

# if you're developing you might find this debug option useful for shader output, although RenderDoc is encouraged
if(NOT ERRORONLY)
    set(ERRORONLY 0)
endif()

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-narrowing")

find_package(X11)
find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)

find_package(DBus REQUIRED)
find_package(GLUT REQUIRED)
find_package(ZLIB REQUIRED)
find_package(SDL2 REQUIRED)
find_package(MPV REQUIRED)
find_package(LZ4 REQUIRED)
find_package(FFMPEG REQUIRED)
find_package(PulseAudio REQUIRED)
find_package(Freetype REQUIRED)

option(LWPE_USE_SYSTEM_DEPS "Prefer system-installed dependencies over vendored/fetched copies" ON)
set(ENABLE_OPT OFF)
set(SPIRV_CROSS_FORCE_PIC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(KISSFFT_TEST OFF CACHE BOOL "" FORCE)
set(KISSFFT_TOOLS OFF CACHE BOOL "" FORCE)
include(FetchContent)

# Disable Chromium's setuid sandbox helpers. Default ON: local/AUR builds rarely
# ship a working setuid chrome-sandbox, and CefInitialize fails without this.
# Packagers with a proper sandbox helper can configure -DCEF_NO_SANDBOX=OFF.
option(CEF_NO_SANDBOX "Disable CEF/Chromium process sandbox (needed without setuid chrome-sandbox)" ON)

# Download CEF of specified version for current platform
# Specify the CEF distribution version.
set(CEF_VERSION "135.0.17+gcbc1c5b+chromium-135.0.7049.52")
option(LWPE_USE_SYSTEM_CEF "Use a distro-packaged CEF instead of downloading the binary distribution" OFF)
# CEF_DISTRIBUTION_TYPE default value should be different based on the type of build
# debug builds should use standard versions
# while release version can do with the minimal version
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(default_cef_dist "standard")
else()
    set(default_cef_dist "minimal")
endif()

set(CEF_DISTRIBUTION_TYPE "${default_cef_dist}" CACHE STRING "CEF distribution variant")
set_property(CACHE CEF_DISTRIBUTION_TYPE PROPERTY STRINGS "minimal" "standard")
# Determine the platform.
if("${CMAKE_SYSTEM_NAME}" STREQUAL "Darwin")
    if("${PROJECT_ARCH}" STREQUAL "arm64")
        set(CEF_PLATFORM "macosarm64")
        set(CEF_ARCH_DETECTION "${PROJECT_ARCH}")
    elseif("${PROJECT_ARCH}" STREQUAL "x86_64")
        set(CEF_PLATFORM "macosx64")
        set(CEF_ARCH_DETECTION "${PROJECT_ARCH}")
    elseif("${CMAKE_HOST_SYSTEM_PROCESSOR}" STREQUAL "arm64")
        set(PROJECT_ARCH "arm64")
        set(CEF_PLATFORM "macosarm64")
        set(CEF_ARCH_DETECTION "${CMAKE_HOST_SYSTEM_PROCESSOR}")
    else()
        set(PROJECT_ARCH "x86_64")
        set(CEF_PLATFORM "macosx64")
        set(CEF_ARCH_DETECTION "Default for Darwin")
    endif()
elseif("${CMAKE_SYSTEM_NAME}" STREQUAL "Linux")
    if("${CMAKE_SYSTEM_PROCESSOR}" STREQUAL "arm")
        set(CEF_PLATFORM "linuxarm")
        set(CEF_ARCH_DETECTION "${CMAKE_SYSTEM_PROCESSOR}")
    elseif("${CMAKE_SYSTEM_PROCESSOR}" STREQUAL "arm64")
        set(PROJECT_ARCH "arm64")
        set(CEF_PLATFORM "linuxarm64")
        set(CEF_ARCH_DETECTION "${CMAKE_SYSTEM_PROCESSOR}")
    elseif("${CMAKE_SYSTEM_PROCESSOR}" STREQUAL "aarch64")
        set(PROJECT_ARCH "arm64")
        set(CEF_PLATFORM "linuxarm64")
        set(CEF_ARCH_DETECTION "${CMAKE_SYSTEM_PROCESSOR}")
    elseif(CMAKE_SIZEOF_VOID_P MATCHES 8)
        set(CEF_PLATFORM "linux64")
        set(CEF_ARCH_DETECTION "Based on void size ${CMAKE_SIZEOF_VOID_P} (${CMAKE_SYSTEM_PROCESSOR})")
    else()
        message(FATAL_ERROR "Linux x86 32-bit builds are discontinued.")
    endif()
elseif("${CMAKE_SYSTEM_NAME}" STREQUAL "Windows")
    if("${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" STREQUAL "ARM64")
        set(CEF_PLATFORM "windowsarm64")
        set(CEF_ARCH_DETECTION "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
    elseif(CMAKE_SIZEOF_VOID_P MATCHES 8)
        set(CEF_PLATFORM "windows64")
        set(CEF_ARCH_DETECTION "Based on void size ${CMAKE_SIZEOF_VOID_P}")
    else()
        set(CEF_PLATFORM "windows32")
        set(CEF_ARCH_DETECTION "Default for Windows")
    endif()
endif()

if(CEF_DISTRIBUTION_TYPE AND NOT CEF_DISTRIBUTION_TYPE STREQUAL "standard")
    set(CEF_PLATFORM "${CEF_PLATFORM}_${CEF_DISTRIBUTION_TYPE}")
endif()
include(DownloadCEF)
if(LWPE_USE_SYSTEM_CEF)
    message(STATUS "Using system-provided CEF")
    find_package(CEF REQUIRED)
    set(CEF_INCLUDE_PATH "${CEF_INCLUDE_DIR}")
    set(CEF_LIB_DEBUG "${CEF_LIBRARY}")
    set(CEF_LIB_RELEASE "${CEF_LIBRARY}")
    set(CEF_BINARY_DIR "${CEF_LIBRARY}")
    get_filename_component(CEF_SYSTEM_DIR "${CEF_LIBRARY}" DIRECTORY)
    set(CEF_RESOURCE_DIR "${CEF_SYSTEM_DIR}")
    set(CEF_BINARY_FILES "")
    set(CEF_RESOURCE_FILES "")
    # System FindCEF already added libcef_dll_wrapper; provide the few macros the
    # official CEF CMake distribution defines and the project uses.
    if(NOT COMMAND ADD_LOGICAL_TARGET)
	macro(ADD_LOGICAL_TARGET target debug_lib release_lib)
	    add_library(${target} SHARED IMPORTED)
	    set_target_properties(${target} PROPERTIES IMPORTED_LOCATION "${CEF_LIBRARY}")
	endmacro()
    endif()
    if(NOT COMMAND PRINT_CEF_CONFIG)
	macro(PRINT_CEF_CONFIG)
	    message(STATUS "System CEF: ${CEF_LIBRARY} (${CEF_VERSION})")
	endmacro()
    endif()
    if(NOT COMMAND COPY_FILES)
	macro(COPY_FILES target file_list source_dir target_dir)
	endmacro()
    endif()
else()
    message(STATUS "Using CEF for ${CMAKE_SYSTEM_NAME} - ${CEF_PLATFORM} (${CEF_ARCH_DETECTION})")
    DownloadCEF("${CEF_PLATFORM}" "${CEF_VERSION}" "${CMAKE_CURRENT_BINARY_DIR}/cef")

    # add cef's cmake files to the lookup so we can use those directly
    list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
    find_package(CEF REQUIRED)
    add_subdirectory(${CEF_LIBCEF_DLL_WRAPPER_PATH} libcef_dll_wrapper)
endif()

set(LWE_SANITIZE "" CACHE STRING "Build with sanitizers: address, address;undefined or thread (tools/runtime_analysis.py)")

if (LWE_SANITIZE)
    string (REPLACE ";" "," lwe_sanitize_list "${LWE_SANITIZE}")
    set (lwe_sanitize_flags "-fsanitize=${lwe_sanitize_list} -fno-omit-frame-pointer -g1")
    if (lwe_sanitize_list MATCHES "undefined|thread")
	set (lwe_sanitize_flags "${lwe_sanitize_flags} -fno-sanitize=vptr")
    endif ()
    set (CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${lwe_sanitize_flags}")
    set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${lwe_sanitize_flags} -Wno-error=maybe-uninitialized -Wno-error=tsan")
    set (CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -fsanitize=${lwe_sanitize_list}")
    set (CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -fsanitize=${lwe_sanitize_list}")
endif ()

# remove some switches that forbid us from using things that are commonplace in our codebase
list(REMOVE_ITEM CEF_CXX_COMPILER_FLAGS -fno-exceptions)
list(REMOVE_ITEM CEF_CXX_COMPILER_FLAGS -fno-rtti)
list(REMOVE_ITEM CEF_CXX_COMPILER_FLAGS -std=c++17)
list(REMOVE_ITEM CEF_COMPILER_FLAGS -fvisibility=hidden)
list(REMOVE_ITEM CEF_COMPILER_FLAGS -fvisibility-inlines-hidden)
list(APPEND CEF_CXX_COMPILER_FLAGS -std=c++20)
list(APPEND CEF_EXE_LINKER_FLAGS -rdynamic)
# remove the vulkan library from the files to copy so it doesn't fail after removing it
list(REMOVE_ITEM CEF_BINARY_FILES libvulkan.so.1)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/output)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/lib)
set(TARGET_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/output)

# RPATH configuration: use build directories during development, but $ORIGIN after installation
# NOTE: \$ORIGIN must be escaped because CMake treats $VAR as variable expansion.
# IMPORTANT: This must be set BEFORE any add_executable()/add_library() calls in this directory.
set(CMAKE_BUILD_WITH_INSTALL_RPATH FALSE)
set(CMAKE_INSTALL_RPATH "\$ORIGIN;\$ORIGIN/lib;\$ORIGIN/lib64")
if(LWPE_USE_SYSTEM_CEF)
    list(APPEND CMAKE_INSTALL_RPATH "${CEF_SYSTEM_DIR}")
endif()
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH FALSE)

# Wallpaper Engine shaders rely on loose HLSL-style GLSL. Use a thin patch set on
# current upstream glslang/SPIRV-Cross instead of the old forks: prefer the
# separately packaged static libraries when installed, otherwise fetch the pinned
# upstream tags and apply patches/.
set(LWPE_GLSLANG_ROOT "/opt/glslang-lwpe" CACHE PATH "Prefix of the patched glslang package")
set(LWPE_SPIRV_CROSS_ROOT "/opt/spirv-cross-lwpe" CACHE PATH "Prefix of the patched SPIRV-Cross package")
set(LWPE_USE_PACKAGED_SHADER_DEPS OFF)
set(LWPE_SHADER_DEP_TARGETS)
if(LWPE_USE_SYSTEM_DEPS
   AND EXISTS "${LWPE_GLSLANG_ROOT}/lib/cmake/glslang/glslang-config.cmake"
   AND EXISTS "${LWPE_SPIRV_CROSS_ROOT}/share/spirv_cross_core/cmake/spirv_cross_coreConfig.cmake"
   AND EXISTS "${LWPE_SPIRV_CROSS_ROOT}/share/spirv_cross_glsl/cmake/spirv_cross_glslConfig.cmake")
    find_package(glslang CONFIG QUIET PATHS "${LWPE_GLSLANG_ROOT}/lib/cmake/glslang" NO_DEFAULT_PATH)
    find_package(spirv_cross_core CONFIG QUIET PATHS "${LWPE_SPIRV_CROSS_ROOT}/share/spirv_cross_core/cmake" NO_DEFAULT_PATH)
    find_package(spirv_cross_glsl CONFIG QUIET PATHS "${LWPE_SPIRV_CROSS_ROOT}/share/spirv_cross_glsl/cmake" NO_DEFAULT_PATH)
    if(TARGET glslang::glslang AND TARGET spirv-cross-core AND TARGET spirv-cross-glsl)
        set(LWPE_USE_PACKAGED_SHADER_DEPS ON)
    endif()
endif()

if(LWPE_USE_PACKAGED_SHADER_DEPS)
    message(STATUS "Using installed patched glslang/SPIRV-Cross")
    set(LWPE_GLSLANG_INCLUDE_DIRS "${LWPE_GLSLANG_ROOT}/include" "${LWPE_GLSLANG_ROOT}/include/glslang")
    set(LWPE_GLSLANG_LIBS glslang::glslang)
    set(LWPE_SPIRV_CROSS_INCLUDE_DIRS "${LWPE_SPIRV_CROSS_ROOT}/include/spirv_cross")
    set(LWPE_SPIRV_CROSS_LIBS spirv-cross-core spirv-cross-glsl)
else()
    message(STATUS "Fetching patched upstream glslang/SPIRV-Cross")
    set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
    set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
    set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
    set(LWPE_FETCH_TIMESTAMP)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
        set(LWPE_FETCH_TIMESTAMP DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    endif()
    FetchContent_Declare(glslang_lwpe
        URL https://github.com/KhronosGroup/glslang/archive/refs/tags/vulkan-sdk-1.4.370.0.tar.gz
        URL_HASH SHA256=c0e4fff6c3399ef024b01c26153763e31ac82306709c5fb02da43f37407d1e4c
        PATCH_COMMAND patch -p1 --batch --forward -i "${CMAKE_CURRENT_SOURCE_DIR}/patches/glslang-lwpe.patch"
        ${LWPE_FETCH_TIMESTAMP})
    FetchContent_MakeAvailable(glslang_lwpe)
    set(LWPE_GLSLANG_INCLUDE_DIRS "${glslang_lwpe_SOURCE_DIR}")
    set(LWPE_GLSLANG_LIBS glslang)

    set(SPIRV_CROSS_STATIC ON CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_SHARED OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_GLSL ON CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_HLSL OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_MSL OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
    set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(spirv_cross_lwpe
        URL https://github.com/KhronosGroup/SPIRV-Cross/archive/refs/tags/vulkan-sdk-1.4.370.0.tar.gz
        URL_HASH SHA256=b18cbcbc564ba21853e2d77956de949157cf70cf50928a7f97a5287e70494093
        PATCH_COMMAND patch -p1 --batch --forward -i "${CMAKE_CURRENT_SOURCE_DIR}/patches/spirv-cross-lwpe.patch"
        ${LWPE_FETCH_TIMESTAMP})
    FetchContent_MakeAvailable(spirv_cross_lwpe)
    set(LWPE_SPIRV_CROSS_INCLUDE_DIRS "${spirv_cross_lwpe_SOURCE_DIR}")
    set(LWPE_SPIRV_CROSS_LIBS spirv-cross-core spirv-cross-glsl)
    set(LWPE_SHADER_DEP_TARGETS glslang spirv-cross-core spirv-cross-glsl)
endif()

# Small dependencies: prefer system packages, otherwise fetch the pinned revision.
if(LWPE_USE_SYSTEM_DEPS)
    find_path(LWPE_JSON_INCLUDE_DIR NAMES nlohmann/json.hpp)
    find_path(LWPE_STB_INCLUDE_DIR NAMES stb_image_write.h PATH_SUFFIXES stb)
    find_path(LWPE_KISSFFT_INCLUDE_DIR NAMES kiss_fftr.h PATH_SUFFIXES kissfft)
    find_library(LWPE_KISSFFT_LIBRARY NAMES kissfft-float)
    find_path(LWPE_QJS_INCLUDE_DIR NAMES quickjs.h)
    find_library(LWPE_QJS_LIBRARY NAMES qjs)
    find_path(LWPE_ARGPARSE_INCLUDE_DIR NAMES argparse/argparse.hpp)
endif()

if(LWPE_JSON_INCLUDE_DIR)
    set(LWPE_JSON_INCLUDE_DIRS "${LWPE_JSON_INCLUDE_DIR}")
else()
    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    set(JSON_Install OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(nlohmann_json_wpe
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG 4424a0fcc1c7fa640b5c87d26776d99150dacd10)
    FetchContent_MakeAvailable(nlohmann_json_wpe)
    set(LWPE_JSON_INCLUDE_DIRS "${nlohmann_json_wpe_SOURCE_DIR}/include")
endif()

if(LWPE_STB_INCLUDE_DIR)
    set(LWPE_STB_INCLUDE_DIRS "${LWPE_STB_INCLUDE_DIR}")
else()
    FetchContent_Declare(stb_wpe
        GIT_REPOSITORY https://github.com/nothings/stb.git
        GIT_TAG f0569113c93ad095470c54bf34a17b36646bbbb5)
    FetchContent_MakeAvailable(stb_wpe)
    set(LWPE_STB_INCLUDE_DIRS "${stb_wpe_SOURCE_DIR}")
endif()

if(LWPE_KISSFFT_INCLUDE_DIR AND LWPE_KISSFFT_LIBRARY)
    set(LWPE_KISSFFT_INCLUDE_DIRS "${LWPE_KISSFFT_INCLUDE_DIR}")
    set(LWPE_KISSFFT_LIBS "${LWPE_KISSFFT_LIBRARY}")
else()
    FetchContent_Declare(kissfft_wpe
        GIT_REPOSITORY https://github.com/mborgerding/kissfft.git
        GIT_TAG febd4caeed32e33ad8b2e0bb5ea77542c40f18ec)
    FetchContent_MakeAvailable(kissfft_wpe)
    set(LWPE_KISSFFT_INCLUDE_DIRS "${kissfft_wpe_SOURCE_DIR}")
    set(LWPE_KISSFFT_LIBS kissfft)
endif()

if(LWPE_QJS_INCLUDE_DIR AND LWPE_QJS_LIBRARY)
    set(LWPE_QJS_INCLUDE_DIRS "${LWPE_QJS_INCLUDE_DIR}")
    set(LWPE_QJS_LIBS "${LWPE_QJS_LIBRARY}")
else()
    set(QJS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(quickjs_wpe
        GIT_REPOSITORY https://github.com/quickjs-ng/quickjs.git
        GIT_TAG 72ba50f63ee31202f8c18b8d07ab1e1c3486ee6f)
    FetchContent_MakeAvailable(quickjs_wpe)
    set(LWPE_QJS_INCLUDE_DIRS "${quickjs_wpe_SOURCE_DIR}")
    set(LWPE_QJS_LIBS qjs)
endif()

if(LWPE_ARGPARSE_INCLUDE_DIR)
    set(LWPE_ARGPARSE_INCLUDE_DIRS "${LWPE_ARGPARSE_INCLUDE_DIR}")
else()
    FetchContent_Declare(argparse_wpe
        GIT_REPOSITORY https://github.com/p-ranav/argparse.git
        GIT_TAG d924b84eba1f0f0adf38b20b7b4829f6f65b6570)
    FetchContent_MakeAvailable(argparse_wpe)
    set(LWPE_ARGPARSE_INCLUDE_DIRS "${argparse_wpe_SOURCE_DIR}/include")
endif()

if(BUILD_TESTING)
    if(LWPE_USE_SYSTEM_DEPS)
        find_package(Catch2 3 CONFIG QUIET)
    endif()
    if(NOT TARGET Catch2::Catch2WithMain)
        FetchContent_Declare(catch2_wpe
            GIT_REPOSITORY https://github.com/catchorg/Catch2.git
            GIT_TAG b3fb4b9feafcd8d91c5cb510a4775143fdbef02f)
        FetchContent_MakeAvailable(catch2_wpe)
    endif()
endif()
# try to enable wayland builds when possible
pkg_check_modules(WAYLAND_SUPPORT wayland-cursor wayland-protocols egl wayland-egl)

if(WAYLAND_SUPPORT_FOUND)
    find_program(WaylandScanner NAMES wayland-scanner)
    message(STATUS "Found WaylandScanner at ${WaylandScanner}")
    execute_process(
        COMMAND pkg-config --variable=pkgdatadir wayland-protocols
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE WAYLAND_PROTOCOLS_DIR
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    message(STATUS "Found wayland-protocols at ${WAYLAND_PROTOCOLS_DIR}")
    set(WAYLAND_OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/wayland)

    file(MAKE_DIRECTORY ${WAYLAND_OUTPUT_DIR})

    message(STATUS "Building protocols...")
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/wlr-foreign-toplevel-management-unstable-v1-protocol.h
        COMMAND ${WaylandScanner} client-header ${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-foreign-toplevel-management-unstable-v1.xml ${WAYLAND_OUTPUT_DIR}/wlr-foreign-toplevel-management-unstable-v1-protocol.h)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/wlr-foreign-toplevel-management-unstable-v1-protocol.c
        COMMAND ${WaylandScanner} private-code ${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-foreign-toplevel-management-unstable-v1.xml ${WAYLAND_OUTPUT_DIR}/wlr-foreign-toplevel-management-unstable-v1-protocol.c)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/wlr-layer-shell-unstable-v1-protocol.h
        COMMAND ${WaylandScanner} client-header ${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml ${WAYLAND_OUTPUT_DIR}/wlr-layer-shell-unstable-v1-protocol.h)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/wlr-layer-shell-unstable-v1-protocol.c
        COMMAND ${WaylandScanner} private-code ${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml ${WAYLAND_OUTPUT_DIR}/wlr-layer-shell-unstable-v1-protocol.c)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/xdg-shell-protocol.h
        COMMAND ${WaylandScanner} client-header ${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml ${WAYLAND_OUTPUT_DIR}/xdg-shell-protocol.h)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/xdg-shell-protocol.c
        COMMAND ${WaylandScanner} private-code ${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml ${WAYLAND_OUTPUT_DIR}/xdg-shell-protocol.c)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/xdg-output-unstable-v1-protocol.h
        COMMAND ${WaylandScanner} client-header ${WAYLAND_PROTOCOLS_DIR}/unstable/xdg-output/xdg-output-unstable-v1.xml ${WAYLAND_OUTPUT_DIR}/xdg-output-unstable-v1-protocol.h)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/xdg-output-unstable-v1-protocol.c
        COMMAND ${WaylandScanner} private-code ${WAYLAND_PROTOCOLS_DIR}/unstable/xdg-output/xdg-output-unstable-v1.xml ${WAYLAND_OUTPUT_DIR}/xdg-output-unstable-v1-protocol.c)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/fractional-scale-v1-protocol.h
        COMMAND ${WaylandScanner} client-header ${WAYLAND_PROTOCOLS_DIR}/staging/fractional-scale/fractional-scale-v1.xml ${WAYLAND_OUTPUT_DIR}/fractional-scale-v1-protocol.h)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/fractional-scale-v1-protocol.c
        COMMAND ${WaylandScanner} private-code ${WAYLAND_PROTOCOLS_DIR}/staging/fractional-scale/fractional-scale-v1.xml ${WAYLAND_OUTPUT_DIR}/fractional-scale-v1-protocol.c)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/viewporter-protocol.h
        COMMAND ${WaylandScanner} client-header ${WAYLAND_PROTOCOLS_DIR}/stable/viewporter/viewporter.xml ${WAYLAND_OUTPUT_DIR}/viewporter-protocol.h)
    add_custom_command(OUTPUT ${WAYLAND_OUTPUT_DIR}/viewporter-protocol.c
        COMMAND ${WaylandScanner} private-code ${WAYLAND_PROTOCOLS_DIR}/stable/viewporter/viewporter.xml ${WAYLAND_OUTPUT_DIR}/viewporter-protocol.c)

    include_directories(${WAYLAND_SUPPORT_INCLUDE_DIRS})
    include_directories(${WAYLAND_OUTPUT_DIR})
    set(WAYLAND_LIBRARIES
        pthread
        wayland-cursor
        wayland-client
        wayland-egl
        ${OPENGL_egl_LIBRARY})
    set(WAYLAND_SOURCES
        src/WallpaperEngine/Render/Drivers/WaylandOpenGLDriver.h
        src/WallpaperEngine/Render/Drivers/WaylandOpenGLDriver.cpp
        src/WallpaperEngine/Render/Drivers/Detectors/WaylandFullScreenDetector.cpp
        src/WallpaperEngine/Render/Drivers/Detectors/WaylandFullScreenDetector.h
        src/WallpaperEngine/Render/Drivers/Detectors/WaylandPause.h
        src/WallpaperEngine/Render/Drivers/Output/WaylandOutput.cpp
        src/WallpaperEngine/Render/Drivers/Output/WaylandOutput.h
        src/WallpaperEngine/Render/Drivers/Output/WaylandOutputViewport.cpp
        src/WallpaperEngine/Render/Drivers/Output/WaylandOutputViewport.h
        src/WallpaperEngine/Render/Drivers/Output/WaylandOutputSelection.h
        src/WallpaperEngine/Input/Drivers/WaylandMouseInput.cpp
        src/WallpaperEngine/Input/Drivers/WaylandMouseInput.h
        ${WAYLAND_OUTPUT_DIR}/xdg-shell-protocol.c
        ${WAYLAND_OUTPUT_DIR}/xdg-shell-protocol.h
        ${WAYLAND_OUTPUT_DIR}/wlr-foreign-toplevel-management-unstable-v1-protocol.c
        ${WAYLAND_OUTPUT_DIR}/wlr-foreign-toplevel-management-unstable-v1-protocol.h
        ${WAYLAND_OUTPUT_DIR}/wlr-layer-shell-unstable-v1-protocol.c
        ${WAYLAND_OUTPUT_DIR}/wlr-layer-shell-unstable-v1-protocol.h
        ${WAYLAND_OUTPUT_DIR}/xdg-output-unstable-v1-protocol.c
        ${WAYLAND_OUTPUT_DIR}/xdg-output-unstable-v1-protocol.h
        ${WAYLAND_OUTPUT_DIR}/fractional-scale-v1-protocol.c
        ${WAYLAND_OUTPUT_DIR}/fractional-scale-v1-protocol.h
        ${WAYLAND_OUTPUT_DIR}/viewporter-protocol.c
        ${WAYLAND_OUTPUT_DIR}/viewporter-protocol.h)
endif()

if(X11_FOUND)
    if(NOT X11_Xrandr_FOUND)
        message(WARNING "X11 support disabled. Xrandr package is missing")
        set(X11_SUPPORT_FOUND FALSE)
    elseif(NOT X11_xf86vmode_FOUND)
        message(WARNING "X11 support disabled. Xxf86vm package is missing")
        set(X11_SUPPORT_FOUND FALSE)
    else()
        message("X11 support enabled")
        set(X11_SUPPORT_FOUND TRUE)
    endif()
endif()

if(X11_SUPPORT_FOUND)
    include_directories(${X11_INCLUDE_DIR} ${XRANDR_INCLUDE_DIR})

    set(X11_LIBRARIES
        ${X11_LIBRARIES}
        ${X11_Xrandr_LIB})
    set(X11_SOURCES
        src/WallpaperEngine/Render/Drivers/Output/X11Output.cpp
        src/WallpaperEngine/Render/Drivers/Output/X11Output.h
        src/WallpaperEngine/Render/Drivers/Detectors/X11FullScreenDetector.cpp
        src/WallpaperEngine/Render/Drivers/Detectors/X11FullScreenDetector.h)
    SET(X11_INCLUDES
        ${X11_INCLUDE_DIR}
        ${XRANDR_INCLUDE_DIR})
    set(CMAKE_REQUIRED_LIBRARIES ${X11_LIBRARIES})
endif()

if(DEMOMODE)
    set(DEMOMODE_SOURCES
        src/recording.cpp
        src/recording.h)
    message(WARNING "Enabling demo mode will automatically record 5 seconds and stop the software. This is used internally to produce the video seen on the website as a sort of status report")
endif()
if(NOT WAYLAND_SUPPORT_FOUND AND NOT X11_SUPPORT_FOUND)
    message(WARNING "No window server detected at build time. You will only be able to preview backgrounds")
endif()

add_library(ceflib SHARED IMPORTED)
set_target_properties(ceflib
        PROPERTIES IMPORTED_LOCATION ${TARGET_OUTPUT_DIRECTORY}/libcef.so)

ADD_LOGICAL_TARGET(libcef_lib "${CEF_LIB_DEBUG}" "${CEF_LIB_RELEASE}")
PRINT_CEF_CONFIG()

# Embed scene-script builtins (builtins.js) into a generated header, so the JS can
# live in its own file (lint/syntax-highlight friendly) instead of an inline literal.
# Added to the global include_directories so both the library and the tests target
# (which recompiles the common sources) can find the generated header.
set(WPENGINE_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(WPENGINE_BUILTINS_JS "${CMAKE_CURRENT_SOURCE_DIR}/src/WallpaperEngine/Scripting/resources/builtins.js")
file(READ "${WPENGINE_BUILTINS_JS}" WPENGINE_SCRIPT_BUILTINS)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/WallpaperEngine/Scripting/resources/Builtins.generated.h.in"
    "${WPENGINE_GENERATED_DIR}/WallpaperEngine/Scripting/Builtins.generated.h"
    @ONLY)
# re-run configuration (regenerating the header) whenever the .js changes
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${WPENGINE_BUILTINS_JS}")

include_directories(
    ${WPENGINE_GENERATED_DIR}
    src
    ${LWPE_GLSLANG_INCLUDE_DIRS}
    ${LWPE_SPIRV_CROSS_INCLUDE_DIRS}
    src/External/MimeTypes
    ${LWPE_JSON_INCLUDE_DIRS}
    ${LWPE_STB_INCLUDE_DIRS}
    ${LWPE_KISSFFT_INCLUDE_DIRS}
    ${LWPE_QJS_INCLUDE_DIRS}
    ${LWPE_ARGPARSE_INCLUDE_DIRS}
    ${MPV_INCLUDE_DIR}
    ${GLEW_INCLUDE_DIR}
    ${LZ4_INCLUDE_DIR}
    ${SDL2_INCLUDE_DIRS}
    ${FFMPEG_INCLUDE_DIR}
    ${PULSEAUDIO_INCLUDE_DIR}
    ${CEF_INCLUDE_PATH}
    ${CMAKE_SOURCE_DIR}
    ${X11_INCLUDES}
    ${DBUS_INCLUDE_DIRS})

set(COMMON_SOURCES
    src/External/MimeTypes/MimeTypes.cpp
    src/External/MimeTypes/MimeTypes.h

    src/Steam/FileSystem/FileSystem.cpp
    src/Steam/FileSystem/FileSystem.h

    src/WallpaperEngine/Logging/Log.cpp
    src/WallpaperEngine/Logging/Log.h

    src/WallpaperEngine/Debugging/CallStack.cpp
    src/WallpaperEngine/Debugging/CallStack.h

    src/WallpaperEngine/Application/ApplicationContext.cpp
    src/WallpaperEngine/Application/ApplicationContext.h
    src/WallpaperEngine/Application/PauseSignals.cpp
    src/WallpaperEngine/Application/PauseSignals.h
    src/WallpaperEngine/Application/RuntimeConfig.cpp
    src/WallpaperEngine/Application/RuntimeConfig.h
    src/WallpaperEngine/Application/RuntimeControl.cpp
    src/WallpaperEngine/Application/RuntimeControl.h
    src/WallpaperEngine/Application/ShellCompletions.cpp
    src/WallpaperEngine/Application/ShellCompletions.h
    src/WallpaperEngine/Application/WallpaperApplication.cpp
    src/WallpaperEngine/Application/WallpaperApplication.h

    src/WallpaperEngine/Assets/AssetLoadException.cpp
    src/WallpaperEngine/Assets/AssetLoadException.h
    src/WallpaperEngine/Assets/AssetLocator.cpp
    src/WallpaperEngine/Assets/AssetLocator.h

    src/WallpaperEngine/FileSystem/Container.h
    src/WallpaperEngine/FileSystem/Container.cpp
    src/WallpaperEngine/FileSystem/Adapters/Types.h
    src/WallpaperEngine/FileSystem/Adapters/Directory.cpp
    src/WallpaperEngine/FileSystem/Adapters/Directory.h
    src/WallpaperEngine/FileSystem/Adapters/Package.cpp
    src/WallpaperEngine/FileSystem/Adapters/Package.h
    src/WallpaperEngine/FileSystem/Adapters/Virtual.cpp
    src/WallpaperEngine/FileSystem/Adapters/Virtual.h
    src/WallpaperEngine/FileSystem/Adapters/MediaCover.h
    src/WallpaperEngine/FileSystem/Adapters/MediaCover.cpp

    src/WallpaperEngine/Audio/Drivers/Recorders/PulseAudioPlaybackRecorder.cpp
    src/WallpaperEngine/Audio/Drivers/Recorders/PulseAudioPlaybackRecorder.h
    src/WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.cpp
    src/WallpaperEngine/Audio/Drivers/Recorders/PlaybackRecorder.h

    src/WallpaperEngine/Audio/Drivers/Detectors/PulseAudioPlayingDetector.cpp
    src/WallpaperEngine/Audio/Drivers/Detectors/PulseAudioPlayingDetector.h
    src/WallpaperEngine/Audio/Drivers/Detectors/AudioPlayingDetector.cpp
    src/WallpaperEngine/Audio/Drivers/Detectors/AudioPlayingDetector.h

    src/WallpaperEngine/Audio/Drivers/AudioDriver.cpp
    src/WallpaperEngine/Audio/Drivers/AudioDriver.h
    src/WallpaperEngine/Audio/Drivers/SDLAudioDriver.cpp
    src/WallpaperEngine/Audio/Drivers/SDLAudioDriver.h
    src/WallpaperEngine/Audio/AudioContext.cpp
    src/WallpaperEngine/Audio/AudioContext.h
    src/WallpaperEngine/Audio/AudioStream.cpp
    src/WallpaperEngine/Audio/AudioStream.h

    src/WallpaperEngine/Input/InputContext.cpp
    src/WallpaperEngine/Input/InputContext.h
    src/WallpaperEngine/Input/MouseInput.h
    src/WallpaperEngine/Input/Drivers/GLFWMouseInput.cpp
    src/WallpaperEngine/Input/Drivers/GLFWMouseInput.h

    src/WallpaperEngine/Media/MediaSource.h
    src/WallpaperEngine/Media/MediaSource.cpp
    src/WallpaperEngine/Media/DBusMediaSource.h
    src/WallpaperEngine/Media/DBusMediaSource.cpp
    src/WallpaperEngine/Media/NullMediaSource.h

    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariable.h
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariable.cpp
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.h
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableFloat.cpp
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableInteger.h
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableInteger.cpp
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector2.h
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector2.cpp
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector3.h
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector3.cpp
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.h
    src/WallpaperEngine/Render/Shaders/Variables/ShaderVariableVector4.cpp

    src/WallpaperEngine/Render/Shaders/Shader.h
    src/WallpaperEngine/Render/Shaders/Shader.cpp
    src/WallpaperEngine/Render/Shaders/ShaderUnit.cpp
    src/WallpaperEngine/Render/Shaders/ShaderUnit.h
    src/WallpaperEngine/Render/Shaders/GLSLContext.cpp
    src/WallpaperEngine/Render/Shaders/GLSLContext.h
    src/WallpaperEngine/Render/Shaders/ShaderCache.cpp
    src/WallpaperEngine/Render/Shaders/ShaderCache.h

    src/WallpaperEngine/Render/Helpers/ContextAware.cpp
    src/WallpaperEngine/Render/Helpers/ContextAware.h

    src/WallpaperEngine/Render/Drivers/VideoFactories.cpp
    src/WallpaperEngine/Render/Drivers/VideoFactories.h

    src/WallpaperEngine/Render/Drivers/Detectors/FullScreenDetector.cpp
    src/WallpaperEngine/Render/Drivers/Detectors/FullScreenDetector.h

    src/WallpaperEngine/Render/Drivers/Output/Output.cpp
    src/WallpaperEngine/Render/Drivers/Output/Output.h
    src/WallpaperEngine/Render/Drivers/Output/GLFWWindowOutput.cpp
    src/WallpaperEngine/Render/Drivers/Output/GLFWWindowOutput.h
    src/WallpaperEngine/Render/Drivers/Output/GLFWOutputViewport.cpp
    src/WallpaperEngine/Render/Drivers/Output/GLFWOutputViewport.h
    src/WallpaperEngine/Render/Drivers/Output/OutputViewport.cpp
    src/WallpaperEngine/Render/Drivers/Output/OutputViewport.h
    src/WallpaperEngine/Render/Drivers/GLFWOpenGLDriver.h
    src/WallpaperEngine/Render/Drivers/GLFWOpenGLDriver.cpp
    src/WallpaperEngine/Render/Drivers/VideoDriver.h
    src/WallpaperEngine/Render/Drivers/VideoDriver.cpp
    src/WallpaperEngine/Render/RenderContext.h
    src/WallpaperEngine/Render/RenderContext.cpp
    src/WallpaperEngine/Render/TextureCache.h
    src/WallpaperEngine/Render/TextureCache.cpp
    src/WallpaperEngine/Render/FBOProvider.cpp
    src/WallpaperEngine/Render/FBOProvider.h

    src/WallpaperEngine/Render/Helpers/ContextAware.cpp
    src/WallpaperEngine/Render/Helpers/ContextAware.h

    src/WallpaperEngine/Render/CWallpaper.h
    src/WallpaperEngine/Render/CWallpaper.cpp
    src/WallpaperEngine/Render/OutputBlit.h
    src/WallpaperEngine/Render/WallpaperState.h
    src/WallpaperEngine/Render/WallpaperState.cpp
    src/WallpaperEngine/Render/Wallpapers/CScene.h
    src/WallpaperEngine/Render/Wallpapers/CScene.cpp
    src/WallpaperEngine/Render/Wallpapers/CVideo.h
    src/WallpaperEngine/Render/Wallpapers/CVideo.cpp
    src/WallpaperEngine/Render/Wallpapers/CWeb.h
    src/WallpaperEngine/Render/Wallpapers/CWeb.cpp
    src/WallpaperEngine/Render/Camera.h
    src/WallpaperEngine/Render/Camera.cpp
    src/WallpaperEngine/Render/CObject.h
    src/WallpaperEngine/Render/CObject.cpp
    src/WallpaperEngine/Render/CTexture.cpp
    src/WallpaperEngine/Render/CTexture.h
    src/WallpaperEngine/Render/AlbumTexture.h
    src/WallpaperEngine/Render/AlbumTexture.cpp
    src/WallpaperEngine/Render/TextureProvider.h

    src/WallpaperEngine/Render/Objects/CRenderable.cpp
    src/WallpaperEngine/Render/Objects/CRenderable.h
    src/WallpaperEngine/Render/Objects/CImage.h
    src/WallpaperEngine/Render/Objects/CImage.cpp
    src/WallpaperEngine/Render/Objects/CSound.h
    src/WallpaperEngine/Render/Objects/CSound.cpp
    src/WallpaperEngine/Render/Objects/CParticle.h
    src/WallpaperEngine/Render/Objects/CParticle.cpp
    src/WallpaperEngine/Render/Objects/CText.h
    src/WallpaperEngine/Render/Objects/CText.cpp

    src/WallpaperEngine/Render/CFBO.h
    src/WallpaperEngine/Render/CFBO.cpp
    src/WallpaperEngine/Render/Objects/Effects/CPass.h
    src/WallpaperEngine/Render/Objects/Effects/CPass.cpp
    src/WallpaperEngine/Render/Objects/Effects/EffectBounds.h
    src/WallpaperEngine/Render/Objects/Effects/EffectBounds.cpp
    src/WallpaperEngine/Render/Objects/Effects/EffectFusion.h
    src/WallpaperEngine/Render/Objects/Effects/EffectFusion.cpp

    src/WallpaperEngine/WebBrowser/CEF/RenderHandler.cpp
    src/WallpaperEngine/WebBrowser/CEF/RenderHandler.h
    src/WallpaperEngine/WebBrowser/CEF/BrowserClient.cpp
    src/WallpaperEngine/WebBrowser/CEF/BrowserClient.h
    src/WallpaperEngine/WebBrowser/CEF/BrowserApp.cpp
    src/WallpaperEngine/WebBrowser/CEF/BrowserApp.h
    src/WallpaperEngine/WebBrowser/CEF/SubprocessApp.cpp
    src/WallpaperEngine/WebBrowser/CEF/SubprocessApp.h
    src/WallpaperEngine/WebBrowser/CEF/WPSchemeHandlerFactory.cpp
    src/WallpaperEngine/WebBrowser/CEF/WPSchemeHandlerFactory.h
    src/WallpaperEngine/WebBrowser/CEF/WPSchemeHandler.cpp
    src/WallpaperEngine/WebBrowser/CEF/WPSchemeHandler.h
    src/WallpaperEngine/WebBrowser/WebBrowserContext.cpp
    src/WallpaperEngine/WebBrowser/WebBrowserContext.h

    src/WallpaperEngine/Data/Assets/Types.h
    src/WallpaperEngine/Data/Assets/Texture.h
    src/WallpaperEngine/Data/Assets/Package.h
    src/WallpaperEngine/Data/Model/Types.h
    src/WallpaperEngine/Data/Model/Project.h
    src/WallpaperEngine/Data/Model/Wallpaper.h
    src/WallpaperEngine/Data/Model/Object.h
    src/WallpaperEngine/Data/Model/Material.h
    src/WallpaperEngine/Data/Model/Effect.h
    src/WallpaperEngine/Data/Model/Model.h
    src/WallpaperEngine/Data/Model/UserSetting.h
    src/WallpaperEngine/Data/Model/DynamicValue.h
    src/WallpaperEngine/Data/Model/DynamicValue.cpp
    src/WallpaperEngine/Data/Model/Property.h
    src/WallpaperEngine/Data/Utils/TypeCaster.h
    src/WallpaperEngine/Data/Utils/BinaryReader.cpp
    src/WallpaperEngine/Data/Utils/BinaryReader.h
    src/WallpaperEngine/Data/Utils/MemoryStream.h
    src/WallpaperEngine/Data/Utils/SFINAE.h
    src/WallpaperEngine/Data/Parsers/DynamicValueParser.h
    src/WallpaperEngine/Data/Parsers/DynamicValueParser.cpp
    src/WallpaperEngine/Data/Parsers/EffectParser.cpp
    src/WallpaperEngine/Data/Parsers/EffectParser.h
    src/WallpaperEngine/Data/Parsers/ProjectParser.cpp
    src/WallpaperEngine/Data/Parsers/ProjectParser.h
    src/WallpaperEngine/Data/Parsers/WallpaperParser.cpp
    src/WallpaperEngine/Data/Parsers/WallpaperParser.h
    src/WallpaperEngine/Data/Parsers/UserSettingParser.cpp
    src/WallpaperEngine/Data/Parsers/UserSettingParser.h
    src/WallpaperEngine/Data/Parsers/ObjectParser.cpp
    src/WallpaperEngine/Data/Parsers/ObjectParser.h
    src/WallpaperEngine/Data/Parsers/MaterialParser.cpp
    src/WallpaperEngine/Data/Parsers/MaterialParser.h
    src/WallpaperEngine/Data/Parsers/ModelParser.cpp
    src/WallpaperEngine/Data/Parsers/ModelParser.h
    src/WallpaperEngine/Data/Parsers/ShaderConstantParser.cpp
    src/WallpaperEngine/Data/Parsers/ShaderConstantParser.h
    src/WallpaperEngine/Data/Parsers/PackageParser.cpp
    src/WallpaperEngine/Data/Parsers/PackageParser.h
    src/WallpaperEngine/Data/Parsers/PropertyParser.cpp
    src/WallpaperEngine/Data/Parsers/PropertyParser.h
    src/WallpaperEngine/Data/Parsers/TextureParser.cpp
    src/WallpaperEngine/Data/Parsers/TextureParser.h
    src/WallpaperEngine/Data/Builders/ColorBuilder.h
    src/WallpaperEngine/Data/Builders/ColorBuilder.cpp
    src/WallpaperEngine/Data/Builders/UserSettingBuilder.h
    src/WallpaperEngine/Data/Builders/VectorBuilder.cpp
    src/WallpaperEngine/Data/Builders/VectorBuilder.h
    src/WallpaperEngine/Data/Dumpers/StringPrinter.cpp
    src/WallpaperEngine/Data/Dumpers/StringPrinter.h
    src/WallpaperEngine/Data/JSON.cpp

    src/WallpaperEngine/VideoPlayback/MPV/GLPlayer.cpp
    src/WallpaperEngine/VideoPlayback/MPV/GLPlayer.h
    src/WallpaperEngine/VideoPlayback/MPV/MemoryStreamProtocol.cpp
    src/WallpaperEngine/VideoPlayback/MPV/MemoryStreamProtocol.h

    src/WallpaperEngine/Scripting/Adapters/ObjectAdapter.h
    src/WallpaperEngine/Scripting/Adapters/ObjectAdapter.cpp
    src/WallpaperEngine/Scripting/Adapters/VectorAdapter.h
    src/WallpaperEngine/Scripting/Adapters/VectorAdapter.cpp
    src/WallpaperEngine/Scripting/Adapters/ScriptableObjectAdapter.h
    src/WallpaperEngine/Scripting/Adapters/ScriptableObjectAdapter.cpp

    src/WallpaperEngine/Scripting/Modules/ColorModule.h
    src/WallpaperEngine/Scripting/Modules/ColorModule.cpp
    src/WallpaperEngine/Scripting/Modules/MathModule.h
    src/WallpaperEngine/Scripting/Modules/MathModule.cpp
    src/WallpaperEngine/Scripting/Modules/ScriptModule.h
    src/WallpaperEngine/Scripting/Modules/ScriptModule.cpp

    src/WallpaperEngine/Scripting/ConsoleObject.h
    src/WallpaperEngine/Scripting/ConsoleObject.cpp
    src/WallpaperEngine/Scripting/EngineObject.h
    src/WallpaperEngine/Scripting/EngineObject.cpp
    src/WallpaperEngine/Scripting/InputObject.h
    src/WallpaperEngine/Scripting/InputObject.cpp
    src/WallpaperEngine/Scripting/SceneObject.h
    src/WallpaperEngine/Scripting/SceneObject.cpp
    src/WallpaperEngine/Scripting/ScriptEngine.h
    src/WallpaperEngine/Scripting/ScriptPropertiesObject.h
    src/WallpaperEngine/Scripting/ScriptPropertiesObject.cpp
    src/WallpaperEngine/Scripting/ScriptEngine.cpp
    src/WallpaperEngine/Scripting/ScriptableObject.h
    src/WallpaperEngine/Scripting/ScriptableObject.cpp

    src/WallpaperEngine/Maths.h
    src/WallpaperEngine/Maths.cpp)

if(BUILD_TESTING)
    add_executable(
        tests

        ${COMMON_SOURCES}

        src/WallpaperEngine/Testing/Cases/Example.cpp
        src/WallpaperEngine/Testing/Cases/JsonOptional.cpp
        src/WallpaperEngine/Testing/Render/TestingOpenGLDriver.cpp
        src/WallpaperEngine/Testing/Render/TestingOpenGLDriver.h
        src/WallpaperEngine/Testing/Input/TestingMouseInput.cpp
        src/WallpaperEngine/Testing/Input/TestingMouseInput.h
        src/WallpaperEngine/Testing/Harnesses/RenderHarness.cpp
        src/WallpaperEngine/Testing/Harnesses/RenderHarness.h
        src/WallpaperEngine/Testing/Cases/MouseCoordinates.cpp
        src/WallpaperEngine/Testing/Cases/PropertyParser.cpp
        src/WallpaperEngine/Testing/Cases/ShaderUnit.cpp
        src/WallpaperEngine/Testing/Cases/WallpaperScaling.cpp
        src/WallpaperEngine/Testing/Cases/PulseAudioPlayingDetector.cpp
        src/WallpaperEngine/Testing/Cases/AudioSpectrum.cpp
        src/WallpaperEngine/Testing/Cases/PlaylistTiming.cpp
        src/WallpaperEngine/Testing/Cases/AlbumTextureBounds.cpp
        src/WallpaperEngine/Testing/Cases/TextPadding.cpp
        src/WallpaperEngine/Testing/Cases/MediaSourceThrottle.cpp
        src/WallpaperEngine/Testing/Cases/MediaSourceFallback.cpp
        src/WallpaperEngine/Testing/Cases/WaylandOutputSelection.cpp
        src/WallpaperEngine/Testing/Cases/PauseSignals.cpp
        src/WallpaperEngine/Testing/Cases/BinaryParserHardening.cpp
        src/WallpaperEngine/Testing/Cases/ShaderStrayEndif.cpp
        src/WallpaperEngine/Testing/Cases/PropertyAnimation.cpp
        src/WallpaperEngine/Testing/Cases/BasePassCache.cpp
        src/WallpaperEngine/Testing/Cases/OutputBlit.cpp
        src/WallpaperEngine/Testing/Cases/ScriptSource.cpp
        src/WallpaperEngine/Testing/Cases/ScriptValue.cpp
        src/WallpaperEngine/Testing/Cases/TextLayout.cpp
        src/WallpaperEngine/Testing/Cases/CompositeSize.cpp
        src/WallpaperEngine/Testing/Cases/PuppetUv.cpp
        src/WallpaperEngine/Testing/Cases/ParticleOverride.cpp
        src/WallpaperEngine/Testing/Cases/WaylandPause.cpp
        src/WallpaperEngine/Testing/Cases/VectorBuilder.cpp
        src/WallpaperEngine/Testing/Cases/VisualEffects.cpp
        src/WallpaperEngine/Testing/Cases/RuntimeConfig.cpp
        src/WallpaperEngine/Testing/Cases/SceneBackground.cpp
        src/WallpaperEngine/Testing/Cases/VideoMemoryStream.cpp
        src/WallpaperEngine/Testing/Cases/VirtualFile.cpp
        src/WallpaperEngine/Testing/Cases/ShaderOutput.cpp
        src/WallpaperEngine/Testing/Cases/ParticleFilter.cpp
        src/WallpaperEngine/Testing/Cases/EffectFilter.cpp
        src/WallpaperEngine/Testing/Cases/VideoPacing.cpp
        src/WallpaperEngine/Testing/Cases/FramePacing.cpp
        src/WallpaperEngine/Testing/Cases/FramebufferAllocation.cpp
        src/WallpaperEngine/Testing/Cases/EffectBounds.cpp
        src/WallpaperEngine/Testing/Cases/EffectFusion.cpp
        src/WallpaperEngine/Testing/Cases/CursorSize.cpp
        src/WallpaperEngine/Testing/Cases/AudioSeek.cpp
        src/WallpaperEngine/Testing/Cases/AudioStream.cpp
        src/WallpaperEngine/Testing/Cases/ShaderCache.cpp
        src/WallpaperEngine/Testing/Cases/ShellCompletions.cpp)
endif()

add_library(
    linux-wallpaperengine-lib SHARED

    ${COMMON_SOURCES}
    ${WAYLAND_SOURCES}
    ${X11_SOURCES}
    ${DEMOMODE_SOURCES})

target_link_libraries (linux-wallpaperengine-lib PUBLIC
    ${OPENGL_LIBRARIES}
    GLEW::GLEW
    ${GLUT_LIBRARIES}
    ${ZLIB_LIBRARIES}
    ${LZ4_LIBRARY}
    ${SDL2_LIBRARIES}
    ${FFMPEG_LIBRARIES}
    ${MPV_LIBRARY}
    ${PULSEAUDIO_LIBRARY}
    Freetype::Freetype
    ${WAYLAND_LIBRARIES}
    ${X11_LIBRARIES}
    ${DBUS_LIBRARIES}
    ${LWPE_KISSFFT_LIBS}
    ${LWPE_GLSLANG_LIBS}
    ${LWPE_SPIRV_CROSS_LIBS}
    glfw
    libcef_lib
    libcef_dll_wrapper
    ${LWPE_QJS_LIBS})

if (BUILD_TESTING)
    if(WAYLAND_SUPPORT_FOUND)
        target_sources(tests PRIVATE src/WallpaperEngine/Testing/Cases/WaylandSeat.cpp)
    endif()
    target_link_libraries (tests PRIVATE
        Catch2::Catch2WithMain
        ${OPENGL_LIBRARIES}
        GLEW::GLEW
        ${GLUT_LIBRARIES}
        ${ZLIB_LIBRARIES}
        ${LZ4_LIBRARY}
        ${SDL2_LIBRARIES}
        ${FFMPEG_LIBRARIES}
        ${MPV_LIBRARY}
        ${PULSEAUDIO_LIBRARY}
        Freetype::Freetype
        ${WAYLAND_LIBRARIES}
        ${X11_LIBRARIES}
        ${DBUS_LIBRARIES}
        ${LWPE_KISSFFT_LIBS}
        ${LWPE_GLSLANG_LIBS}
        ${LWPE_SPIRV_CROSS_LIBS}
        glfw
        libcef_lib
        libcef_dll_wrapper
        ${LWPE_QJS_LIBS})
endif()

target_compile_definitions(linux-wallpaperengine-lib PUBLIC ERRORONLY=${ERRORONLY})
target_compile_definitions(linux-wallpaperengine-lib PUBLIC DEMOMODE=${DEMOMODE})

if(CEF_NO_SANDBOX)
    target_compile_definitions(linux-wallpaperengine-lib PUBLIC CEF_NO_SANDBOX)
    message(STATUS "CEF_NO_SANDBOX=ON (settings.no_sandbox and --no-sandbox/--disable-gpu-sandbox)")
else()
    message(STATUS "CEF_NO_SANDBOX=OFF (Chromium sandbox enabled; requires setuid chrome-sandbox)")
endif()

if (BUILD_TESTING)
    # tests should give as much output as possible
    target_compile_definitions(tests PRIVATE ERRORONLY=0)
    target_compile_definitions(tests PRIVATE DEMOMODE=0)
endif()

if(X11_SUPPORT_FOUND)
    target_compile_definitions(linux-wallpaperengine-lib PUBLIC ENABLE_X11)

    # make sure some of the X11 functions we'll use are available
    include(CheckLibraryExists)
    check_function_exists(XSetIOErrorExitHandler HAVE_XSETIOERROREXITHANDLER)

    if(HAVE_XSETIOERROREXITHANDLER)
        target_compile_definitions(linux-wallpaperengine-lib PUBLIC HAVE_XSETIOERROREXITHANDLER=1)
    endif()

    # GLFW builds without the X11 backend (3.3 for Wayland) don't provide the X11 native API
    check_library_exists(glfw glfwGetX11Window "" HAVE_GLFWGETX11WINDOW)

    if(HAVE_GLFWGETX11WINDOW)
        target_compile_definitions(linux-wallpaperengine-lib PUBLIC HAVE_GLFWGETX11WINDOW=1)
    endif()
endif()

if(WAYLAND_SUPPORT_FOUND)
    target_compile_definitions(linux-wallpaperengine-lib PUBLIC ENABLE_WAYLAND)
endif()

if(WAYLAND_SUPPORT_FOUND AND NOT X11_SUPPORT_FOUND)
    target_compile_definitions(linux-wallpaperengine-lib PUBLIC GLEW_EGL)
endif()

target_include_directories(linux-wallpaperengine-lib PUBLIC
    src
    ${LWPE_GLSLANG_INCLUDE_DIRS}
    ${LWPE_SPIRV_CROSS_INCLUDE_DIRS}
    src/External/MimeTypes
    ${LWPE_JSON_INCLUDE_DIRS}
    ${LWPE_STB_INCLUDE_DIRS}
    ${LWPE_KISSFFT_INCLUDE_DIRS}
    ${LWPE_QJS_INCLUDE_DIRS}
    ${LWPE_ARGPARSE_INCLUDE_DIRS}
    ${MPV_INCLUDE_DIR}
    ${GLEW_INCLUDE_DIR}
    ${LZ4_INCLUDE_DIR}
    ${SDL2_INCLUDE_DIRS}
    ${FFMPEG_INCLUDE_DIR}
    ${PULSEAUDIO_INCLUDE_DIR}
    ${CEF_INCLUDE_PATH}
    ${CMAKE_SOURCE_DIR}
    ${X11_INCLUDES}
    ${WAYLAND_OUTPUT_DIR})

if(LWPE_USE_SYSTEM_CEF)
    target_compile_definitions(linux-wallpaperengine-lib PUBLIC LWE_SYSTEM_CEF_RESOURCE_DIR="${CEF_SYSTEM_DIR}")
endif()

COPY_FILES(linux-wallpaperengine-lib "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR}" "${TARGET_OUTPUT_DIRECTORY}")
COPY_FILES(linux-wallpaperengine-lib "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${TARGET_OUTPUT_DIRECTORY}")
# remove the vulkan lib as chromium includes a broken libvulkan.so.1 with it
if(NOT LWPE_USE_SYSTEM_CEF)
    file(REMOVE "${CEF_BINARY_DIR}/libvulkan.so.1")
endif()
set_target_properties(linux-wallpaperengine-lib PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY ${TARGET_OUTPUT_DIRECTORY})

add_dependencies(linux-wallpaperengine-lib libcef_dll_wrapper ${LWPE_SHADER_DEP_TARGETS})
# custom version of cef's SET_EXECUTABLE_TARGET_PROPERTIES that fixes C files being compiled with the wrong parameters
REPLACED_SET_EXECUTABLE_TARGET_PROPERTIES(linux-wallpaperengine-lib)

add_executable(linux-wallpaperengine
    src/main.cpp)

# libcef must load *before* libc so Chromium's close() interposer can resolve
# via dlsym(RTLD_NEXT, "close"). Without this, every web wallpaper dies with
# "close symbol missing" + SIGTRAP (upstream issue #628).
# Force an early DT_NEEDED entry; --as-needed would otherwise drop it because
# main.cpp does not reference CEF symbols directly.
if(LWPE_USE_SYSTEM_CEF)
    target_link_options(linux-wallpaperengine PRIVATE
	"LINKER:--push-state,--no-as-needed"
	"${CEF_LIBRARY}"
	"LINKER:--pop-state"
    )
else()
    target_link_options(linux-wallpaperengine PRIVATE
	"LINKER:--push-state,--no-as-needed"
	"${TARGET_OUTPUT_DIRECTORY}/libcef.so"
	"LINKER:--pop-state"
    )
endif()
# Run from the build tree with the libcef copy in output/, next to icudtl.dat and the .pak
# files. Otherwise the CEF SDK's Release/ folder comes first and ICU data can't be found.
if(LWPE_USE_SYSTEM_CEF)
    set_target_properties(linux-wallpaperengine PROPERTIES BUILD_RPATH "${TARGET_OUTPUT_DIRECTORY};${CEF_SYSTEM_DIR}")
else()
    set_target_properties(linux-wallpaperengine PROPERTIES BUILD_RPATH "${TARGET_OUTPUT_DIRECTORY}")
endif()
target_link_libraries (linux-wallpaperengine PUBLIC linux-wallpaperengine-lib)

add_custom_command(TARGET linux-wallpaperengine POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E rm -f "${TARGET_OUTPUT_DIRECTORY}/lwpectl"
    COMMAND ${CMAKE_COMMAND} -E create_symlink linux-wallpaperengine "${TARGET_OUTPUT_DIRECTORY}/lwpectl"
)

# Install the main executable and shared library via install(TARGETS)
# so that CMake automatically strips/replaces the build-time RPATH.
install(TARGETS linux-wallpaperengine
    RUNTIME DESTINATION .
)
install(CODE "execute_process(COMMAND \${CMAKE_COMMAND} -E rm -f \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/lwpectl\" COMMAND \${CMAKE_COMMAND} -E create_symlink linux-wallpaperengine \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/lwpectl\")")
install(TARGETS linux-wallpaperengine-lib
    LIBRARY DESTINATION .
)

# Install everything else from the output directory (CEF resources, helper binaries, etc.)
# but exclude the files already handled by install(TARGETS) above.
# USE_SOURCE_PERMISSIONS keeps chrome-sandbox and the other helper binaries executable
install(DIRECTORY ${TARGET_OUTPUT_DIRECTORY}/ DESTINATION .
    USE_SOURCE_PERMISSIONS
    PATTERN "linux-wallpaperengine" EXCLUDE
    PATTERN "liblinux-wallpaperengine-lib.so" EXCLUDE
)
