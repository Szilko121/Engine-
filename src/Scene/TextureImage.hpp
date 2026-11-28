#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace MyEngine
{

struct TextureImageBGRA
{
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint32_t> pixels;
};

// Reads a raw square BGRA texture or a Windows Imaging Component supported image.
bool ReadTextureImageBGRA(const std::filesystem::path& file, TextureImageBGRA& image);

}
