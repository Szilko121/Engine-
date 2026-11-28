# Editor-facing integration for the manifest-backed third-party dependencies.
#
# Include this module from editor/CMakeLists.txt after project(). It exposes
# metadata-only/header interface targets for the modern SzRHI/SzRenderer stack;
# it does not add legacy src/Renderer/DX12 sources.

include("${CMAKE_CURRENT_LIST_DIR}/ThirdPartyVersions.cmake")

option(SZ_VERIFY_THIRDPARTY "Verify immutable third-party checkout revisions during CMake configure" ON)
option(SZ_REQUIRE_THIRDPARTY "Fail configuration unless every third-party checkout is exact and clean" OFF)
option(SZ_INCLUDE_DIRECTXGRAPHICSAMPLES_REFERENCE "Expose the Microsoft DirectX Graphics Samples reference target" ON)

set(SZ_THIRDPARTY_ALL_VERIFIED ON)
if(SZ_VERIFY_THIRDPARTY)
    foreach(_sz_dependency IN LISTS SZ_THIRDPARTY_NAMES)
        sz_verify_thirdparty_checkout("${_sz_dependency}")
        if(SZ_THIRDPARTY_VERIFY_RESULT STREQUAL "OK")
            message(STATUS "SzEngine third-party ${_sz_dependency}: verified ${SZ_THIRDPARTY_VERIFY_MESSAGE}")
        elseif(SZ_REQUIRE_THIRDPARTY)
            message(FATAL_ERROR "SzEngine third-party ${_sz_dependency} verification failed:\n${SZ_THIRDPARTY_VERIFY_MESSAGE}")
        else()
            string(REPLACE "\n" "\n  " _sz_verify_detail "${SZ_THIRDPARTY_VERIFY_MESSAGE}")
            message(WARNING "SzEngine third-party ${_sz_dependency} verification failed:\n  ${_sz_verify_detail}")
            set(SZ_THIRDPARTY_ALL_VERIFIED OFF)
        endif()
    endforeach()
else()
    set(SZ_THIRDPARTY_ALL_VERIFIED OFF)
    message(STATUS "SzEngine third-party checkout verification is disabled")
endif()

function(sz_add_thirdparty_interface_target _sz_target _sz_prefix)
    if(TARGET ${_sz_target})
        return()
    endif()
    add_library(${_sz_target} INTERFACE IMPORTED GLOBAL)
    set_property(TARGET ${_sz_target} PROPERTY INTERFACE_LINK_LIBRARIES "")
    set_property(TARGET ${_sz_target} PROPERTY SZ_THIRDPARTY_PREFIX "${_sz_prefix}")
    set_property(TARGET ${_sz_target} PROPERTY SZ_THIRDPARTY_SOURCE_DIR "${${_sz_prefix}_SOURCE_DIR}")
    set_property(TARGET ${_sz_target} PROPERTY SZ_THIRDPARTY_PINNED_COMMIT "${${_sz_prefix}_PINNED_COMMIT}")
    set_property(TARGET ${_sz_target} PROPERTY SZ_THIRDPARTY_RELEASE_TAG "${${_sz_prefix}_RELEASE_TAG}")
endfunction()

# Hillaire is a DX11 sample/reference implementation, not a reusable library.
sz_add_thirdparty_interface_target(SzThirdPartyHillaireAtmosphere SZ_THIRDPARTY_HILLAIREATOSPHERE)
if(IS_DIRECTORY "${SZ_THIRDPARTY_HILLAIREATOSPHERE_SOURCE_DIR}/Application")
    set_property(TARGET SzThirdPartyHillaireAtmosphere PROPERTY
        INTERFACE_INCLUDE_DIRECTORIES "${SZ_THIRDPARTY_HILLAIREATOSPHERE_SOURCE_DIR}/Application")
endif()
add_library(Sz::ThirdParty::HillaireAtmosphere ALIAS SzThirdPartyHillaireAtmosphere)

# Filament public API and backend headers. Link the library target only after
# BuildDependencies.ps1 has produced a binary for the selected configuration.
sz_add_thirdparty_interface_target(SzThirdPartyFilament SZ_THIRDPARTY_FILAMENT)
set(_sz_filament_includes
    "${SZ_THIRDPARTY_FILAMENT_SOURCE_DIR}/filament/include"
    "${SZ_THIRDPARTY_FILAMENT_SOURCE_DIR}/filament/backend/include"
    "${SZ_THIRDPARTY_FILAMENT_SOURCE_DIR}/libs/utils/include"
    "${SZ_THIRDPARTY_FILAMENT_SOURCE_DIR}/libs/math/include"
    "${SZ_THIRDPARTY_FILAMENT_SOURCE_DIR}/libs/image/include"
    "${SZ_THIRDPARTY_FILAMENT_SOURCE_DIR}/libs/ibl/include")
set(_sz_filament_existing_includes "")
foreach(_sz_include IN LISTS _sz_filament_includes)
    if(IS_DIRECTORY "${_sz_include}")
        list(APPEND _sz_filament_existing_includes "${_sz_include}")
    endif()
endforeach()
if(_sz_filament_existing_includes)
    set_property(TARGET SzThirdPartyFilament PROPERTY
        INTERFACE_INCLUDE_DIRECTORIES "${_sz_filament_existing_includes}")
endif()
add_library(Sz::ThirdParty::Filament ALIAS SzThirdPartyFilament)

