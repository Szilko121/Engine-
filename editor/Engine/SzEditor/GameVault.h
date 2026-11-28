#pragma once
#include "SzCore/FileUtil.h"
#include <bcrypt.h>
#include <array>
#include <fstream>
#pragma comment(lib,"bcrypt.lib")

namespace sz::editor {
struct VaultCipher {
    BCRYPT_ALG_HANDLE alg{};
    BCRYPT_KEY_HANDLE key{};
    VaultCipher() {
        constexpr std::array<UCHAR,32> bytes{0x31,0xe4,0x79,0xa5,0x29,0x55,0xcb,0x72,
            0x44,0x1f,0x83,0x06,0xdf,0x90,0xa1,0x48,0x7a,0xed,0x53,0x94,0x8b,0x26,0xf2,0x67,
            0xba,0x01,0xaa,0x50,0x72,0x12,0x6d,0xde};
        if (BCryptOpenAlgorithmProvider(&alg,BCRYPT_AES_ALGORITHM,nullptr,0)<0 ||
            BCryptSetProperty(alg,BCRYPT_CHAINING_MODE,(PUCHAR)BCRYPT_CHAIN_MODE_GCM,sizeof(BCRYPT_CHAIN_MODE_GCM),0)<0 ||
            BCryptGenerateSymmetricKey(alg,&key,nullptr,0,const_cast<PUCHAR>(bytes.data()),32,0)<0) {
            if (alg) BCryptCloseAlgorithmProvider(alg,0);
            throw std::runtime_error("Could not initialize package encryption");
        }
    }
    ~VaultCipher() { BCryptDestroyKey(key); BCryptCloseAlgorithmProvider(alg,0); }
    void Seal(std::string& data,bool encrypt) {
        constexpr ULONG overhead=28;
        if (encrypt) {
            if(data.size()>ULONG_MAX-overhead) throw std::runtime_error("Asset exceeds package size limit");
            data.insert(0,overhead,'\0');
            if (BCryptGenRandom(nullptr,(PUCHAR)data.data(),12,BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
                throw std::runtime_error("Could not generate package nonce");
        }
        if (data.size()<overhead || data.size()>ULONG_MAX) throw std::runtime_error("Invalid encrypted record");
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO auth;
        BCRYPT_INIT_AUTH_MODE_INFO(auth);
        auth.pbNonce=(PUCHAR)data.data(); auth.cbNonce=12;
        auth.pbTag=(PUCHAR)data.data()+12; auth.cbTag=16;
        ULONG written{}, size=static_cast<ULONG>(data.size()-overhead);
        auto buffer=(PUCHAR)data.data()+overhead;
        auto crypt=encrypt ? BCryptEncrypt : BCryptDecrypt;
        if (crypt(key,buffer,size,&auth,nullptr,0,buffer,size,&written,0)<0 || written!=size)
            throw std::runtime_error("Encrypted package authentication failed");
        if (!encrypt) data.erase(0,overhead);
    }
};
inline void GameVault(const fs::path& root,const fs::path& file,bool exportBuild) {
    VaultCipher cipher;
    if (exportBuild) {
        std::ofstream out(file,std::ios::binary);
        out.write("SZV1",4);
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
            if (!entry.is_regular_file()) continue;
            auto asset=ReadTextFile(entry.path());
            if (!asset) throw std::runtime_error(asset.error());
            const auto name=PathToUtf8(entry.path().lexically_relative(root));
            std::string record=name+'\0'+std::move(asset.value());
            cipher.Seal(record,true);
            const auto length=static_cast<uint32_t>(record.size());
            out.write(reinterpret_cast<const char*>(&length),sizeof(length));
            out.write(record.data(),length);
        }
        out.close();
        if (!out) throw std::runtime_error("Could not write encrypted package");
    } else {
        std::ifstream in(file,std::ios::binary);
        char magic[4]{};
        if (!in.read(magic,4) || std::string_view(magic,4)!="SZV1") throw std::runtime_error("Invalid game vault");
        while (in.peek()!=EOF) {
            uint32_t length{};
            if (!in.read(reinterpret_cast<char*>(&length),sizeof(length)) || length > 512u*1024*1024)
                throw std::runtime_error("Invalid encrypted package record");
            std::string record(length,'\0');
            if (!in.read(record.data(),length)) throw std::runtime_error("Truncated game vault");
            cipher.Seal(record,false);
            const auto split=record.find('\0');
            if (split==std::string::npos) throw std::runtime_error("Missing asset name");
            const auto name=PathFromUtf8(record.substr(0,split));
            if (name.empty() || name.has_root_path()) throw std::runtime_error("Invalid asset name");
            for (const auto& part : name)
                if (part==".." || part.wstring().find(L':')!=std::wstring::npos)
                    throw std::runtime_error("Invalid package path");
            fs::create_directories((root/name).parent_path());
            auto result=WriteTextFileAtomic(root/name,std::string_view(record).substr(split+1));
            if (!result) throw std::runtime_error(result.error());
        }
    }
}
}
