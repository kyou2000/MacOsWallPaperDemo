#pragma once

#include <vector>
#include <fstream>
#include <string>
#include <cstdint>
#include <stdexcept>

namespace Render{
    static constexpr uint32_t WALLPAPER_RUNNING = 0;
    static constexpr uint32_t WALLPAPER_STOP = 1;
    static constexpr uint32_t WALLPAPER_SWITCH = 2;
    static constexpr uint32_t WALLPAPER_EXIT = 3;

    struct Image{
        public:
            Image() = default;
            ~Image(){
                freeData();
            }
            
            unsigned char *data;
            int32_t width;
            int32_t hight;
            int32_t channels;

            size_t getDataSize(){
                return width * hight * channels;
            }

        private:
            void freeData();
    };

    std::vector<char> loadShader(const std::string& shaderPath);

    int loadImage(Image& image, const std::string& imagePath);

    static inline void printImageInfo(const Image& image){
        printf("width = %d, hight = %d, channels = %d\n", image.width, image.hight, image.channels);
        
    }
}