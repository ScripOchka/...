#include <arpa/inet.h>
#include <iostream>
#include <array>
#include <fstream>
#include <stdexcept>
#include <zlib.h>
#include <cstring>

#include "png.hpp"

struct RGBAColor
{
    u8 r, g, b, a;
};


const std::array<u8, 8> PNG_SIGNATURE = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};

static void check_file_header(std::ifstream& file);
static u32 read_u32_be(std::ifstream& f);
static std::vector<u8> decompress_zlib(const std::vector<u8>& input);
static u32 crc_chunk(const char* type, const u8* data, size_t length);
static void write_chunk(std::ofstream& out, const char* type, const std::vector<u8>& data);
static int paeth_predictor(int a, int b, int c);

static std::vector<u8> unfilter_line(
        const u8* data_ptr, size_t stride, size_t bytes_per_pixel,
        u32 y, u32 width, const std::vector<u8>& image
);

static RGBAColor pixel_to_rgba( const u8* pixel, u8 color_type, u8 bit_depth);

PNG::PNG(const char* file_path)
{
    std::ifstream f{file_path, std::fstream::binary};
    if (!f)
    {
        throw std::runtime_error("Cannot open input file");
    }

    check_file_header(f);

    PNG::PNGHeader header{};
    std::vector<u8> idat_data;

    while (true)
    {
        u32 length = read_u32_be(f);
        std::array<char, 4> type{};
        f.read(type.data(), 4);
        std::vector<u8> chunk_data(length);
        f.read(reinterpret_cast<char*>(chunk_data.data()), length);
        u32 crc;
        f.read(reinterpret_cast<char*>(&crc), 4); // can ignore for now

        std::string type_str(type.data(), 4);

        if (type_str == "IHDR")
        {
            header.width =
                u32(chunk_data[0] << 24) | u32(chunk_data[1] << 16) | u32(chunk_data[2] << 8) | chunk_data[3];
            header.height =
                u32(chunk_data[4] << 24) | u32(chunk_data[5] << 16) | u32(chunk_data[6] << 8) | chunk_data[7];
            header.bit_depth = chunk_data[8];
            header.color_type = chunk_data[9];
            header.compression_method = chunk_data[10];
            header.filter_method = chunk_data[11];
            header.interlace_method = chunk_data[12];
        }
        else if (type_str == "IDAT")
        {
            idat_data.insert(idat_data.end(), chunk_data.begin(), chunk_data.end());
        }
        else if (type_str == "IEND")
        {
            break;
        }
    }

    std::vector<u8> decompressed = decompress_zlib(idat_data);

    m_header = header;
    m_data = std::move(decompressed);
}

std::vector<u8> PNG::get_raw_rgba(const std::vector<u8>& palette)
{
    const u32 width = m_header.width;
    const u32 height = m_header.height;
    const u8 color_type = m_header.color_type;
    const u8 bit_depth = m_header.bit_depth;

    // Определяем количество каналов и поддерживаемые форматы
    const u8 channels = [color_type]()
    {
        switch (color_type)
        {
        case 0:
            return 1; // Grayscale
        case 2:
            return 3; // RGB
        case 3:
            return 1; // Palette
        case 4:
            return 2; // Grayscale + Alpha
        case 6:
            return 4; // RGBA
        default:
            throw std::runtime_error("Unsupported color type");
        }
    }();

    std::vector<u8> result;
    result.reserve(width * height * 4);

    const size_t bytes_per_pixel = (bit_depth * channels + 7) / 8;
    const size_t stride = width * bytes_per_pixel;
    const u8* data_ptr = m_data.data();

    for (u32 y = 0; y < height; ++y)
    {
        std::vector<u8> unfiltered_line =
            unfilter_line(
                data_ptr, stride, bytes_per_pixel, y, width, result
            );

        for (u32 x = 0; x < width; ++x)
        {
            const u8* pixel = unfiltered_line.data() + x * bytes_per_pixel;
            RGBAColor col = pixel_to_rgba(pixel, color_type, bit_depth);

            result.push_back(col.r);
            result.push_back(col.g);
            result.push_back(col.b);
            result.push_back(col.a);
        }
    }

    return result;
}

