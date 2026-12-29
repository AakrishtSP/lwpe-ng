###############################################################################
# CMake module to search for the mpv libraries.
#
# WARNING: This module is experimental work in progress.
#
# Based one FindVLC.cmake by:
# Copyright (c) 2011 Michael Jansen <info@michael-jansen.biz>
# Modified by Tobias Hieta <tobias@hieta.se>
#
# Redistribution and use is allowed according to the terms of the BSD license.
# For details see the accompanying COPYING-CMAKE-SCRIPTS file.
#
###############################################################################

#
### Global Configuration Section
#
SET(_MPV_REQUIRED_VARS MPV_INCLUDE_DIR MPV_LIBRARY)

#
### MPV uses pkgconfig.
#
if(PKG_CONFIG_FOUND)
  pkg_check_modules(PC_MPV QUIET mpv)
endif(PKG_CONFIG_FOUND)

#
### Look for the include files.
#
find_path(
  MPV_INCLUDE_DIR
  NAMES mpv/client.h
  HINTS
      ${PC_MPV_INCLUDEDIR}
      ${PC_MPV_INCLUDE_DIRS} # Unused for MPV but anyway
  DOC "MPV include directory"
)

#
### Look for the libraries
#
set(_MPV_LIBRARY_NAMES mpv)
if(PC_MPV_LIBRARIES)
  set(_MPV_LIBRARY_NAMES ${PC_MPV_LIBRARIES})
endif(PC_MPV_LIBRARIES)

foreach(l ${_MPV_LIBRARY_NAMES})
  find_library(
    MPV_LIBRARY_${l}
    NAMES ${l}
    HINTS
      ${PC_MPV_LIBDIR}
      ${PC_MPV_LIBRARY_DIRS} # Unused for MPV but anyway
    PATH_SUFFIXES lib${LIB_SUFFIX}
  )
  list(APPEND MPV_LIBRARY ${MPV_LIBRARY_${l}})
endforeach()

get_filename_component(_MPV_LIBRARY_DIR ${MPV_LIBRARY_mpv} PATH)
mark_as_advanced(MPV_LIBRARY)

set(MPV_LIBRARY_DIRS _MPV_LIBRARY_DIR)
list(REMOVE_DUPLICATES MPV_LIBRARY_DIRS)

mark_as_advanced(MPV_INCLUDE_DIR)
mark_as_advanced(MPV_LIBRARY_DIRS)
set(MPV_INCLUDE_DIRS ${MPV_INCLUDE_DIR})

#
### Check if everything was found and if the version is sufficient.
#
if(PKG_CONFIG_FOUND)
  set(MPV_VERSION_STRING ${PC_MPV_VERSION})
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(
  MPV
  REQUIRED_VARS ${_MPV_REQUIRED_VARS}
  VERSION_VAR MPV_VERSION_STRING
)

if(MPV_FOUND)
  # GLPlayer uses MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, added in libmpv 0.29.0.
  # The pkg-config version tracks the libmpv API version, not the mpv release, so probe the header.
  include(CheckCXXSourceCompiles)
  set(CMAKE_REQUIRED_INCLUDES ${MPV_INCLUDE_DIR})
  set(CMAKE_REQUIRED_LIBRARIES ${MPV_LIBRARY})
  check_cxx_source_compiles(
    "#include <mpv/render.h>\nint main() { return MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME == 0; }"
    MPV_HAS_RENDER_BLOCK_FOR_TARGET_TIME)
  unset(CMAKE_REQUIRED_INCLUDES)
  unset(CMAKE_REQUIRED_LIBRARIES)

  if(NOT MPV_HAS_RENDER_BLOCK_FOR_TARGET_TIME)
    message(FATAL_ERROR
            "libmpv 0.29.0 or newer is required (MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME not found in ${MPV_INCLUDE_DIR}/mpv/render.h)")
  endif()

  message(STATUS
          "Found MPV: ${MPV_LIBRARY}, ${MPV_INCLUDE_DIR}")
endif()