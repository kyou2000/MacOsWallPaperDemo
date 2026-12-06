#include <string>
#include <vector>
#include <chrono>
#include <mutex>
#include "childprocess.h"
#include "videodecode.h"
#include "loadconfig.h"
#include "uiutils.h"
#include "code.h"
#include "ui.h"

#define WALLPAPER_STATIC 0
#define WALLPAPER_DYNAMIC 1

namespace fs = std::filesystem;
using namespace UI;

static bool sendRunningMessage(ChildProcess& ch){
    uint32_t code = EXEC_WALLPAPER_RUNNING;
    if (ch.sendMsg(&code, 4) != 4){
        return false;
    }
    return true;
}

static bool sendExitMesage(ChildProcess& ch){
    uint32_t code = EXEC_EXIT_WALLPAPER;
    if (ch.sendMsg(&code, sizeof(uint32_t)) != 4){
        return false;
    }
    return true;
}

static bool sendStopMessage(ChildProcess& ch){
    uint32_t code = EXEC_STOP_WALLPAPER;
    if (ch.sendMsg(&code, sizeof(uint32_t)) != 4){
        return false;
    }
    return true;
}

static bool sendSwitchMessage(ChildProcess& ch, int type, 
                    const std::string& file){
    size_t size = 9 + file.length();
    std::vector<uint8_t> data(size);
    uint32_t strLen = file.length();
    uint32_t code;
    if (type == WALLPAPER_STATIC){
        code = EXEX_SWITCH_WALLPAPER_STATIC;
    } else if(type == WALLPAPER_DYNAMIC){
        code = EXEX_SWITCH_WALLPAPER_DYNAMIC;
    }
    memcpy(data.data(), &code, 4);
    memcpy(data.data() + 4, &strLen, 4);
    memcpy(data.data() + 8, file.c_str(), file.length() + 1);
    if (ch.sendMsg(data.data(), size) != size){
        return false;
    }   
    return true;
}

static bool sendContextMessage(ChildProcess& ch, const ScreenInfo& info){
    uint32_t payloadSize = sizeof(ScreenInfo);
    size_t dataSize = 8 + payloadSize;
    uint32_t code = EXEC_RECEIVE_CONTEXT;
    std::vector<uint8_t> data(dataSize);
    
    memcpy(data.data(), &code, 4);
    memcpy(data.data() + 4, &payloadSize, 4);
    memcpy(data.data() + 8, &info, payloadSize);
    
    if (ch.sendMsg(data.data(), dataSize) != dataSize){
        return false;
    }
    return true;
}

struct ScreenContext{
    ScreenInfo screenInfo;
    bool isWallPaperRunning; // 标记当前壁纸是否在渲染
    std::chrono::steady_clock::time_point firstFrameWallTime{};
    double firstFramePts;
    bool isFirstFrame;
    std::string curFile; // 用户当前选择的文件
    std::string preFile;
    int type;
    ChildProcess process;
    bool isFirst;
};

constexpr int firstFd = 3;
// UI进程必要变量
static std::chrono::steady_clock::time_point firstFrameWallTime{};
static double firstFramePts = 0.0;
static bool isFirstFrame = true;
static std::atomic<bool> tag = {false};
static std::thread task;
static ScreenContext *curContext = nullptr;
static int curContextIndex = 0;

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

