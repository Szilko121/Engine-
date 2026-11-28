#include "SzShader/ShaderCompiler.h"
#include "SzCore/Log.h"
#include <sstream>

namespace sz {
using Microsoft::WRL::ComPtr;
namespace {
std::wstring Widen(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
}

ShaderCompiler::~ShaderCompiler() {
    m_include.Reset(); m_compiler.Reset(); m_utils.Reset();
    if (m_dxil) FreeLibrary(m_dxil);
    if (m_dll) FreeLibrary(m_dll);
}

Result<void> ShaderCompiler::Initialize(const fs::path& dir) {
    m_dll = LoadLibraryW((dir / L"dxcompiler.dll").c_str());
    if (!m_dll) m_dll = LoadLibraryW(L"dxcompiler.dll");
    if (!m_dll) return Error{"dxcompiler.dll not found. Set -DSZ_DXC_DIR=<folder with dxcompiler.dll + dxil.dll> when configuring CMake (see README)."};
    m_dxil = LoadLibraryW((dir / L"dxil.dll").c_str());
    if (!m_dxil) m_dxil = LoadLibraryW(L"dxil.dll");
    if (!m_dxil) SZ_WARN("Shader", "dxil.dll not found next to dxcompiler.dll: shaders will be unsigned and D3D12 will reject them");
    auto create = reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(m_dll, "DxcCreateInstance"));
    if (!create) return Error{"DxcCreateInstance not exported by dxcompiler.dll"};
    if (FAILED(create(CLSID_DxcUtils, IID_PPV_ARGS(&m_utils))) || FAILED(create(CLSID_DxcCompiler, IID_PPV_ARGS(&m_compiler))))
        return Error{"Failed to create DXC instances"};
    m_utils->CreateDefaultIncludeHandler(&m_include);
    SZ_INFO("Shader", "DXC loaded, target shader model {}", m_sm);
    return {};
}

Result<std::vector<u8>> ShaderCompiler::CompileFile(const fs::path& file, const std::string& entry, ShaderStage stage) {
    auto text = ReadTextFile(file);
    if (!text) return Error{text.error()};
    return CompileSource(text.value(), PathToUtf8(file), file.parent_path(), entry, stage);
}

Result<std::vector<u8>> ShaderCompiler::CompileSource(std::string_view src, const std::string& name, const fs::path& includeDir,
                                                      const std::string& entry, ShaderStage stage) {
    if (!m_compiler) return Error{"Shader compiler not initialized"};
    const wchar_t* prefix = stage == ShaderStage::Vertex ? L"vs_" : (stage == ShaderStage::Pixel ? L"ps_" : L"cs_");
    std::wstring wName = Widen(name), wEntry = Widen(entry), target = std::wstring(prefix) + Widen(m_sm), inc = includeDir.wstring();
    std::vector<LPCWSTR> args = {wName.c_str(), L"-E", wEntry.c_str(), L"-T", target.c_str(), L"-I", inc.c_str(), L"-HV", L"2021"};
#ifdef NDEBUG
    args.push_back(L"-O3");
#else
    args.push_back(L"-Od"); args.push_back(L"-Zi"); args.push_back(L"-Qembed_debug");
#endif
    DxcBuffer buf{src.data(), src.size(), DXC_CP_UTF8};
    ComPtr<IDxcResult> res;
    HRESULT hr = m_compiler->Compile(&buf, args.data(), (UINT32)args.size(), m_include.Get(), IID_PPV_ARGS(&res));
    if (FAILED(hr) || !res) return Error{std::format("DXC invocation failed (0x{:08X})", (unsigned)hr)};

    ComPtr<IDxcBlobUtf8> errors;
    res->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr);
    if (errors && errors->GetStringLength() > 0) {
        std::istringstream ss(std::string(errors->GetStringPointer(), errors->GetStringLength()));
        for (std::string line; std::getline(ss, line);) {
            if (line.empty()) continue;
            if (line.find(": error") != std::string::npos) SZ_ERROR("Shader", "{}", line);
            else if (line.find(": warning") != std::string::npos) SZ_WARN("Shader", "{}", line);
            else SZ_TRACE("Shader", "{}", line);
        }
    }
    HRESULT status = S_OK; res->GetStatus(&status);
    if (FAILED(status)) return Error{std::format("Shader compilation failed: {} ({})", name, entry)};
    ComPtr<IDxcBlob> obj;
    res->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&obj), nullptr);
    if (!obj || obj->GetBufferSize() == 0) return Error{"DXC produced no object code for " + name};
    auto* p = static_cast<const u8*>(obj->GetBufferPointer());
    return std::vector<u8>(p, p + obj->GetBufferSize());
}
} // namespace sz
