cmake_minimum_required(VERSION 3.20)
project(MyEngine VERSION 0.6.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

FetchContent_Declare(glfw GIT_REPOSITORY https://github.com/glfw/glfw.git GIT_TAG 3.4 GIT_SHALLOW TRUE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(glfw)

FetchContent_Declare(glm GIT_REPOSITORY https://github.com/g-truc/glm.git GIT_TAG 1.0.1 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(glm)

if(NOT SZ_EMBED_RENDERER)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG docking GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)
endif()

set(ENGINE_SOURCES
    src/main.cpp
    src/Core/Application.cpp
    src/Core/Window.cpp
    src/Camera/Camera.cpp
    src/Scene/Scene.cpp
    src/Scene/MaterialAsset.cpp
    src/Scene/TextureImage.cpp
    src/Renderer/Common/RendererAPI.cpp
    src/Scene/FirstPersonCharacter.cpp
    src/Renderer/DX12/DX12Context.cpp
    src/Renderer/DX12/DX12Mesh.cpp
    src/Renderer/DX12/DX12Pipeline.cpp
    src/Renderer/DX12/DX12TraceScene.cpp
    src/Renderer/DX12/DX12DDGI.cpp
    src/Renderer/DX12/DX12ShaderCompiler.cpp
    src/Renderer/DX12/DX12Shadows.cpp
    src/Renderer/DX12/LumenClearProbe.cpp
    # Hillaire atmospheric scattering (F0)
    src/Renderer/DX12/HillaireAtmosphere.cpp
    src/Editor/Icons.cpp
    src/Editor/ImGuiLayerDX12.cpp
    # Material system
    src/Editor/MaterialRegistry.cpp
    src/Editor/MaterialInspector.cpp
    src/Editor/AssetBrowser.cpp
    # === GTA VI-szintű grafikai motor kiterjesztés ===
    # Fotoreális óceán (Gerstner + FBM hullámok, foam, SSS)
    src/Renderer/DX12/OceanRenderer.cpp
    # Nyílt világ terep (tesszellálás, splat, LOD)
    src/Renderer/DX12/TerrainRenderer.cpp
    # Post-processing (Bokeh DoF, Bloom, MB, CA, Grain)
    src/Renderer/DX12/PostProcessRenderer.cpp
    # Növényzet (fák, fű, billboardok, szélanimáció)
    src/Renderer/DX12/VegetationRenderer.cpp
    # GPU partikuláris rendszer (eső, füst, szikra)
    src/Renderer/DX12/ParticleRenderer.cpp
    # Városi jelenet (aszfalt, épületek, neon, utcai fények)
    src/Renderer/DX12/CityRenderer.cpp
    # HBAO+ stílusú Screen Space Ambient Occlusion
    src/Renderer/DX12/SSAORenderer.cpp
    # Temporal anti-aliasing accumulate pass
    src/Renderer/DX12/TAARenderer.cpp
)

if(SZ_EMBED_RENDERER)
    list(REMOVE_ITEM ENGINE_SOURCES src/main.cpp src/Editor/Icons.cpp)
    add_library(MyEngine STATIC ${ENGINE_SOURCES})
    target_link_libraries(MyEngine PUBLIC imgui glm::glm glfw)
    target_include_directories(MyEngine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
else()
    add_executable(MyEngine ${ENGINE_SOURCES})
endif()
if(MSVC)
    target_link_options(MyEngine PRIVATE "/MANIFEST:EMBED" "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/MyEngine.manifest")
endif()
add_library(unreal_shader_preprocessor OBJECT
    external/UnrealShaderPreprocessor/preprocessor.c external/UnrealShaderPreprocessor/cond_expr.c
    external/UnrealShaderPreprocessor/stb_alloc.c external/UnrealShaderPreprocessor/stb_ds.c)
target_compile_definitions(unreal_shader_preprocessor PRIVATE STB_CONFIG=MyEngineStbConfig.h)
target_include_directories(unreal_shader_preprocessor PUBLIC external/UnrealShaderPreprocessor)
target_link_libraries(MyEngine PRIVATE unreal_shader_preprocessor)
add_library(shader_hash OBJECT external/BLAKE3/blake3.c external/BLAKE3/blake3_dispatch.c external/BLAKE3/blake3_portable.c)
target_include_directories(shader_hash PUBLIC external/BLAKE3)
target_compile_definitions(shader_hash PRIVATE BLAKE3_NO_SSE2 BLAKE3_NO_SSE41 BLAKE3_NO_AVX2 BLAKE3_NO_AVX512)
target_link_libraries(MyEngine PRIVATE shader_hash)
target_compile_definitions(MyEngine PRIVATE "MYENGINE_SHADER_CACHE_DIR=L\"${CMAKE_CURRENT_BINARY_DIR}/ShaderCache\"")
include(cmake/UnrealLighting.cmake)
include(cmake/RTXGI.cmake)
target_include_directories(MyEngine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

if(SZ_EMBED_RENDERER)
    target_sources(MyEngine PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp)
else()
target_sources(MyEngine PRIVATE
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp
)
endif()

target_include_directories(MyEngine PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)

target_link_libraries(MyEngine PRIVATE glfw glm::glm d3d12 dxgi d3dcompiler windowscodecs ole32)
target_compile_definitions(MyEngine PRIVATE MYENGINE_USE_DX12=1 NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_definitions(MyEngine PRIVATE
    "MYENGINE_SHADER_DIR=L\"${CMAKE_CURRENT_SOURCE_DIR}/shaders\""
    "MYENGINE_MATERIAL_ASSETS=L\"${CMAKE_CURRENT_SOURCE_DIR}/assets/Materials\""
    "MYENGINE_BMW_ASSETS=L\"${CMAKE_CURRENT_SOURCE_DIR}/assets/BMWSunset\""
    "MYENGINE_TIME_OF_DAY_ASSETS=L\"${CMAKE_CURRENT_SOURCE_DIR}/assets/UnrealTimeOfDay\"")

if(MSVC)
    target_compile_options(MyEngine PRIVATE /W4 /permissive- /wd4996)
endif()

set_target_properties(MyEngine PROPERTIES OUTPUT_NAME "SzEngine Next" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

message(STATUS "SzEngine Next - DirectX 12")

set(MYENGINE_DXC_BIN "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
    CACHE PATH "Windows SDK directory containing dxcompiler.dll and dxil.dll")
foreach(dxc_dll dxcompiler.dll dxil.dll)
    if(NOT EXISTS "${MYENGINE_DXC_BIN}/${dxc_dll}")
        message(FATAL_ERROR "Set MYENGINE_DXC_BIN to a Windows SDK x64 folder containing ${dxc_dll}")
    endif()
    if(NOT SZ_EMBED_RENDERER)
    add_custom_command(TARGET MyEngine POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${MYENGINE_DXC_BIN}/${dxc_dll}" "$<TARGET_FILE_DIR:MyEngine>" VERBATIM)
    endif()
endforeach()
