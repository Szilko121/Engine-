#include "Core/PackagedPath.hpp"
#include "Renderer/DX12/DX12ShaderCompiler.hpp"

#include <cstring>
#include <array>
#include <vector>
#include <blake3.h>
#include <preprocessor.h>
#include <map>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <iostream>
#include <iterator>

using Microsoft::WRL::ComPtr;

namespace MyEngine
{

std::string ReadShaderSource(const char* filename)
{
    const auto path = std::filesystem::path(MyEngine::PackagedPath(L"SzData/Shaders", MYENGINE_SHADER_DIR)) / filename;
    std::ifstream source(path, std::ios::binary);
    if (!source) throw std::runtime_error("Cannot open shader: " + path.string());
    return {std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>()};
}

namespace {
// The UE preprocessor retains resolved names and SIMD-reads past the terminator.
struct ShaderFiles {
    std::map<std::string,std::string> files;
};
void AddFile(ShaderFiles& context,const std::string& name,std::string text)
{
    text.append(32,0);
    context.files.emplace(name,std::move(text));
}
const char* LoadFile(const char* name,void* opaque,size_t* length)
{
    auto& files=static_cast<ShaderFiles*>(opaque)->files;
    auto found=files.find(name);
    if(found==files.end()) return nullptr;
    *length=found->second.size()-32;
    return found->second.data();
}
const char* ResolveInclude(const char* name,unsigned length,const char* parent,void* opaque)
{
    auto& context=*static_cast<ShaderFiles*>(opaque);
    auto key=(std::filesystem::path(parent).parent_path()/std::filesystem::path(std::string(name,length))).lexically_normal().generic_string();
    if(!context.files.count(key)) {
        std::filesystem::path disk;
        if(key.starts_with("/Project/")) disk=std::filesystem::path(MyEngine::PackagedPath(L"SzData/Shaders", MYENGINE_SHADER_DIR))/key.substr(9);
        else if(key.starts_with("/RTXGI/")) disk=std::filesystem::path(MyEngine::PackagedPath(L"SzData/RTXGI", MYENGINE_RTXGI_SDK))/key.substr(7);
        else if(key.starts_with("/Engine/")) disk=std::filesystem::path(MYENGINE_UNREAL_SHADER_ROOT)/"Engine/Shaders"/key.substr(8);
        else return nullptr;
        std::ifstream file(disk,std::ios::binary);
        if(!file) return nullptr;
        AddFile(context,key,std::string(std::istreambuf_iterator<char>(file),{}));
    }
    return context.files.find(key)->first.c_str();
}
std::string PreprocessShader(const char* source)
{
    static const bool initialized=[] {
        init_preprocessor(LoadFile,[](const char*,const char*,void*){},ResolveInclude,nullptr,nullptr);
        return true;
    }();
    (void)initialized;
    ShaderFiles context;
    AddFile(context,"/Project/Input.hlsl",source);
    pp_diagnostic* diagnostics=nullptr;
    int count=0;
    char* result=preprocess_file("/Project/Input.hlsl",&context,nullptr,0,&diagnostics,&count,nullptr,0);
    std::string errors;
    for(int i=0;i<count;i++) if(diagnostics[i].error_level==PP_RESULT_MODE_error)
        errors+=std::string(diagnostics[i].message)+"\n";
    std::string output=result ? std::string(result,preprocessor_file_size(result)-1) : std::string{};
    preprocessor_file_free(result,diagnostics);
    if(!errors.empty() || output.empty()) throw std::runtime_error("Shader preprocessing failed: "+errors);
    return output;
}
using Digest = std::array<uint8_t,BLAKE3_OUT_LEN>;
// SDK validation headers use preprocessing constructs unsupported by the legacy UE
// preprocessor. Let DXC preprocess those shaders while retaining content-based caching.
class SDKIncludes final : public IDxcIncludeHandler {
    IDxcUtils* utils;
public:
    explicit SDKIncludes(IDxcUtils* u):utils(u){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out) override {
        if(!out)return E_POINTER;
        if(iid==__uuidof(IUnknown)||iid==__uuidof(IDxcIncludeHandler)){*out=this;return S_OK;}
        *out=nullptr;return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return 2;}
    ULONG STDMETHODCALLTYPE Release()override{return 1;}
    HRESULT STDMETHODCALLTYPE LoadSource(LPCWSTR filename,IDxcBlob** out)override {
        std::wstring name=filename;std::replace(name.begin(),name.end(),L'\\',L'/');
        auto sdk=name.find(L"/RTXGI/");auto project=name.find(L"/Project/");
        std::filesystem::path path;
        if(sdk!=std::wstring::npos)path=std::filesystem::path(MyEngine::PackagedPath(L"SzData/RTXGI",MYENGINE_RTXGI_SDK))/name.substr(sdk+7);
        else if(project!=std::wstring::npos)path=std::filesystem::path(MyEngine::PackagedPath(L"SzData/Shaders",MYENGINE_SHADER_DIR))/name.substr(project+9);
        else return E_FAIL;
        ComPtr<IDxcBlobEncoding> blob;
        auto hr=utils->LoadFile(path.lexically_normal().c_str(),nullptr,&blob);
        if(SUCCEEDED(hr))*out=blob.Detach();return hr;
    }
};
std::string PreprocessSDK(DxcCreateInstanceProc create,const char* source){
    ComPtr<IDxcUtils> utils;ComPtr<IDxcCompiler3> compiler;
    if(FAILED(create(CLSID_DxcUtils,IID_PPV_ARGS(&utils)))||FAILED(create(CLSID_DxcCompiler,IID_PPV_ARGS(&compiler))))
        throw std::runtime_error("DXC SDK preprocessor unavailable");
    SDKIncludes includes(utils.Get());DxcBuffer input{source,strlen(source),DXC_CP_UTF8};
    const wchar_t* args[]={L"-P",L"-HV",L"2021"};ComPtr<IDxcResult> result;
    if(FAILED(compiler->Compile(&input,args,3,&includes,IID_PPV_ARGS(&result))))throw std::runtime_error("DXC preprocessing failed");
    HRESULT status;result->GetStatus(&status);ComPtr<IDxcBlobUtf8> errors;
    result->GetOutput(DXC_OUT_ERRORS,IID_PPV_ARGS(&errors),nullptr);
    if(FAILED(status))throw std::runtime_error(errors?errors->GetStringPointer():"DXC preprocessing failed");
    ComPtr<IDxcBlobUtf8> text;result->GetOutput(DXC_OUT_HLSL,IID_PPV_ARGS(&text),nullptr);
    if(!text)throw std::runtime_error("DXC preprocessor returned no HLSL");
    return {text->GetStringPointer(),text->GetStringLength()};
}
Digest HashBytes(const void* bytes,size_t length)
{
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h,bytes,length);
    Digest result{};
    blake3_hasher_finalize(&h,result.data(),result.size());
    return result;
}

Digest CompilerDigest(HMODULE module)
{
    wchar_t path[32768]{};
    GetModuleFileNameW(module,path,32768);
    std::ifstream file(std::filesystem::path(path),std::ios::binary);
    blake3_hasher h;
    blake3_hasher_init(&h);
    std::array<char,65536> chunk{};
    while(file) {
        file.read(chunk.data(),chunk.size());
        blake3_hasher_update(&h,chunk.data(),static_cast<size_t>(file.gcount()));
    }
    Digest result{};
    blake3_hasher_finalize(&h,result.data(),result.size());
    return result;
}

std::string ShaderKey(const Digest& compiler,const char* source,const wchar_t* entry,const wchar_t* profile)
{
    blake3_hasher h;
    blake3_hasher_init(&h);
    blake3_hasher_update(&h,compiler.data(),compiler.size());
    blake3_hasher_update(&h,source,strlen(source)+1);
    blake3_hasher_update(&h,entry,(wcslen(entry)+1)*sizeof(wchar_t));
    blake3_hasher_update(&h,profile,(wcslen(profile)+1)*sizeof(wchar_t));
    constexpr char flags[]="DXIL-v1 -O3 -HV 2021";
    blake3_hasher_update(&h,flags,sizeof(flags));
    Digest digest{};
    blake3_hasher_finalize(&h,digest.data(),digest.size());
    std::string name;
    constexpr char digits[]="0123456789abcdef";
    for(uint8_t b:digest) { name+=digits[b>>4]; name+=digits[b&15]; }
    return name;
}
}
ComPtr<IDxcBlob> CompileShader(const char* source, const wchar_t* entry, const wchar_t* profile)
{
    static const HMODULE module = LoadLibraryExW(L"dxcompiler.dll", nullptr,
        LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto create = module
        ? reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(module, "DxcCreateInstance")) : nullptr;
    if (!create) return {};
    const bool sdk=strstr(source,"RTXGI_DDGI_RESOURCE_MANAGEMENT")||strstr(source,"DDGITrace.hlsl");
    const std::string expanded=sdk?PreprocessSDK(create,source):PreprocessShader(source);
    source=expanded.c_str();
    static const Digest compilerHash = CompilerDigest(module);
    const auto path=std::filesystem::path(MyEngine::PackagedPath(L"ShaderCache", MYENGINE_SHADER_CACHE_DIR))/(ShaderKey(compilerHash,source,entry,profile)+".dxil");
    std::ifstream cached(path,std::ios::binary|std::ios::ate);
    const auto length=cached ? static_cast<std::streamoff>(cached.tellg()) : 0;
    if(length>32 && length<=64*1024*1024) {
        cached.seekg(0);
        Digest checksum{};
        std::vector<char> bytes(static_cast<size_t>(length)-checksum.size());
        cached.read(reinterpret_cast<char*>(checksum.data()),checksum.size());
        cached.read(bytes.data(),bytes.size());
        ComPtr<IDxcUtils> utils;
        ComPtr<IDxcBlobEncoding> blob;
        if(cached && HashBytes(bytes.data(),bytes.size())==checksum &&
            SUCCEEDED(create(CLSID_DxcUtils,IID_PPV_ARGS(&utils))) &&
            SUCCEEDED(utils->CreateBlob(bytes.data(),static_cast<UINT32>(bytes.size()),DXC_CP_ACP,&blob))) {
            std::wcout << L"[Shader cache] loaded " << entry << L" " << profile << std::endl;
            return blob;
        }
    }
    cached.close();
    ComPtr<IDxcCompiler3> compiler;
    if (!create || FAILED(create(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler)))) {
        std::cerr << "[DXC] Could not load dxcompiler.dll\n";
        return {};
    }

    const DxcBuffer input{source, std::strlen(source), DXC_CP_UTF8};
    const wchar_t* args[] = {L"-E", entry, L"-T", profile, L"-O3", L"-HV", L"2021"};
    ComPtr<IDxcResult> result;
    if (FAILED(compiler->Compile(&input, args, static_cast<UINT32>(std::size(args)), nullptr, IID_PPV_ARGS(&result))))
        return {};
    ComPtr<IDxcBlobUtf8> messages;
    result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&messages), nullptr);
    if (messages && messages->GetStringLength()) std::cerr << messages->GetStringPointer();
    HRESULT status = E_FAIL;
    if (FAILED(result->GetStatus(&status)) || FAILED(status)) return {};
    ComPtr<IDxcBlob> code;
    result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&code), nullptr);
    if(code) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(),ec);
        auto temp=path;
        temp+=L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetCurrentThreadId())+L".tmp";
        std::ofstream file(temp,std::ios::binary|std::ios::trunc);
        auto checksum=HashBytes(code->GetBufferPointer(),code->GetBufferSize());
        file.write(reinterpret_cast<const char*>(checksum.data()),checksum.size());
        file.write(static_cast<const char*>(code->GetBufferPointer()),code->GetBufferSize());
        file.close();
        if(!file || !MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING))
            std::filesystem::remove(temp,ec);
    }
    return code;
}

}
