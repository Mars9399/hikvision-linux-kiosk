# Locate the separately licensed Hikvision SADP SDK.
# Set HIKVISION_SADP_ROOT to the extracted Linux64 SADP SDK directory.

set(_sadp_hints)
if(HIKVISION_SADP_ROOT)
  list(APPEND _sadp_hints "${HIKVISION_SADP_ROOT}")
endif()
if(DEFINED ENV{HIKVISION_SADP_ROOT})
  list(APPEND _sadp_hints "$ENV{HIKVISION_SADP_ROOT}")
endif()
list(APPEND _sadp_hints
  "${CMAKE_CURRENT_LIST_DIR}/../vendor/hikvision-sadp"
  "/opt/hikvision/sadp"
)

find_path(HikvisionSADP_INCLUDE_DIR
  NAMES Sadp.h sadp.h
  HINTS ${_sadp_hints}
  PATH_SUFFIXES include inc headers
)

find_library(HikvisionSADP_LIBRARY
  NAMES Sadp sadp HCSadp HCSADP
  HINTS ${_sadp_hints}
  PATH_SUFFIXES lib lib64 Linux64/lib
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(HikvisionSADP
  REQUIRED_VARS HikvisionSADP_INCLUDE_DIR HikvisionSADP_LIBRARY
  FAIL_MESSAGE "Hikvision SADP SDK not found. Configure with -DHIKVISION_SADP_ROOT=/path/to/sadp-sdk"
)

if(HikvisionSADP_FOUND AND NOT TARGET HikvisionSDK::SADP)
  add_library(HikvisionSDK::SADP SHARED IMPORTED)
  set_target_properties(HikvisionSDK::SADP PROPERTIES
    IMPORTED_LOCATION "${HikvisionSADP_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${HikvisionSADP_INCLUDE_DIR}"
  )
endif()

mark_as_advanced(HikvisionSADP_INCLUDE_DIR HikvisionSADP_LIBRARY)
