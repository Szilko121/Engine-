#pragma once
#include "SzScene/SceneSerializer.h"
#include "SzCore/FileUtil.h"
#include <compressapi.h>
#include <cstring>
#pragma comment(lib,"Cabinet.lib")

namespace sz::editor {
struct PackageHeader {
    char magic[8];
    uint64_t size;
    uint64_t checksum;
};
inline uint64_t PackageChecksum(std::string_view bytes) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
    return hash;
}
inline Result<void> WriteGamePackage(const Scene& scene, const fs::path& path) {
    const auto json = SceneToJson(scene).Dump();
    if (json.size() > 128u*1024*1024) return Error{"Scene exceeds package size limit"};
    COMPRESSOR_HANDLE compressor{};
    if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&compressor))
        return Error{"Could not create package compressor"};
    SIZE_T required{};
    Compress(compressor,json.data(),json.size(),nullptr,0,&required);
    std::string bytes(sizeof(PackageHeader)+required,'\0');
    const PackageHeader header{{'S','Z','P','A','K','0','0','1'},json.size(),PackageChecksum(json)};
    std::memcpy(bytes.data(),&header,sizeof(header));
    SIZE_T written{};
    const bool ok = required && Compress(compressor,json.data(),json.size(),
        bytes.data()+sizeof(header),required,&written);
    CloseCompressor(compressor);
    if (!ok) return Error{"Could not compress packaged scene"};
    bytes.resize(sizeof(header)+written);
    return WriteTextFileAtomic(path,bytes);
}
inline Result<void> ReadGamePackage(Scene& scene,const fs::path& path) {
    auto data=ReadTextFile(path);
    if (!data || data.value().size() <= sizeof(PackageHeader)) return Error{"Invalid game package"};
    PackageHeader header{};
    std::memcpy(&header,data.value().data(),sizeof(header));
    if (std::memcmp(header.magic,"SZPAK001",8) || !header.size || header.size > 128u*1024*1024)
        return Error{"Unsupported game package"};
    DECOMPRESSOR_HANDLE decompressor{};
    if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&decompressor))
        return Error{"Could not create package decompressor"};
    std::string json(static_cast<size_t>(header.size),'\0');
    SIZE_T written{};
    const auto& bytes=data.value();
    const bool ok=Decompress(decompressor,bytes.data()+sizeof(header),bytes.size()-sizeof(header),
        json.data(),json.size(),&written);
    CloseDecompressor(decompressor);
    if (!ok || written != json.size() || PackageChecksum(json)!=header.checksum) return Error{"Game package is damaged or modified"};
    auto parsed=Json::Parse(json);
    if (!parsed) return Error{parsed.error()};
    return SceneFromJson(scene,parsed.value(),nullptr);
}
}
