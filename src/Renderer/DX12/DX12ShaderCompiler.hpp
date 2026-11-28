#pragma once

#include <string>
#include <windows.h>
#include <objidl.h>
#include <oaidl.h>
#include <dxcapi.h>
#include <wrl.h>

namespace MyEngine
{
std::string ReadShaderSource(const char* filename);
Microsoft::WRL::ComPtr<IDxcBlob> CompileShader(const char* source, const wchar_t* entry, const wchar_t* profile);
}
