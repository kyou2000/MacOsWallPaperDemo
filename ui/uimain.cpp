#include <string>
#include <vector>
#include <chrono>
#include <mutex>
#include "childprocess.h"
#include "videodecode.h"
#include "loadconfig.h"
#include "uiutils.h"
#include "screen.h"
#include "ipc.h"
#include "ui.h"

#define WALLPAPER_STATIC 0
#define WALLPAPER_DYNAMIC 1

namespace fs = std::filesystem;
using namespace UI;

static bool isWallPaperRunning = false; // 标记当前壁纸是否在渲染
static std::chrono::steady_clock::time_point firstFrameWallTime{};
static double firstFramePts = 0.0;
static bool isFirstFrame = true;
static std::string curFile; // 用户当前选择的文件
static std::string preFile;
// 1视频，0图片
static int type;
static std::atomic<bool> tag = {false};
static std::thread task;

static bool shouldPresentFrame(const VideoFrame& frame){
    const auto curTimes = std::chrono::steady_clock::now();
    if (isFirstFrame){
        firstFrameWallTime = curTimes;
        firstFramePts = frame.pts;
        isFirstFrame = false;
    }

    const double pts = frame.pts;
    const auto frameTimeOffset = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(pts - firstFramePts)
    );
    const auto targetWallTime = firstFrameWallTime + frameTimeOffset;
    if (targetWallTime > curTimes) {
        std::this_thread::sleep_until(targetWallTime);
    }
    return true;
}

// 测试回调函数
static void hello(void *usrData){
    printf("from main process \n");
}