int main(int argc, char* argv[]){
    // 定位子进程程序位置
    fs::path root = getRealExecPath();
    fs::path childPath = root / "WallPaperRenderer";

    // 获取屏幕信息
    int screenCount = 0;
    GetScreenInfo(nullptr, &screenCount);
    std::vector<ScreenInfo> screenInfos(screenCount);
    GetScreenInfo(screenInfos.data(), &screenCount);

    // 创建Context
    std::vector<ScreenContext> ctx(screenCount);
    std::vector<int> readFds(screenCount);
    // 初始化上下文
    for (int i = 0; i < screenCount; i++){
        ctx[i].screenInfo = screenInfos[i];
        ctx[i].curFile = "";
        ctx[i].preFile = "";
        ctx[i].type = -1;
        ctx[i].isFirstFrame = true;
        ctx[i].isWallPaperRunning = false;
        ctx[i].isFirst = true;
        readFds[i] = firstFd + i;
    }
    
    curContext = &ctx[curContextIndex]; // 默认为第一个屏幕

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
    bool screenDropdownExpanded = false;
    bool leftDown = false;
    bool clicked = false;
    VideoFrame frame;
    SDL_FPoint mousePosition{512.0f, 340.0f};
    FileSelectionState fileSelection;
    ImageData buffer; // 静态图片数据
    
    // 前端预览解码
    VideoDecode viewDecode;
    SDL_Texture* previewTexture = nullptr;
    int previewTextureWidth = 0;
    int previewTextureHeight = 0;
    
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

        if (curContext->type == WALLPAPER_DYNAMIC){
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
        ScreenDropdown screenDropdown = MakeScreenDropdown(curContextIndex);
        screenDropdown.expanded = screenDropdownExpanded;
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
        const bool screenDropdownHover =
            Contains(screenDropdown.bounds, mousePosition);
        
        int screenDropdownHoverIndex = -1;
        if (screenDropdownExpanded && !screenDropdownHover){
            const SDL_FRect menuBounds{
                screenDropdown.bounds.x,
                screenDropdown.bounds.y + screenDropdown.bounds.h + 4.0f,
                screenDropdown.bounds.w,
                static_cast<float>(screenCount) * 32.0f
            };
            if (Contains(menuBounds, mousePosition)){
                screenDropdownHoverIndex = static_cast<int>(
                    (mousePosition.y - menuBounds.y - 4.0f) / 32.0f);
                if (screenDropdownHoverIndex < 0 ||
                    screenDropdownHoverIndex >= screenCount){
                    screenDropdownHoverIndex = -1;
                }
            }
        }
        screenDropdown.hoverIndex = screenDropdownHoverIndex;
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
        DrawScreenDropdown(renderer, screenDropdown, screenCount);
        const std::string currentScreenLabel =
            "当前屏幕：" + std::to_string(curContextIndex + 1);
        const SDL_FRect currentScreenBounds{
            228.0f, 56.0f, 104.0f, 30.0f
        };
        DrawChineseLabel(renderer, currentScreenLabel.c_str(),
                         currentScreenBounds, SDL_Color{236, 238, 244, 230});
        DrawButton(renderer, startButton, startButton.hovered);
        DrawLabel(renderer, startButton);
        DrawButton(renderer, stopButton, stopButton.hovered);
        DrawLabel(renderer, stopButton);

        SDL_RenderPresent(renderer);
        if (curContext->type == WALLPAPER_DYNAMIC){
            viewDecode.release();
        }

        // 监控文件发生改变
        {
            std::lock_guard<std::mutex> lock(fileSelection.fileMtx);
            if (fileSelection.requested){
                fileSelection.requested = false;
                curContext->preFile = curContext->curFile;
                curContext->curFile = fileSelection.selectedFile;
               
                // 确定文件是静态图还是视频
                curContext->type = getFileType(curContext->curFile);
                if (curContext->type < 0 && !fileIsExist(curContext->curFile)){
                    DrawMessageWindow("文件加载异常 !", window);
                }
                DestroyPreviewTexture(&previewTexture, &previewTextureWidth,
                                      &previewTextureHeight);
                if (curContext->type == WALLPAPER_DYNAMIC){
                    // 
                } else if (curContext->type == WALLPAPER_STATIC){
                    if (!task.joinable() && !tag.load()){
                        task = std::thread([&buffer, path = curContext->curFile]{
                            freeImage(buffer);
                            loadImage(buffer, path);
                            tag.store(true);
                        });
                    }
                } 
                // 清理之前的预览播放解码
                viewDecode.stopDecodeThread();
                isFirstFrame = true;
                if (curContext->type == WALLPAPER_DYNAMIC){
                    viewDecode.startDecodeThread(curContext->curFile);
                }
            }
        }

        if (tag.load()){
            // 更新图片预览
            task.join();
            tag.store(false);
            if (curContext->type == WALLPAPER_STATIC){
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
        } else if (screenDropdownHoverIndex >= 0 && screenDropdownHoverIndex < screenCount){
                // 切换屏幕上下文
                curContextIndex = screenDropdownHoverIndex;
                curContext = &ctx[curContextIndex];
                DestroyPreviewTexture(&previewTexture,
                                      &previewTextureWidth,
                                      &previewTextureHeight);
                viewDecode.stopDecodeThread();
                isFirstFrame = true;
                if (curContext->type == WALLPAPER_DYNAMIC &&
                    !(curContext->curFile == "")){
                    viewDecode.startDecodeThread(curContext->curFile);
                }
                screenDropdownExpanded = false;

            } else if (screenDropdownHover && !screenDropdownExpanded){
                screenDropdownExpanded = true;
            } else if (openFileButton.hovered){
                // 打开文件目录
                SDL_DialogFileFilter filters[] = {
                    {"Video", "mp4;mov;m4v"},
                    {"Image", "jpg;jpeg"},
                };
                SDL_ShowOpenFileDialog(HandleSelectedFile, &fileSelection,
                                       window, filters, 2, nullptr, false);

                
            } else if (stopButton.hovered){
                // 停止壁纸渲染
                if (curContext->isWallPaperRunning){
                    sendStopMessage(curContext->process);
                    curContext->isWallPaperRunning = false;
                }
                
            } else if(startButton.hovered){
                // 设置当前预览为壁纸
                // 当前如果渲染进程没有在运行，先开始运行子渲染进程
                if (!curContext->process.isRunning() && curContext->curFile != ""){
                    
                    std::vector<std::string> args = { curContext->curFile, std::to_string(curContext->type) };
                    if (curContext->process.lunch(childPath, args, readFds[curContextIndex]) == 0){
                        
                        if (!sendContextMessage(curContext->process, curContext->screenInfo)){
                            printf("send Context Error\n");
                        }

                        if (!sendRunningMessage(curContext->process)){
                            printf("send Running Error\n");
                        }
                        curContext->isWallPaperRunning = true;
                    }
                    
                } else {
                    bool needSwtich = (curContext->preFile != curContext->curFile || !curContext->isWallPaperRunning)
                                && curContext->curFile != "";
                    if (needSwtich){
                        if (curContext->isWallPaperRunning){
                            curContext->isWallPaperRunning = false;
                            isFirstFrame = true;
                        }

                        // std::cout << "cur file = " <<  curContext->curFile << std::endl;
                        if (!sendSwitchMessage(curContext->process, curContext->type, curContext->curFile)){
                            printf("play error !\n");
                        }
                        if (!sendRunningMessage(curContext->process)){
                            printf("send Running Error\n");
                        }
                        curContext->isWallPaperRunning = true;
                    } else {
                        DrawMessageWindow("当前不可设置为壁纸!", window);
                    }
                }
            }
            if (screenDropdownExpanded && !screenDropdownHover &&
                screenDropdownHoverIndex < 0){
                screenDropdownExpanded = false;
            }
            clicked = false;
        }

        if (minimizeRequested){
            SDL_MinimizeWindow(window);
            minimizeRequested = false;
        }
        if (closeRequested){
            running = false;
            // 先发送停止信息，多个渲染同时停止
            for (int i = 0; i < screenCount; i++){
                ScreenContext *context_ = &ctx[i];
                if (context_->process.isRunning()){
                    sendExitMesage(context_->process);
                    context_->isWallPaperRunning = false;
                }
            }
        }

        SDL_Delay(16);
    }

    for (int i = 0; i < screenCount; i++){
        if (ctx[i].process.isRunning()){
            ctx[i].process.stop(DEFAULT_WAIT_TIMES);
            ctx[i].isWallPaperRunning = false;
        }
    }

    viewDecode.stopDecodeThread();
    if (task.joinable()){
        task.join();
    }
    tag.store(false);
    if (previewTexture){
        SDL_DestroyTexture(previewTexture);
    }

    freeImage(buffer);

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
