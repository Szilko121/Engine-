cmake_minimum_required(VERSION 3.24)
project(SzEngineNext VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

option(SZ_BUILD_TESTS "Build unit tests" ON)
option(SZ_BUILD_EDITOR "Build editor + sandbox (Windows only)" ON)

# ---- warnings / flags --------------------------------------------------------------------------
function(sz_target_defaults target)
    target_compile_features(${target} PUBLIC cxx_std_20)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /Zc:__cplusplus /MP /wd4100 /wd4189)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

function(sz_add_module name)
    file(GLOB_RECURSE srcs CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Engine/${name}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/Engine/${name}/*.h)
    add_library(${name} STATIC ${srcs})
    target_include_directories(${name} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/Engine)
    sz_target_defaults(${name})
    set_target_properties(${name} PROPERTIES FOLDER "Engine")
endfunction()

# ---- portable modules (build + unit-tested on every platform) -----------------------------------
sz_add_module(SzCore)
sz_add_module(SzScene)
sz_add_module(SzAssets)
target_link_libraries(SzScene PUBLIC SzCore)
target_link_libraries(SzAssets PUBLIC SzCore)

# ---- Windows / DirectX 12 modules ---------------------------------------------------------------
if(WIN32 AND SZ_BUILD_EDITOR)
    include(cmake/SzDependencies.cmake)

    sz_add_module(SzPlatform)
    target_link_libraries(SzPlatform PUBLIC SzCore shell32 ole32 user32)
    target_compile_definitions(SzPlatform PRIVATE "SZ_EDITOR_DATA_DIR=L\"${CMAKE_BINARY_DIR}/UserData\"")

    sz_add_module(SzRHI)
    target_sources(SzRHI PRIVATE ${d3d12ma_SOURCE_DIR}/src/D3D12MemAlloc.cpp)
    set_source_files_properties(${d3d12ma_SOURCE_DIR}/src/D3D12MemAlloc.cpp PROPERTIES COMPILE_OPTIONS "/W0")
    target_include_directories(SzRHI PRIVATE ${d3d12ma_SOURCE_DIR}/include)
    target_link_libraries(SzRHI PUBLIC SzCore SzPlatform d3d12 dxgi dxguid)

    sz_add_module(SzShader)
    target_link_libraries(SzShader PUBLIC SzCore SzPlatform)

    sz_add_module(SzRenderer)
    target_link_libraries(SzRenderer PUBLIC SzRHI SzShader SzScene)

    set(SZ_EMBED_RENDERER ON)
    add_subdirectory(.. native-renderer)
    target_link_libraries(SzRenderer PRIVATE MyEngine)

    sz_add_module(SzEditor)
    target_include_directories(SzEditor PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src")
    target_link_libraries(SzEditor PRIVATE MyEngine)
    target_link_libraries(SzEditor PUBLIC SzRenderer SzAssets SzPlatform imgui)
    get_filename_component(SZ_EDITOR_PROJECTS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../Projects" ABSOLUTE)
    get_filename_component(SZ_EDITOR_ENGINE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
    target_compile_definitions(SzEditor PRIVATE "SZ_EDITOR_DEFAULT_PROJECT=L\"${SZ_EDITOR_PROJECTS_ROOT}\"")
    target_compile_definitions(SzEditor PRIVATE "SZ_EDITOR_ENGINE_ROOT=L\"${SZ_EDITOR_ENGINE_ROOT}\"")

    function(sz_deploy_runtime target)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/Engine/SzRenderer/Shaders $<TARGET_FILE_DIR:${target}>/Shaders
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/docs $<TARGET_FILE_DIR:${target}>/docs)
        if(SZ_DXC_DIR AND EXISTS "${SZ_DXC_DIR}/dxcompiler.dll")
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SZ_DXC_DIR}/dxcompiler.dll" $<TARGET_FILE_DIR:${target}>
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SZ_DXC_DIR}/dxil.dll" $<TARGET_FILE_DIR:${target}>)
        endif()
    endfunction()

    add_executable(SzSandbox Apps/SzSandbox/main.cpp Engine/SzEditor/Icons.cpp)
    target_link_libraries(SzSandbox PRIVATE SzRenderer imgui)
    sz_target_defaults(SzSandbox)
    sz_deploy_runtime(SzSandbox)

    add_executable(SzEditorApp Apps/SzEditor/main.cpp)
    set_target_properties(SzEditorApp PROPERTIES OUTPUT_NAME "SzEngine Next")
    target_link_libraries(SzEditorApp PRIVATE SzEditor)
    sz_target_defaults(SzEditorApp)
    sz_deploy_runtime(SzEditorApp)
    if(MSVC)   # GUI subsystem, but keep a plain main()
        foreach(t SzSandbox SzEditorApp)
            target_link_options(${t} PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
        endforeach()
        set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT SzEditorApp)
    endif()
endif()

# ---- tests --------------------------------------------------------------------------------------
if(SZ_BUILD_TESTS)
    enable_testing()
    file(GLOB test_srcs CONFIGURE_DEPENDS Tests/*.cpp)
    add_executable(SzTests ${test_srcs} Engine/SzEditor/EditorActions.cpp)   # EditorActions is pure logic (no ImGui)
    target_include_directories(SzTests PRIVATE Tests)
    target_link_libraries(SzTests PRIVATE SzCore SzScene SzAssets)
    if(WIN32 AND SZ_BUILD_EDITOR)
        # NativeViewport pulls in Application::DrawUI; use the same icon implementation
        # as SzSandbox so the test executable also resolves DrawIcon and IconButton.
        target_sources(SzTests PRIVATE Engine/SzEditor/Icons.cpp)
        target_link_libraries(SzTests PRIVATE SzRenderer MyEngine glm::glm imgui)
    else()
        target_include_directories(SzTests BEFORE PRIVATE Tests/stubs)    # Linux: stand-ins for Windows-only headers
    endif()
    sz_target_defaults(SzTests)
    add_test(NAME sz_unit_tests COMMAND SzTests)
    add_executable(SzLightAliasTests "${CMAKE_CURRENT_SOURCE_DIR}/../tools/TestLightAlias.cpp")
    target_include_directories(SzLightAliasTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src/Renderer/Lighting")
    sz_target_defaults(SzLightAliasTests)
    # Test assertions must remain active in Release as well as Debug.
    if(MSVC)
        target_compile_options(SzLightAliasTests PRIVATE /UNDEBUG)
    else()
        target_compile_options(SzLightAliasTests PRIVATE -UNDEBUG)
    endif()
    add_dependencies(SzTests SzLightAliasTests)
    add_test(NAME sz_light_alias_tests COMMAND SzLightAliasTests)
    add_executable(SzProbeHistoryTests "${CMAKE_CURRENT_SOURCE_DIR}/../tools/TestProbeHistory.cpp")
    target_include_directories(SzProbeHistoryTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src")
    sz_target_defaults(SzProbeHistoryTests)
    add_dependencies(SzTests SzProbeHistoryTests)
    add_test(NAME sz_probe_history_tests COMMAND SzProbeHistoryTests)
endif()
