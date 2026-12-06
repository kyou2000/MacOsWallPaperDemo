#pragma once
#include <thread>
#include <atomic>
#include <string>
#include "framesolt.h"

namespace Render{
    class VideoRender{
        public:
            VideoRender() = default;
            ~VideoRender() = default;

        public:
            virtual int loadVideo(const char* path, void *data) = 0;
            virtual void startDecodeThread() = 0;
            virtual void stopDecodeThread() = 0;
            virtual void clean() = 0;
    };
    
    
    struct MetalTextureBind{
        void *cvTexture = nullptr;
        void *mtlTexture = nullptr;
    };

    class VideoDecoderGPU : public VideoRender{
        public:
            VideoDecoderGPU() = default;
            ~VideoDecoderGPU();
            int loadVideo(const char* path, void *data) override;
            int switchVideo(const char* path);
            void startDecodeThread() override;
            void initMetalTextureCache(void *device);
            MetalTextureBind mapFrame(void *pixelBuffer);
            MetalFrame takeFrameFromSlot();
            void clean() override;
            void stopDecodeThread() override;
            static void freeCvTexture(void *cvTexture);

        private:
            bool reloadReader();
            bool decode();
            void insertFrameToSolt(void *pixel, double pts, bool startsNewTimeline);
            void clearFrameSlot();

        private:
            void *metalRenderer = nullptr;
            void *metalRenderOutput = nullptr;
            void *textureCache = nullptr;
            FrameSolt solt;
            std::string videoPath;
            std::atomic<bool> shouldStop{false};
            std::atomic<bool> shouldSwitch{false};
            std::atomic<bool> nextStartsNewTimeline{false};
            std::atomic<bool> isRunning{false};
            std::thread decodeThread;
    };
}
