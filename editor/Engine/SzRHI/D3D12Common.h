#pragma once
#include "SzPlatform/WinInclude.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <stdexcept>
#include <format>
#include "SzCore/Log.h"

namespace sz::rhi {
using Microsoft::WRL::ComPtr;

struct RhiError : std::runtime_error { using std::runtime_error::runtime_error; };
struct DeviceRemovedError : RhiError { using RhiError::RhiError; };   // GPU reset / driver crash / unplug

[[noreturn]] void ThrowHr(HRESULT hr, const char* expr, const char* file, int line);
inline void CheckHr(HRESULT hr, const char* expr, const char* file, int line) { if (FAILED(hr)) ThrowHr(hr, expr, file, line); }
} // namespace sz::rhi

#define SZ_HR(expr) ::sz::rhi::CheckHr((expr), #expr, __FILE__, __LINE__)