static std::vector<u8> unfilter_line(
        const u8* data_ptr, size_t stride, size_t bytes_per_pixel,
        u32 y, u32 width, const std::vector<u8>& image
)
{
    const u8 filter_type = data_ptr[y * (stride + 1)];
    const u8* line = data_ptr + y * (stride + 1) + 1;

    std::vector<u8> unfiltered_line(stride);
    for (u32 x = 0; x < stride; ++x)
    {
        u8 left = x >= bytes_per_pixel ? unfiltered_line[x - bytes_per_pixel] : 0;
        u8 up = y > 0 ? image[((y - 1) * width + x / bytes_per_pixel) * 4 + (x % bytes_per_pixel)] : 0;
        u8 upleft = (y > 0 && x >= bytes_per_pixel)
            ? image[((y - 1) * width + (x - bytes_per_pixel) / bytes_per_pixel) * 4 +
            ((x - bytes_per_pixel) % bytes_per_pixel)]
            : 0;

        u8 value = line[x];
        switch (filter_type)
        {
            case 0: // None
                break;
            case 1: // Sub
                value += left;
                break;
            case 2: // Up
                value += up;
                break;
            case 3: // Average
                value += (left + up) / 2;
                break;
            case 4: // Paeth
                value += paeth_predictor(left, up, upleft);
                break;
            default:
                throw std::runtime_error("Unknown filter type");
        }
        unfiltered_line[x] = value;
    }
    return unfiltered_line;
}

static RGBAColor pixel_to_rgba( const u8* pixel, u8 color_type, u8 bit_depth)
{
    u8 r = 0, g = 0, b = 0, a = 255; // По умолчанию непрозрачный

    switch (color_type)
    {
        case 0: // Grayscale
            r = g = b = pixel[0];
            if (bit_depth < 8)
            {
                r = g = b = (pixel[0] << (8 - bit_depth)) | (pixel[0] >> (2 * bit_depth - 8));
            }
            break;

        case 2: // RGB
            r = pixel[0];
            g = pixel[1];
            b = pixel[2];
            break;

        case 3: // Palette
            throw std::runtime_error("Palettes not supported");

        case 4: // Grayscale + Alpha
            r = g = b = pixel[0];
            break;

        case 6: // RGBA
            r = pixel[0];
            g = pixel[1];
            b = pixel[2];
            break;
        default:
            throw std::runtime_error("Bad color type");
    }

    return { r, g, b, a };
}

void PNG::write_to_file(const char* file_path, const std::vector<u8>& raw_rgba, PNGHeader header)
{
    // Проверяем, что данные соответствуют ожидаемому размеру для RGBA
    if (raw_rgba.size() != header.width * header.height * 4)
    {
        throw std::runtime_error("Invalid RGBA data size");
    }

    std::ofstream out(file_path, std::ofstream::binary);
    if (!out)
    {
        throw std::runtime_error("Cannot open output file");
    }

    // Записываем сигнатуру PNG
    out.write(reinterpret_cast<const char*>(PNG_SIGNATURE.data()), PNG_SIGNATURE.size());

    // Обновляем заголовок для RGBA формата
    header.color_type = 6; // RGBA
    header.bit_depth = 8;  // 8 бит на канал

    // Записываем IHDR chunk
    std::vector<u8> ihdr_data(13);
    ihdr_data[0] = (header.width >> 24) & 0xFF;
    ihdr_data[1] = (header.width >> 16) & 0xFF;
    ihdr_data[2] = (header.width >> 8) & 0xFF;
    ihdr_data[3] = header.width & 0xFF;
    ihdr_data[4] = (header.height >> 24) & 0xFF;
    ihdr_data[5] = (header.height >> 16) & 0xFF;
    ihdr_data[6] = (header.height >> 8) & 0xFF;
    ihdr_data[7] = header.height & 0xFF;
    ihdr_data[8] = header.bit_depth;
    ihdr_data[9] = header.color_type;
    ihdr_data[10] = header.compression_method;
    ihdr_data[11] = header.filter_method;
    ihdr_data[12] = header.interlace_method;
    write_chunk(out, "IHDR", ihdr_data);

    // Подготавливаем данные с фильтрами
    const size_t bytes_per_pixel = 4; // RGBA = 4 байта на пиксель
    const size_t stride = header.width * bytes_per_pixel;
    std::vector<u8> filtered_data;
    filtered_data.reserve(header.height * (stride + 1));

    for (u32 y = 0; y < header.height; ++y)
    {
        filtered_data.push_back(0);

        const u8* scanline = raw_rgba.data() + y * stride;
        for (u32 x = 0; x < stride; ++x)
        {
            u8 value = scanline[x];
            filtered_data.push_back(value);
        }
    }

    // Сжимаем данные с использованием zlib
    z_stream zs{};
    zs.zalloc = Z_NULL;
    zs.zfree = Z_NULL;
    zs.opaque = Z_NULL;

    if (deflateInit(&zs, Z_DEFAULT_COMPRESSION) != Z_OK)
    {
        throw std::runtime_error("deflateInit failed");
    }

    std::vector<u8> compressed_data(deflateBound(&zs, filtered_data.size()));
    zs.next_in = filtered_data.data();
    zs.avail_in = filtered_data.size();
    zs.next_out = compressed_data.data();
    zs.avail_out = compressed_data.size();

    if (deflate(&zs, Z_FINISH) != Z_STREAM_END)
    {
        deflateEnd(&zs);
        throw std::runtime_error("deflate failed");
    }
    compressed_data.resize(zs.total_out);
    deflateEnd(&zs);

    // Записываем IDAT chunk
    write_chunk(out, "IDAT", compressed_data);

    // Записываем IEND chunk
    write_chunk(out, "IEND", {});

    out.close();
}

