#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

#include "Image.hpp"
#include "Result.hpp"

// Images from their files (IMP-1), as Godot's PNG driver (libpng) and JPEG loader (libjpeg-turbo) read them: 8-bit
// grey, grey with alpha, RGB or RGBA as the file holds it (16-bit PNG channels are cut to 8, a palette expanded, a
// JPEG always RGB8 or L8). A file that is not one, or is broken, is an error that says what failed.
namespace Runic::Importer {

Core::Result<Core::Image> LoadPng(std::span<const std::uint8_t> bytes);
Core::Result<Core::Image> LoadJpeg(std::span<const std::uint8_t> bytes);
// By the file's extension (.png, .jpg, .jpeg, any case).
Core::Result<Core::Image> LoadImageFile(const std::filesystem::path &file);

} // namespace Runic::Importer
