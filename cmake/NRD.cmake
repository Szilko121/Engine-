# NVIDIA Real-Time Denoisers integration.
#
# Include this file from the engine's top-level CMakeLists.txt and link the
# MyEngine::NRD target.  The root CMakeLists.txt is intentionally not modified
# by the NRD integration owner; see docs/integrations/NVIDIA-NRD.md for the
# exact integration patch.

cmake_minimum_required(VERSION 3.30)

set(MYENGINE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." CACHE INTERNAL "MyEngine source root")

set(NRD_STATIC_LIBRARY ON CACHE BOOL "Build NRD as a static library" FORCE)
set(NRD_NRI OFF CACHE BOOL "Do not build the NRI abstraction layer" FORCE)
set(NRD_SUPPORTS_VIEWPORT_OFFSET ON CACHE BOOL "Enable NRD input/output viewport origins" FORCE)
set(NRD_SUPPORTS_CHECKERBOARD ON CACHE BOOL "Enable NRD checkerboard support" FORCE)
set(NRD_SUPPORTS_HISTORY_CONFIDENCE ON CACHE BOOL "Enable NRD history confidence inputs" FORCE)
set(NRD_SUPPORTS_DISOCCLUSION_THRESHOLD_MIX ON CACHE BOOL "Enable NRD disocclusion threshold mix" FORCE)
set(NRD_SUPPORTS_ANTIFIREFLY ON CACHE BOOL "Enable NRD anti-firefly support" FORCE)
set(NRD_SUPPORTS_QUAD_INTRINSICS ON CACHE BOOL "Enable NRD quad intrinsics" FORCE)
set(REBLUR_PERFORMANCE_MODE OFF CACHE BOOL "Use NRD's higher-quality REBLUR mode" FORCE)

set(NRD_EMBEDS_DXIL_SHADERS ON CACHE BOOL "Embed NRD DXIL shaders" FORCE)
set(NRD_EMBEDS_DXBC_SHADERS OFF CACHE BOOL "Do not embed NRD DXBC shaders" FORCE)
set(NRD_EMBEDS_SPIRV_SHADERS OFF CACHE BOOL "Do not embed NRD SPIR-V shaders" FORCE)

set(NRD_NORMAL_ENCODING "2" CACHE STRING "NRD normal encoding (2 = R10G10B10A2)" FORCE)
set(NRD_ROUGHNESS_ENCODING "1" CACHE STRING "NRD roughness encoding (1 = linear)" FORCE)
set(NRD_SHADERS_PATH "${CMAKE_BINARY_DIR}/NRD/Shaders" CACHE PATH "Generated NRD shader output" FORCE)

# ShaderMake probes FXC even when DXBC output is disabled.  Point it at the
# installed Windows SDK; no DXBC shader is produced by this configuration.
if(WIN32 AND NOT SHADERMAKE_FXC_PATH)
    file(GLOB _MYENGINE_FXC_CANDIDATES
        "$ENV{ProgramFiles(x86)}/Windows Kits/10/bin/*/x64/fxc.exe")
    list(SORT _MYENGINE_FXC_CANDIDATES COMPARE NATURAL ORDER DESCENDING)
    if(_MYENGINE_FXC_CANDIDATES)
        list(GET _MYENGINE_FXC_CANDIDATES 0 SHADERMAKE_FXC_PATH)
        set(SHADERMAKE_FXC_PATH "${SHADERMAKE_FXC_PATH}" CACHE FILEPATH "ShaderMake FXC path" FORCE)
    endif()
endif()

if(NOT TARGET NRD)
    add_subdirectory(
        "${MYENGINE_ROOT}/ThirdParty/NRD"
        "${CMAKE_BINARY_DIR}/ThirdParty/NRD"
        EXCLUDE_FROM_ALL)
endif()

if(NOT TARGET MyEngine_NRD_DX12)
    add_library(MyEngine_NRD_DX12 STATIC
        "${MYENGINE_ROOT}/src/Renderer/DX12/Denoising/NRD/NRDAdapter.cpp"
        "${MYENGINE_ROOT}/src/Renderer/DX12/Denoising/NRD/NRDAdapter.hpp")

    target_compile_features(MyEngine_NRD_DX12 PUBLIC cxx_std_20)
    target_include_directories(MyEngine_NRD_DX12
        PUBLIC
            "${MYENGINE_ROOT}/src"
            "${MYENGINE_ROOT}/ThirdParty/NRD/Include")
    target_link_libraries(MyEngine_NRD_DX12
        PUBLIC
            NRD
        PRIVATE
            d3d12
            dxgi)
    if(TARGET glm::glm)
        target_link_libraries(MyEngine_NRD_DX12 PUBLIC glm::glm)
    endif()
    target_compile_definitions(MyEngine_NRD_DX12
        PRIVATE
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            MYENGINE_USE_DX12=1)
    set_target_properties(MyEngine_NRD_DX12 PROPERTIES
        FOLDER "NRD"
        POSITION_INDEPENDENT_CODE ON)

    if(MSVC)
        target_compile_options(MyEngine_NRD_DX12 PRIVATE /W4 /permissive- /wd4996)
    endif()
endif()

if(NOT TARGET MyEngine::NRD)
    add_library(MyEngine::NRD ALIAS MyEngine_NRD_DX12)
endif()
