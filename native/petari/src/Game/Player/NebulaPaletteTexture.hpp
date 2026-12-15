// SPDX-License-Identifier: GPL-3.0-only
// A palette's recoloured texture records (nebula_palette.hpp): a record's first level read as RGBA8 texels and a
// recoloured RGBA8 copy with its levels. Kept out of the game's include folders: the block decoders it reads
// (galaxy/render/texture_blocks.h) use std::array, which the LumaCore type rows (tools/lumacore/gen_types.py, which
// parses every header there) can't name. Only NebulaPalette.cpp includes it.
#pragma once

#include <nebula_palette.hpp>
#include "../../../../../runtime/include/galaxy/render/texture_blocks.h"  // header-only

namespace nebula_palette {

// A texture record's first level as RGBA8 texels into `rgba` (width x height x 4 bytes): false for a layout it can't
// read.
inline bool decodeFirstLevel(const NebulaTexture& record, std::uint8_t* rgba) {
    const std::uint8_t* in = reinterpret_cast<const std::uint8_t*>(&record) + NEBULA_TEXTURE_HEADER;
    const std::uint32_t width = record.width, height = record.height;
    const std::size_t count = static_cast<std::size_t>(width) * height;
    switch (record.layout) {
    case NEBULA_TEXTURE_RGBA8:
        std::memcpy(rgba, in, count * 4);
        return true;
    case NEBULA_TEXTURE_L8:
        for (std::size_t i = 0; i < count; ++i) std::memset(rgba + i * 4, in[i], 4);
        return true;
    case NEBULA_TEXTURE_LA8:
        for (std::size_t i = 0; i < count; ++i) {
            std::memset(rgba + i * 4, in[i * 2], 3);
            rgba[i * 4 + 3] = in[i * 2 + 1];
        }
        return true;
    case NEBULA_TEXTURE_BC1:
    case NEBULA_TEXTURE_ASTC4: {
        // The disc's CMPR textures, cooked as the device samples them: decoded as the upload decodes them for a GPU
        // that samples neither (galaxy/render/texture_blocks.h).
        namespace blocks = galaxy::render::texture_blocks;
        const bool bc1 = record.layout == NEBULA_TEXTURE_BC1;
        const std::uint32_t bytes = bc1 ? blocks::kBc1Bytes : blocks::kAstcBytes;
        const std::uint32_t across = (width + 3) / 4, down = (height + 3) / 4;
        blocks::Texel texels[16];
        for (std::uint32_t by = 0; by < down; ++by) {
            for (std::uint32_t bx = 0; bx < across; ++bx) {
                const std::uint8_t* block = in + (static_cast<std::size_t>(by) * across + bx) * bytes;
                if (bc1) {
                    blocks::bc1_texels(block, texels);
                } else {
                    (void)blocks::astc_texels(block, texels);
                }
                for (std::uint32_t y = 0; y < 4; ++y) {
                    for (std::uint32_t x = 0; x < 4; ++x) {
                        const std::uint32_t px = bx * 4 + x, py = by * 4 + y;
                        if (px >= width || py >= height) continue;
                        std::memcpy(rgba + (static_cast<std::size_t>(py) * width + px) * 4, texels[4 * y + x].data(), 4);
                    }
                }
            }
        }
        return true;
    }
    default:
        return false;
    }
}

// The bytes of a recoloured copy of `source` (recolorRecord's record, header included).
inline std::size_t recordBytes(const NebulaTexture& source) {
    const std::uint32_t levels = source.levels != 0 ? source.levels : 1u;
    return NEBULA_TEXTURE_HEADER + nebula_texture_level_bytes(source.width, source.height, levels, NEBULA_TEXTURE_RGBA8);
}

// Writes into `out` (recordBytes(source) bytes) a record of `source` recoloured (recolor), RGBA8, with as many levels
// as it has: the first recoloured, each next one its last halved (2 x 2 texels averaged). `scratch` holds
// scratchBytes(source.width, source.height). False when `source`'s texels can't be read (nothing written).
inline bool recolorRecord(const NebulaTexture& source, std::uint8_t* out, std::uint32_t parts, const Palette& reference,
                          const Palette& wanted, std::uint8_t* scratch) {
    const std::uint32_t levels = source.levels != 0 ? source.levels : 1u;
    std::uint8_t* texels = out + NEBULA_TEXTURE_HEADER;
    if (!decodeFirstLevel(source, texels)) return false;
    nebula_texture_init(out, source.width, source.height, levels, NEBULA_TEXTURE_RGBA8,
                        static_cast<std::uint8_t>(source.flags & NEBULA_TEXTURE_GENERATED_LEVELS));
    recolor(texels, source.width, source.height, parts, reference, wanted, scratch);
    std::uint32_t width = source.width, height = source.height;
    for (std::uint32_t level = 1; level < levels; ++level) {
        const std::uint32_t nextWidth = width > 1 ? width / 2 : 1, nextHeight = height > 1 ? height / 2 : 1;
        std::uint8_t* next = texels + static_cast<std::size_t>(width) * height * 4;
        for (std::uint32_t y = 0; y < nextHeight; ++y) {
            for (std::uint32_t x = 0; x < nextWidth; ++x) {
                const std::uint32_t x0 = x * 2 < width ? x * 2 : width - 1, x1 = x * 2 + 1 < width ? x * 2 + 1 : x0;
                const std::uint32_t y0 = y * 2 < height ? y * 2 : height - 1, y1 = y * 2 + 1 < height ? y * 2 + 1 : y0;
                for (std::size_t k = 0; k < 4; ++k) {
                    const std::uint32_t sum = texels[(static_cast<std::size_t>(y0) * width + x0) * 4 + k] +
                                              texels[(static_cast<std::size_t>(y0) * width + x1) * 4 + k] +
                                              texels[(static_cast<std::size_t>(y1) * width + x0) * 4 + k] +
                                              texels[(static_cast<std::size_t>(y1) * width + x1) * 4 + k];
                    next[(static_cast<std::size_t>(y) * nextWidth + x) * 4 + k] = static_cast<std::uint8_t>((sum + 2) / 4);
                }
            }
        }
        texels = next;
        width = nextWidth;
        height = nextHeight;
    }
    return true;
}

}  // namespace nebula_palette
