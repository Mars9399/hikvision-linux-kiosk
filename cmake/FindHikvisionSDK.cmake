# Locate a vendor-provided HCNetSDK tree without redistributing it.
# Set HIKVISION_SDK_ROOT to the extracted Linux SDK directory.

set(_hik_hints)
if(HIKVISION_SDK_ROOT)
  list(APPEND _hik_hints "${HIKVISION_SDK_ROOT}")
endif()
if(DEFINED ENV{HIKVISION_SDK_ROOT})
  list(APPEND _hik_hints "$ENV{HIKVISION_SDK_ROOT}")
endif()
list(APPEND _hik_hints
  "${CMAKE_CURRENT_LIST_DIR}/../vendor/hikvision"
  "/opt/hikvision/sdk"
)

find_path(HikvisionSDK_INCLUDE_DIR
  NAMES HCNetSDK.h
  HINTS ${_hik_hints}
  PATH_SUFFIXES include inc headers
)

find_library(HikvisionSDK_LIBRARY
  NAMES hcnetsdk HCNetSDK
  HINTS ${_hik_hints}
  PATH_SUFFIXES lib lib64 Linux64/lib
)

find_library(HikvisionSDK_PLAYCTRL_LIBRARY
  NAMES PlayCtrl
  HINTS ${_hik_hints}
  PATH_SUFFIXES lib lib64 Linux64/lib
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(HikvisionSDK
  REQUIRED_VARS HikvisionSDK_INCLUDE_DIR HikvisionSDK_LIBRARY HikvisionSDK_PLAYCTRL_LIBRARY
  FAIL_MESSAGE "HCNetSDK not found. Extract the official Linux SDK and configure with -DHIKVISION_SDK_ROOT=/path/to/sdk"
)

if(HikvisionSDK_FOUND AND NOT TARGET HikvisionSDK::HCNetSDK)
  add_library(HikvisionSDK::HCNetSDK SHARED IMPORTED)
  set_target_properties(HikvisionSDK::HCNetSDK PROPERTIES
    IMPORTED_LOCATION "${HikvisionSDK_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${HikvisionSDK_INCLUDE_DIR}"
  )
endif()

if(HikvisionSDK_FOUND AND NOT TARGET HikvisionSDK::PlayCtrl)
  add_library(HikvisionSDK::PlayCtrl SHARED IMPORTED)
  set_target_properties(HikvisionSDK::PlayCtrl PROPERTIES
    IMPORTED_LOCATION "${HikvisionSDK_PLAYCTRL_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${HikvisionSDK_INCLUDE_DIR}"
  )
endif()

mark_as_advanced(HikvisionSDK_INCLUDE_DIR HikvisionSDK_LIBRARY)