std::vector<u8> PNG::add_borders(const std::vector<u8>& rgba_data,
                           PNGHeader& header,
                           u32 border_width,
                           u8 r, u8 g, u8 b, u8 a)
{
    if (border_width == 0) {
        return rgba_data;
    }

    u32 original_width = header.width;
    u32 original_height = header.height;

    // Новая ширина и высота с учетом рамок
    u32 new_width = original_width + 2 * border_width;
    u32 new_height = original_height + 2 * border_width;

    // Создаем новый буфер для изображения с рамками
    std::vector<u8> result(new_width * new_height * 4, 0);

    // Заполняем все пиксели цветом рамки (по умолчанию черный)
    for (size_t i = 0; i < result.size(); i += 4) {
        result[i] = r;     // R
        result[i+1] = g;   // G
        result[i+2] = b;   // B
        result[i+3] = a;   // A
    }

    // Копируем оригинальное изображение в центр
    for (u32 y = 0; y < original_height; ++y) {
        for (u32 x = 0; x < original_width; ++x) {
            // Позиция в исходном изображении
            size_t src_pos = (y * original_width + x) * 4;

            // Позиция в новом изображении (со сдвигом на border_width)
            size_t dst_pos = ((y + border_width) * new_width + (x + border_width)) * 4;

            // Копируем RGBA пиксель
            result[dst_pos] = rgba_data[src_pos];       // R
            result[dst_pos+1] = rgba_data[src_pos+1];   // G
            result[dst_pos+2] = rgba_data[src_pos+2];   // B
            result[dst_pos+3] = rgba_data[src_pos+3];   // A
        }
    }

    header.width = new_width;
    header.height = new_height;
    return result;
}

static void check_file_header(std::ifstream& file)
{
    std::array<u8, 8> sig{};
    file.read(reinterpret_cast<char*>(&sig), 8);
    if (sig != PNG_SIGNATURE)
    {
        throw std::runtime_error("Not a png file");
    }
}

static u32 read_u32_be(std::ifstream& f)
{
    u8 b[4];
    f.read(reinterpret_cast<char*>(b), 4);
    return u32(u32(b[0]) << 24) | u32(u32(b[1]) << 16) | u32(u32(b[2]) << 8) | u32(b[3]);
}

static std::vector<u8> decompress_zlib(const std::vector<u8>& input)
{
    constexpr size_t chunk_size = 16384;
    std::vector<u8> output;
    output.reserve(input.size());

    z_stream zs{};
    zs.zalloc = Z_NULL;
    zs.zfree = Z_NULL;
    zs.opaque = Z_NULL;
    zs.next_in = const_cast<Bytef*>(input.data());
    zs.avail_in = u32(input.size());

    if (inflateInit(&zs) != Z_OK)
    {
        throw std::runtime_error("inflateInit failed");
    }

    std::array<u8, chunk_size> buffer;
    int ret;

    do
    {
        zs.next_out = buffer.data();
        zs.avail_out = buffer.size();

        ret = inflate(&zs, Z_NO_FLUSH);
        if (ret == Z_STREAM_ERROR || ret == Z_DATA_ERROR || ret == Z_MEM_ERROR)
        {
            inflateEnd(&zs);
            throw std::runtime_error("inflate failed");
        }

        size_t bytes_written = buffer.size() - zs.avail_out;
        output.insert(output.end(), buffer.begin(), buffer.begin() + bytes_written);
    } while (ret != Z_STREAM_END);

    inflateEnd(&zs);
    return output;
}

static u32 crc_chunk(const char* type, const u8* data, size_t length)
{
    u64 crc = crc32(0, Z_NULL, 0);
    crc = crc32(crc, reinterpret_cast<const Bytef*>(type), 4);
    if (data)
    {
        crc = crc32(crc, data, u32(length));
    }
    return u32(crc);
}

static void write_chunk(std::ofstream& out, const char* type, const std::vector<u8>& data)
{
    u32 length = htonl(u32(data.size()));
    out.write(reinterpret_cast<const char*>(&length), 4);
    out.write(type, 4);
    if (!data.empty())
    {
        out.write(reinterpret_cast<const char*>(data.data()), u32(data.size()));
    }

    u32 crc = htonl(crc_chunk(type, data.data(), data.size()));
    out.write(reinterpret_cast<const char*>(&crc), 4);
}

static int paeth_predictor(int a, int b, int c)
{
    int p = a + b - c;
    int pa = std::abs(p - a);
    int pb = std::abs(p - b);
    int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc)
        return a;
    if (pb <= pc)
        return b;
    return c;
}
