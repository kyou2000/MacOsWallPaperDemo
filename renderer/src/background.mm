#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/QuartzCore.h>
#import <AppKit/AppKit.h>
#include <QuartzCore/QuartzCore.hpp>
#include <Metal/Metal.hpp>
#include <functional>
#include <atomic>
#include <csignal>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include "backgroundrender.h"
#include "application.h"
#include "videodecoder.h"
#include "state.h"
#include "ipc.h"

using namespace Render;
using namespace State;

// 用于调试
static inline void print(const char *cStr){
    NSLog(@"%s \n", cStr);
}

// C++全局变量
static BackgroundRender  render;
static std::atomic<bool> shouldQuit{false};
static ShaderMode        mode;
static int               ret;
CA::MetalLayer*          cppLayer = nullptr;
// 为了让C++桥接OC，这里增加指针
static BackgroundRender *g_render = nil;

@interface FrameTicker : NSObject
@property (nonatomic, strong) CADisplayLink *displayLink;
@property (nonatomic, assign) void (*renderFunc)(void);
- (void)tick:(CADisplayLink *)link;
@end

@implementation FrameTicker
- (void)tick:(CADisplayLink *)link {
    if (g_render && _renderFunc) {
        _renderFunc();
    }
}
@end

// OC全局变量
static NSWindow*         window      = nil;
static CAMetalLayer*     metalLayer  = nil;
static FrameTicker*      ticker      = nil;

static void SignalHandler(int sig) {
    shouldQuit.store(true, std::memory_order_release);
}


// 创建窗口函数
static void createWallpaperWindow(){
    // 窗口大小和渲染像素大小不同，需要乘缩放
    NSScreen *screen = [NSScreen mainScreen]; // 目前只管主屏幕的
    NSRect screenRect = screen.frame;
    CGFloat h = screenRect.size.height;
    CGFloat w = screenRect.size.width;
    CGFloat scale = screen.backingScaleFactor;
    NSRect rect = NSMakeRect(0, 0, w, h);
    window = [[NSWindow alloc]
        initWithContentRect:rect
        styleMask:NSWindowStyleMaskBorderless
        backing:NSBackingStoreBuffered
        defer:NO];

    window.level = CGWindowLevelForKey(kCGDesktopWindowLevelKey);
    window.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces
                            | NSWindowCollectionBehaviorStationary;

    window.ignoresMouseEvents = YES;
    window.opaque = NO;
    window.backgroundColor = [NSColor clearColor];
    window.hasShadow = NO;

    NSView* contentView = window.contentView;
    contentView.wantsLayer = YES;

    CAMetalLayer* layer = [CAMetalLayer layer];
    layer.drawableSize = CGSizeMake(w * scale, h * scale);
    contentView.layer = layer;

    [window orderFront:nil];

    // 调用c++接口,转换为c++指针
    cppLayer = (__bridge CA::MetalLayer *)layer;
}

static void init(const std::string& file, int type, const std::string& execPath){
    if (type == 0){
        mode = ShaderMode::ModePic;
    } else if (type == 1){
        mode = ShaderMode::ModeVideo;
    }

    if (mode == ShaderMode::ModeVideo){
        ret = render.initVideoDecoder(file);
        if (ret < 0){
            render.cleanVideoDecoder();
            return;
        }
    }
    
    render.setExecPath(execPath);
    if (mode == ShaderMode::ModePic){
        render.setFilepath(file);
    }

    ret = render.init((void *)cppLayer, mode);
    if (ret < 0){
        render.cleanVideoDecoder();
        render.destroy();
        return;
    }
    
    if (mode == ShaderMode::ModeVideo){
        render.startDecodeThread();
    }

    ticker = [[FrameTicker alloc] init];

    g_render = &render;
    
    if (mode == ShaderMode::ModeVideo) {
        ticker.renderFunc = []() {
            render.drawVideoFrame();
        };
    } else {
        ticker.renderFunc = []() {
            render.draw();
        };
    }

    ticker.displayLink = [window displayLinkWithTarget:ticker
                                            selector:@selector(tick:)];
    [ticker.displayLink addToRunLoop:[NSRunLoop mainRunLoop]
                            forMode:NSDefaultRunLoopMode];
}

static void clean(){
    [ticker.displayLink invalidate];
    render.destroy();
    
    if (mode == ShaderMode::ModeVideo){
        render.stopDecodeThread();
        render.cleanVideoDecoder();
    }

    [window orderOut:nil];
    window = nil;
}

// 测试通信函数
static void hello(void *usrData){
    printf("from child process\n");
}

void Application::run1(const std::string& file, int type, const std::string& execPath){
    signal(SIGINT, SignalHandler);
    signal(SIGTERM, SignalHandler);

    int parentWatchFd = -1;
    if (const char* parentFdText = std::getenv("WALLPAPER_PARENT_FD")){
        int candidateFd = std::atoi(parentFdText);
        if (candidateFd >= 0 && fcntl(candidateFd, F_GETFD) != -1){
            parentWatchFd = candidateFd;
        }
    }

    // Ipc::IPC parentMsg(false);
    // parentMsg.startListening(nullptr, hello);

    // parentMsg.sendMsg();

    @autoreleasepool {
        [NSApplication sharedApplication];
        createWallpaperWindow();
        init(file, type, execPath);

        // 进入主事件循环，窗口会一直显示
        while (!shouldQuit.load(std::memory_order_acquire)) {
            if (parentWatchFd != -1){
                char parentByte;
                ssize_t parentResult = read(parentWatchFd, &parentByte, 1);
                if (parentResult == 0 ||
                    (parentResult < 0 && errno != EAGAIN && errno != EINTR)){
                    shouldQuit.store(true, std::memory_order_release);
                    // 如果接收到停止信号立即停止解码线程
                    if (mode == ShaderMode::ModeVideo){
                        render.stopDecodeThread();
                    }
                    break;
                }
            }

            [[NSRunLoop mainRunLoop]
                runMode:NSDefaultRunLoopMode
            beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
        }

        clean();
    }

    // parentMsg.clean();
}
