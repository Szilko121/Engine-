#pragma once
// DXC wrapper. dxcompiler.dll/dxil.dll are loaded at runtime (copied next to the exe by CMake), so the
// build does not depend on a particular import library and the DXC version is pinned by the shipped DLL.
#include "SzPlatform/WinInclude.h"
#include "SzCore/FileUtil.h"
#include <wrl/client.h>
#include <dxcapi.h>

namespace sz {
enum class ShaderStage { Vertex, Pixel, Compute };

class ShaderCompiler {
public:
    ShaderCompiler() = default;
    ~ShaderCompiler();
    ShaderCompiler(const ShaderCompiler&) = delete; ShaderCompiler& operator=(const ShaderCompiler&) = delete;

    Result<void> Initialize(const fs::path& dllDirectory);
    void SetShaderModel(std::string sm) { m_sm = std::move(sm); }      // "6_6" (default) ... "6_0"
    const std::string& ShaderModel() const { return m_sm; }
    // Diagnostics are written to the log as "file:line:col: error: ..." (the editor Console shows them).
    Result<std::vector<u8>> CompileFile(const fs::path& file, const std::string& entry, ShaderStage stage);
    Result<std::vector<u8>> CompileSource(std::string_view source, const std::string& displayName, const fs::path& includeDir,
                                          const std::string& entry, ShaderStage stage);
private:
    HMODULE m_dll = nullptr, m_dxil = nullptr;
    Microsoft::WRL::ComPtr<IDxcUtils> m_utils;
    Microsoft::WRL::ComPtr<IDxcCompiler3> m_compiler;
    Microsoft::WRL::ComPtr<IDxcIncludeHandler> m_include;
    std::string m_sm = "6_6";
};
} // namespace sz