int main(int argc, char* argv[]){
    // 定位子进程程序位置
    fs::path root = getRealExecPath();
    fs::path childPath = root / "WallPaperRenderer";

    // 获取屏幕信息
    int screenCount = 0;
    GetScreenInfo(nullptr, &screenCount);
    std::vector<ScreenInfo> screenInfos(screenCount);
    GetScreenInfo(screenInfos.data(), &screenCount);

    // ListScreenInfo(screenInfos.data(), screenInfos.size());

    if (!SDL_Init(SDL_INIT_VIDEO)){
        std::cerr << "SDL_Init failed: " << SDL_GetError() << '\n';
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow("WallPaper", 1024, 680,
                                          SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window){
        std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << '\n';
        SDL_Quit();
        return 1;
    }

    SDL_SetWindowHitTest(window, WindowHitTest, nullptr);

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer){
        std::cerr << "SDL_CreateRenderer failed: " << SDL_GetError() << '\n';
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    bool running = true;
    bool minimizeRequested = false;
    bool closeRequested = false;
    bool leftDown = false;
    bool clicked = false;
    VideoFrame frame;
    SDL_FPoint mousePosition{512.0f, 340.0f};
    FileSelectionState fileSelection;
    ImageData buffer; // 静态图片数据

    // 加载配置
    Config cfg;
    // 前端预览解码
    curFile = cfg.getFilePath();
    bool isFirst = cfg.isFirst();

    bool wpRenderStart = false;
    preFile = curFile;
    type = getFileType(curFile);
    VideoDecode viewDecode;
    if (curFile != "" && type >= 0){
        if (type == WALLPAPER_DYNAMIC){
            viewDecode.startDecodeThread(curFile);
            wpRenderStart = true;
        } else if(type == WALLPAPER_STATIC){
            if (loadImage(buffer, curFile) < 0){
                DrawMessageWindow("文件加载异常!", window);
            }
        } else {
            DrawMessageWindow("文件加载异常!", window);
        }
    } else {
        if (!isFirst){
            DrawMessageWindow("文件加载异常!", window);
        }
    }
    
    SDL_Texture* previewTexture = nullptr;
    int previewTextureWidth = 0;
    int previewTextureHeight = 0;

    // 启动通信进程
    // Ipc::IPC parentMsg(true);
    // parentMsg.startListening(nullptr, hello);
    
    ChildProcess wallpPaperbackend; // 后端渲染进程
    // 刚开始启动程序的时候根据历史记录的进行启动渲染
    if (wpRenderStart){
        std::vector<std::string> args = { curFile, std::to_string(type) };
        if (wallpPaperbackend.lunch(childPath, args) == 0){
            isWallPaperRunning = true;
        } else {
            DrawMessageWindow("壁纸启动失败!", window);
        }
        
    } else {
        if (!isFirst){
            DrawMessageWindow("当前没有可支持的文件!", window);
        }
    }
    
    while (running){
        SDL_Event event;
        while (SDL_PollEvent(&event)){
            switch (event.type){
            case SDL_EVENT_QUIT:
                running = false;
                break;

            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                leftDown = event.button.button == SDL_BUTTON_LEFT;
                break;

            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button == SDL_BUTTON_LEFT){
                    leftDown = false;
                    clicked = true;
                    mousePosition = SDL_FPoint{event.button.x, event.button.y};
                }
                break;

            case SDL_EVENT_MOUSE_MOTION:
                mousePosition = SDL_FPoint{event.motion.x, event.motion.y};
                break;

            default:
                break;
            }
        }

        if (type == WALLPAPER_DYNAMIC){
            frame = viewDecode.takeFrame();
            if (!frame.data.empty()){
                shouldPresentFrame(frame); // 限制播放速度
                UpdatePreviewTexture(renderer, &previewTexture,
                                    &previewTextureWidth, &previewTextureHeight,
                                    frame);
            }
        }

        int width = 0;
        int height = 0;
        SDL_GetWindowSize(window, &width, &height);
        SDL_SetRenderScale(renderer,
                           SDL_GetWindowPixelDensity(window),
                           SDL_GetWindowPixelDensity(window));
        Button openFileButton = MakeOpenFileButton();
        const Button closeButton = MakeCloseButton(static_cast<float>(width));
        const Button minimizeButton = MakeMinimizeButton(static_cast<float>(width));
        const Button fullscreenButton = MakeFullscreenButton(static_cast<float>(width));
        const float previewWidth = static_cast<float>(width) * 0.68f;
        const float previewHeight = static_cast<float>(height) * 0.52f;
        const SDL_FRect previewBounds{
            static_cast<float>(width - previewWidth) * 0.5f,
            112.0f,
            previewWidth,
            previewHeight
        };
        Button startButton = MakeActionButton(
            static_cast<float>(width), previewBounds,
            previewWidth * 0.5f - 126.0f - 12.0f, "设置为当前壁纸",
            SDL_Color{88, 182, 121, 245});
        Button stopButton = MakeActionButton(
            static_cast<float>(width), previewBounds,
            previewWidth * 0.5f + 12.0f, "停止壁纸播放",
            SDL_Color{255, 96, 92, 245});
        startButton.hovered = Contains(startButton.bounds, mousePosition);
        stopButton.hovered = Contains(stopButton.bounds, mousePosition);
        openFileButton.hovered = Contains(openFileButton.bounds, mousePosition);
        const bool closeHover = Contains(closeButton.bounds, mousePosition);
        const bool minimizeHover = Contains(minimizeButton.bounds, mousePosition);

        SDL_SetRenderDrawColor(renderer, 38, 42, 52, 255);
        SDL_RenderClear(renderer);

        const SDL_FRect titleBarBounds{0.0f, 0.0f,
                                       static_cast<float>(width), 44.0f};
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 18, 20, 26, 255);
        SDL_RenderFillRect(renderer, &titleBarBounds);

        DrawPreview(renderer, previewBounds, previewTexture,
                    previewTextureWidth, previewTextureHeight);
        DrawButton(renderer, closeButton, closeHover);
        DrawButton(renderer, minimizeButton, minimizeHover);
        DrawButton(renderer, fullscreenButton, false);
        DrawButton(renderer, openFileButton, openFileButton.hovered);
        DrawLabel(renderer, openFileButton);
        DrawButton(renderer, startButton, startButton.hovered);
        DrawLabel(renderer, startButton);
        DrawButton(renderer, stopButton, stopButton.hovered);
        DrawLabel(renderer, stopButton);

        SDL_RenderPresent(renderer);
        if (type == WALLPAPER_DYNAMIC){
            viewDecode.release();
        }

        // 监控文件发生改变
        {
            std::lock_guard<std::mutex> lock(fileSelection.fileMtx);
            if (fileSelection.requested){
                fileSelection.requested = false;
                preFile = curFile;
                curFile = fileSelection.selectedFile;
               
                // 确定文件是静态图还是视频
                type = getFileType(curFile);
                if (type < 0 && !fileIsExist(curFile)){
                    DrawMessageWindow("文件加载异常 !", window);
                }
                DestroyPreviewTexture(&previewTexture, &previewTextureWidth,
                                      &previewTextureHeight);
                if (type == WALLPAPER_DYNAMIC){
                    // 
                } else if (type == WALLPAPER_STATIC){
                    if (!task.joinable() && !tag.load()){
                        task = std::thread([&buffer, path = curFile]{
                            freeImage(buffer);
                            loadImage(buffer, path);
                            tag.store(true);
                        });
                    }
                } 
                // 清理之前的预览播放解码
                viewDecode.stopDecodeThread();
                isFirstFrame = true;
                if (type == WALLPAPER_DYNAMIC){
                    viewDecode.startDecodeThread(curFile);
                }
            }
        }

        if (tag.load()){
            // 更新图片预览
            task.join();
            tag.store(false);
            if (type == WALLPAPER_STATIC){
                UpdatePreviewTexture(renderer, &previewTexture,
                                     &previewTextureWidth, &previewTextureHeight,
                                     buffer);
            }
        }
        
        // 执行鼠标点击事件
        if (clicked){
            if (closeHover){
                closeRequested = true;
            }
            else if (minimizeHover){
                minimizeRequested = true;
            } else if (openFileButton.hovered){
                SDL_DialogFileFilter filters[] = {
                    {"Video", "mp4;mov;m4v"},
                    {"Image", "png;jpg;jpeg"},
                };
                SDL_ShowOpenFileDialog(HandleSelectedFile, &fileSelection,
                                       window, filters, 2, nullptr, false);
                
            } else if (stopButton.hovered){
                // 关闭壁纸渲染
                if (isWallPaperRunning){
                    wallpPaperbackend.stop(DEFAULT_WAIT_TIMES);
                    isWallPaperRunning = false;
                }
                
            } else if(startButton.hovered){
                // 设置当前预览为壁纸
                // 停止当前的壁纸渲染
                bool needSwtich = (preFile != curFile || !isWallPaperRunning)
                            && curFile != "";
                if (needSwtich){
                    if (isWallPaperRunning){
                        wallpPaperbackend.stop(DEFAULT_WAIT_TIMES);
                        isWallPaperRunning = false;
                    }
                    
                    // 启动新的壁纸渲染进程
                    std::vector<std::string> args = { curFile, std::to_string(type) };
                    if (wallpPaperbackend.lunch(childPath, args) == 0){
                        isWallPaperRunning = true;
                        preFile = curFile;
                    } else {
                        DrawMessageWindow("壁纸启动失败!", window);
                    }
                } else {
                    if (preFile != curFile){
                        DrawMessageWindow("当前不可设置为壁纸!", window);
                    }
                }
            }
            clicked = false;
        }

        if (minimizeRequested){
            SDL_MinimizeWindow(window);
            minimizeRequested = false;
        }
        if (closeRequested){
            running = false;
            wallpPaperbackend.stop(DEFAULT_WAIT_TIMES);
            isWallPaperRunning = false;
        }

        SDL_Delay(16);
    }

    wallpPaperbackend.stop(DEFAULT_WAIT_TIMES);
    isWallPaperRunning = false;
    viewDecode.stopDecodeThread();
    if (task.joinable()){
        task.join();
    }
    tag.store(false);
    if (previewTexture){
        SDL_DestroyTexture(previewTexture);
    }

    freeImage(buffer);

    cfg.writeBack(curFile);
    // parentMsg.clean();

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
