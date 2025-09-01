all:
	g++ src/main.cpp src/png.cpp -I./src/ -lz -std=c++17 -o png_thingy
