// Pictures as cameras pack them (MJPG), of one colour.
#pragma once
#include "core/geometry.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <jpeglib.h> // After cstdio, which it needs.
#include <vector>

namespace deskcam {

inline std::vector<uint8_t> Jpeg(Size size, uint8_t red, uint8_t green, uint8_t blue)
{
    jpeg_compress_struct jpeg{};
    jpeg_error_mgr errors{};
    jpeg.err = jpeg_std_error(&errors);
    jpeg_create_compress(&jpeg);
    unsigned char* out = nullptr;
    unsigned long bytes = 0;
    jpeg_mem_dest(&jpeg, &out, &bytes);
    jpeg.image_width = size.width, jpeg.image_height = size.height, jpeg.input_components = 3, jpeg.in_color_space = JCS_RGB;
    jpeg_set_defaults(&jpeg);
    jpeg_start_compress(&jpeg, TRUE);
    std::vector<uint8_t> row;
    for (uint32_t x = 0; x < size.width; ++x) row.insert(row.end(), { red, green, blue });
    for (uint8_t* line = row.data(); jpeg.next_scanline < size.height;) jpeg_write_scanlines(&jpeg, &line, 1);
    jpeg_finish_compress(&jpeg);
    jpeg_destroy_compress(&jpeg);
    std::vector<uint8_t> all(out, out + bytes);
    std::free(out);
    return all;
}

}
