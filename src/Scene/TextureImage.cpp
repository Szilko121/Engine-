#include "Scene/TextureImage.hpp"

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <system_error>
#include <utility>

namespace MyEngine
{
namespace
{
using Microsoft::WRL::ComPtr;

struct ComInitialization
{
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComInitialization() { if (SUCCEEDED(result)) CoUninitialize(); }
    bool Ready() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }
};

bool IsPowerOfTwo(uint32_t value)
{
    return value && (value & (value - 1u)) == 0;
}

bool ReadRawBGRA(const std::filesystem::path& file, TextureImageBGRA& image)
{
    std::error_code error;
    const uint64_t bytes = std::filesystem::file_size(file, error);
    if (error || bytes < 4 || bytes > 64ull * 1024 * 1024 || bytes % 4) return false;
    const uint64_t count = bytes / 4;
    const uint32_t side = static_cast<uint32_t>(std::sqrt(static_cast<double>(count)));
    if (uint64_t(side) * side != count || side < 16 || side > 4096 || !IsPowerOfTwo(side)) return false;

    TextureImageBGRA result;
    result.width = result.height = side;
    result.pixels.resize(static_cast<size_t>(count));
    std::ifstream input(file, std::ios::binary);
    input.read(reinterpret_cast<char*>(result.pixels.data()), static_cast<std::streamsize>(bytes));
    if (!input) return false;
    image = std::move(result);
    return true;
}
}

bool ReadTextureImageBGRA(const std::filesystem::path& file, TextureImageBGRA& image)
{
    image = {};
    std::wstring extension = file.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    if (extension == L".bgra") return ReadRawBGRA(file, image);

    ComInitialization com;
    if (!com.Ready()) return false;

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory)))) return false;
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                                                   WICDecodeMetadataCacheOnDemand, &decoder))) return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;

    UINT width = 0, height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || !width || !height || width > 4096 || height > 4096 ||
        uint64_t(width) * height > 4096ull * 4096ull) return false;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return false;

    TextureImageBGRA result;
    result.width = width;
    result.height = height;
    result.pixels.resize(static_cast<size_t>(width) * height);
    const UINT stride = width * sizeof(uint32_t);
    const UINT bufferSize = stride * height;
    if (FAILED(converter->CopyPixels(nullptr, stride, bufferSize, reinterpret_cast<BYTE*>(result.pixels.data())))) return false;
    image = std::move(result);
    return true;
}

}
