#include <iostream>

#include "png.hpp"

int main(int argc, const char* argv[])
{
    if (argc != 3)
    {
        std::cout << "Usage: " << argv[0] << " input_path output_path\n";
        return 1;
    }
    try
    {
        int bord = 0;
        int r, g, b;
        std::cout << "Please enter border size" << std::endl;
        std::cin >> bord;
        std::cout << "r, g, b" << std::endl;
        std::cin >> r;
        std::cin >> g;
        std::cin >> b;
        PNG image{argv[1]};
        auto h = image.get_header();
        auto rgba = image.get_raw_rgba();
        auto bordered = PNG::add_borders(rgba, h, bord, r, g, b);
        PNG::write_to_file(argv[2], bordered, h);
    }
    catch (std::exception& e)
    {
        std::cerr << e.what() << '\n';
    }
}
