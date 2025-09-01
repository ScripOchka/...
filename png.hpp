#ifndef PNG_BORDER_PNG_HPP_
#define PNG_BORDER_PNG_HPP_

#include "int_types.hpp"
#include <vector>

class PNG
{
public:
    struct PNGHeader
    {
        u32 width, height;
        u8 bit_depth;
        u8 color_type;
        u8 compression_method;
        u8 filter_method;
        u8 interlace_method;
    };

    PNG(const char* file_path);

    std::vector<u8> get_raw_rgba(const std::vector<u8>& palette = {});
    static void write_to_file(const char* file_path, const std::vector<u8>& raw_rgba, PNGHeader header);
    static std::vector<u8> add_borders(const std::vector<u8>& rgba_data,
                           PNGHeader& header,
                           u32 border_width,
                           u8 r = 0, u8 g = 0, u8 b = 0, u8 a = 255);

    PNGHeader get_header()
    {
        return m_header;
    }

    std::vector<u8>& get_data()
    {
        return m_data;
    }

private:
    PNGHeader m_header;
    std::vector<u8> m_data;
};

#endif // PNG_BORDER_PNG_HPP_
