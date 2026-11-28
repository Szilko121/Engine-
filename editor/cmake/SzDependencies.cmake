# Third-party sources used by the Desktop editor build.

set(imgui_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
set(d3d12ma_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/d3d12ma")

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC d3d12 dxgi d3dcompiler dwmapi)
set_target_properties(imgui PROPERTIES FOLDER "ThirdParty")

# DXC: the directory must contain dxcompiler.dll + dxil.dll (x64). Recommended: a Microsoft DirectXShaderCompiler release
# (bin/x64). If not given, the newest Windows 10/11 SDK copy is used (may be older; Shader Model 6.6 needs DXC >= 1.6).
set(SZ_DXC_DIR "" CACHE PATH "Folder with dxcompiler.dll and dxil.dll (x64)")
if(NOT SZ_DXC_DIR)
    set(_kits "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin")
    file(GLOB _cands "${_kits}/*/x64/dxcompiler.dll")
    if(_cands)
        list(SORT _cands COMPARE NATURAL)
        list(REVERSE _cands)
        list(GET _cands 0 _dll)
        get_filename_component(_dir "${_dll}" DIRECTORY)
        set(SZ_DXC_DIR "${_dir}" CACHE PATH "Folder with dxcompiler.dll and dxil.dll (x64)" FORCE)
        message(STATUS "SzEngine: using DXC from the Windows SDK: ${SZ_DXC_DIR}")
    else()
        message(WARNING "SzEngine: dxcompiler.dll not found. Pass -DSZ_DXC_DIR=<folder>, otherwise the shaders cannot be compiled at runtime.")
    endif()
endif()
