# Compile the vendored SDK directly: no sample application or Agility SDK override.
set(MYENGINE_RTXGI_SDK "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/RTXGI-DDGI/repo/rtxgi-sdk" CACHE PATH "RTXGI DDGI SDK source")
if(NOT EXISTS "${MYENGINE_RTXGI_SDK}/src/ddgi/gfx/DDGIVolume_D3D12.cpp")
    message(FATAL_ERROR "RTXGI SDK missing: set MYENGINE_RTXGI_SDK to rtxgi-sdk")
endif()
add_library(MyEngineRTXGI STATIC
    "${MYENGINE_RTXGI_SDK}/src/Math.cpp"
    "${MYENGINE_RTXGI_SDK}/src/ddgi/DDGIVolume.cpp"
    "${MYENGINE_RTXGI_SDK}/src/ddgi/gfx/DDGIVolume_D3D12.cpp")
target_include_directories(MyEngineRTXGI PUBLIC "${MYENGINE_RTXGI_SDK}/include")
target_compile_definitions(MyEngineRTXGI PUBLIC RTXGI_COORDINATE_SYSTEM=2 RTXGI_DDGI_RESOURCE_MANAGEMENT=1)
target_compile_definitions(MyEngineRTXGI PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(MyEngineRTXGI PUBLIC d3d12 dxgi d3dcompiler)
target_link_libraries(MyEngine PRIVATE MyEngineRTXGI)
target_compile_definitions(MyEngine PRIVATE "MYENGINE_RTXGI_SDK=L\"${MYENGINE_RTXGI_SDK}\"")
