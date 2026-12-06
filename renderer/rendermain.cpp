#include "application.h"
#include "screen.h"
#include "utils.h"
#include "code.h"
#include <iostream>
#include <string>
#include <fcntl.h>
#include <thread>
#include <atomic>
#include <csignal>
#include <cerrno>
#include <poll.h>
#include <unistd.h>

using namespace Render;

static std::thread listenning; // 监听主进程的信号
static std::atomic<uint32_t> state { WALLPAPER_STOP };
static std::atomic<bool> contextIsReady { false };
static std::string curFilePath;
static ScreenInfo screenInfo;
static int type;
static int signalPipe[2] = {-1, -1};

static_assert(std::atomic<uint32_t>::is_always_lock_free,
              "renderer state must be signal-handler safe");

static void signalHandler(int) {
    const uint8_t wakeByte = 1;
    if (signalPipe[1] >= 0) {
        ssize_t ignored = write(signalPipe[1], &wakeByte, sizeof(wakeByte));
        (void)ignored;
    }
}

static bool installSignalHandlers(){
    struct sigaction action{};
    action.sa_handler = signalHandler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;

    if (sigaction(SIGINT, &action, nullptr) < 0 ||
        sigaction(SIGTERM, &action, nullptr) < 0){
        return false;
    }
    return true;
}


static void changeState(char *data){
    // 规定前4个字节用于标识操作，第二段表示payload长度，4字节
    // 第三段记录数据
    // 切换文件时视频和图片文件用两个不同的操作码
    char *ptr = data;
    uint32_t code = *(uint32_t *)ptr;
    switch (code)
    {
        case EXEC_STOP_WALLPAPER:
            state.store(WALLPAPER_STOP);
            break;
        
        case EXEC_EXIT_WALLPAPER:
            state.store(WALLPAPER_EXIT);
            break;

        case EXEX_SWITCH_WALLPAPER_STATIC:{
            uint32_t len = *(uint32_t *)(ptr + 4);
            type = 0;
            char *str = ptr + 8;
            std::string path = std::string(str, len);
            curFilePath = path;
            state.store(WALLPAPER_SWITCH);
            
            break;
        }

        case EXEX_SWITCH_WALLPAPER_DYNAMIC:{
            uint32_t len = *(uint32_t *)(ptr + 4);
            type = 1;
            char *str = ptr + 8;
            std::string path = std::string(str, len);
            curFilePath = path;
            state.store(WALLPAPER_SWITCH);
            break;
        }

        case EXEC_RECEIVE_CONTEXT:{
            char *data = ptr + 8;
            screenInfo = *(ScreenInfo *)data;
            contextIsReady.store(true);
            break;
        } 

        case EXEC_WALLPAPER_RUNNING:
            state.store(WALLPAPER_RUNNING);
            break;
    }
}

int main(int argc, char* argv[]){
    // type为0是图片，为1是视频
    if (argc < 3){
        return 1;
    }

    if (pipe(signalPipe) != 0){
        perror("pipe failed");
        return 1;
    }
    fcntl(signalPipe[0], F_SETFD, FD_CLOEXEC);
    fcntl(signalPipe[1], F_SETFD, FD_CLOEXEC);

    if (!installSignalHandlers()){
        perror("sigaction failed");
        return 1;
    }

    // 获取读端的fd
    int readFD = -1;
    if (const char *readFDText = std::getenv("WALLPAPER_PARENT_FD")){
        int readFD_ = std::atoi(readFDText);
        if (readFD_ >= 0 && fcntl(readFD_, F_GETFD) != -1){
            readFD = readFD_;
        } else {
            return 1;
        }
    }

    state.store(WALLPAPER_RUNNING);

    // 启动监听线程
    listenning = std::thread([&]{
        char data[4096];
        while (true){
            if (state.load() == WALLPAPER_EXIT){
                break;
            }

            struct pollfd fds[2] = {};
            int fdCount = 0;
            if (readFD >= 0){
                fds[fdCount++] = {readFD, POLLIN, 0};
            }
            fds[fdCount++] = {signalPipe[0], POLLIN, 0};

            int pollResult = poll(fds, fdCount, -1);
            if (pollResult < 0){
                if (errno == EINTR) continue;
                state.store(WALLPAPER_EXIT);
                break;
            }

            for (int i = 0; i < fdCount; ++i){
                if (!(fds[i].revents & POLLIN)) continue;

                if (fds[i].fd == signalPipe[0]){
                    uint8_t wakeByte = 0;
                    while (read(signalPipe[0], &wakeByte, sizeof(wakeByte)) > 0){
                    }
                    state.store(WALLPAPER_EXIT);
                    break;
                }

                ssize_t parentResult = read(readFD, data, sizeof(data) - 1);
                if (parentResult > 0){
                    changeState(data);
                } else if (parentResult == 0 ||
                    (parentResult < 0 && errno != EAGAIN && errno != EINTR)){
                    state.store(WALLPAPER_EXIT);
                    break;
                }
            }

            if (state.load() == WALLPAPER_EXIT){
                break;
            }
        }
    });

    // 等待屏幕信息
    while (true){
        if (state.load() == WALLPAPER_EXIT){
            break;
        }
        if (contextIsReady.load()){
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    
    std::string filePath = std::string(argv[0]);
    std::string root = filePath.substr(0, filePath.find_last_of('/')) + "/";
    type = std::stoi(argv[2]);
    curFilePath = std::string(argv[1]);
    std::string file = curFilePath;

    while (true){
        if (state.load() == WALLPAPER_EXIT){
            break;
        }

        if (state.load() == WALLPAPER_STOP){
            std::this_thread::sleep_for(std::chrono::microseconds(100));
            continue;
        }
        
        if (state.load() == WALLPAPER_SWITCH){
            state.store(WALLPAPER_STOP);
            file = curFilePath;
            state.store(WALLPAPER_RUNNING);
        }

        Application::run1(file, type, root, state, screenInfo);
    }
    
    state.store(WALLPAPER_EXIT);
    if (listenning.joinable()){
        listenning.join();
    }
    return 0;
}