# Microsoft samples are a source/behavioral reference and are not linked into the engine.
sz_add_thirdparty_interface_target(SzThirdPartyDirectXGraphicsSamples SZ_THIRDPARTY_DIRECTXGRAPHICSAMPLES)
add_library(Sz::ThirdParty::DirectXGraphicsSamples ALIAS SzThirdPartyDirectXGraphicsSamples)

# NVIDIA RTXGI DDGI SDK.
sz_add_thirdparty_interface_target(SzThirdPartyRTXGI SZ_THIRDPARTY_RTXGI)
if(IS_DIRECTORY "${SZ_THIRDPARTY_RTXGI_SOURCE_DIR}/rtxgi-sdk/include")
    set_property(TARGET SzThirdPartyRTXGI PROPERTY
        INTERFACE_INCLUDE_DIRECTORIES "${SZ_THIRDPARTY_RTXGI_SOURCE_DIR}/rtxgi-sdk/include")
endif()
add_library(Sz::ThirdParty::RTXGI ALIAS SzThirdPartyRTXGI)

# NVIDIA NRD public API.
sz_add_thirdparty_interface_target(SzThirdPartyNRD SZ_THIRDPARTY_NRD)
if(IS_DIRECTORY "${SZ_THIRDPARTY_NRD_SOURCE_DIR}/Include")
    set_property(TARGET SzThirdPartyNRD PROPERTY
        INTERFACE_INCLUDE_DIRECTORIES "${SZ_THIRDPARTY_NRD_SOURCE_DIR}/Include")
endif()
add_library(Sz::ThirdParty::NRD ALIAS SzThirdPartyNRD)

# AMD FidelityFX API headers. The SDK's signed loader import library is exposed
# separately so an application can opt in without silently changing link behavior.
sz_add_thirdparty_interface_target(SzThirdPartyFidelityFX SZ_THIRDPARTY_FIDELITYFX)
set(_sz_fidelityfx_includes
    "${SZ_THIRDPARTY_FIDELITYFX_SOURCE_DIR}/Kits/FidelityFX/api/include"
    "${SZ_THIRDPARTY_FIDELITYFX_SOURCE_DIR}/Kits/FidelityFX/upscalers/include"
    "${SZ_THIRDPARTY_FIDELITYFX_SOURCE_DIR}/Kits/FidelityFX/upscalers/fsr3/include"
    "${SZ_THIRDPARTY_FIDELITYFX_SOURCE_DIR}/Kits/FidelityFX/denoisers/include")
set(_sz_fidelityfx_existing_includes "")
foreach(_sz_include IN LISTS _sz_fidelityfx_includes)
    if(IS_DIRECTORY "${_sz_include}")
        list(APPEND _sz_fidelityfx_existing_includes "${_sz_include}")
    endif()
endforeach()
if(_sz_fidelityfx_existing_includes)
    set_property(TARGET SzThirdPartyFidelityFX PROPERTY
        INTERFACE_INCLUDE_DIRECTORIES "${_sz_fidelityfx_existing_includes}")
endif()
add_library(Sz::ThirdParty::FidelityFX ALIAS SzThirdPartyFidelityFX)

set(_sz_fidelityfx_loader "${SZ_THIRDPARTY_FIDELITYFX_SOURCE_DIR}/Kits/FidelityFX/signedbin/amd_fidelityfx_loader_dx12.lib")
if(EXISTS "${_sz_fidelityfx_loader}")
    add_library(SzThirdPartyFidelityFXLoader UNKNOWN IMPORTED GLOBAL)
    set_target_properties(SzThirdPartyFidelityFXLoader PROPERTIES
        IMPORTED_LOCATION "${_sz_fidelityfx_loader}"
        INTERFACE_INCLUDE_DIRECTORIES "${SZ_THIRDPARTY_FIDELITYFX_SOURCE_DIR}/Kits/FidelityFX/api/include")
    add_library(Sz::ThirdParty::FidelityFXLoader ALIAS SzThirdPartyFidelityFXLoader)
endif()

# Optional concrete libraries produced by Scripts/BuildDependencies.ps1.
function(sz_add_optional_imported_library _sz_target _sz_name)
    set(_sz_candidates
        "${SZ_THIRDPARTY_BUILD_ROOT}/${_sz_name}/Release/${_sz_name}.lib"
        "${SZ_THIRDPARTY_BUILD_ROOT}/${_sz_name}/Release/lib/${_sz_name}.lib"
        "${SZ_THIRDPARTY_BUILD_ROOT}/${_sz_name}/${_sz_name}.lib")
    foreach(_sz_candidate IN LISTS _sz_candidates)
        if(EXISTS "${_sz_candidate}")
            add_library(${_sz_target} UNKNOWN IMPORTED GLOBAL)
            set_target_properties(${_sz_target} PROPERTIES IMPORTED_LOCATION "${_sz_candidate}")
            return()
        endif()
    endforeach()
endfunction()

sz_add_optional_imported_library(SzThirdPartyFilamentLibrary filament)
sz_add_optional_imported_library(SzThirdPartyRTXGILibrary rtxgi-d3d12)
sz_add_optional_imported_library(SzThirdPartyNRDLibrary NRD)

if(SZ_INCLUDE_DIRECTXGRAPHICSAMPLES_REFERENCE)
    include("${CMAKE_CURRENT_LIST_DIR}/DirectXGraphicsSamples.cmake")
endif()
