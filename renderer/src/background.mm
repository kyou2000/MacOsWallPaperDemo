#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/QuartzCore.h>
#import <AppKit/AppKit.h>
#include <QuartzCore/QuartzCore.hpp>
#include <Metal/Metal.hpp>
#include <functional>
#include <xpc/xpc.h>
#include <dispatch/dispatch.h>
#include <atomic>
#include <csignal>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include "backgroundrender.h"
#include "application.h"
#include "videorender.h"
#include "state.h"

using namespace Render;
using namespace State;

static inline void print(const char *cStr){
    NSLog(@"%s \n", cStr);
}

// C++全局变量
static BackgroundRender  render;
static VideoRender       videoRender;
static std::atomic<bool> shouldQuit{false};
static ShaderMode        mode;
static int               ret;
CA::MetalLayer*          cppLayer = nullptr;
// 为了让OC循环中使用c++的函数，这里编写一个类进行回调函数注册
static BackgroundRender* g_render = nullptr;
static VideoRender*      g_videoRender = nullptr;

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

// xpc通信
void SetupXPCOnMainThread() {
    // 1. 创建 Mach Service 连接（替换为你的实际 Service Name）
    xpc_connection_t conn = xpc_connection_create_mach_service(
        "com.yourapp.renderer.ipc", 
        NULL, 
        0
    );
    
    // 2. 核心绑定：将 Event Handler 指定到主队列
    // NSRunLoop runMode:beforeDate: 循环会自动驱动此队列
    xpc_connection_set_target_queue(conn, dispatch_get_main_queue());
    
    // 3. 设置消息处理回调
    xpc_connection_set_event_handler(conn, ^(xpc_object_t event){
        // 此 Block 现在保证在主线程执行
        if (xpc_get_type(event) != XPC_TYPE_DICTIONARY) return;
        
        // 获取到操作码
        int64_t action = xpc_dictionary_get_int64(event, "action_code");

        // 获取文件路径
        const char* rawPath = xpc_dictionary_get_string(event, "file_path");
        // 必须立即拷贝字符串，Block 结束后指针失效
        std::string safePath = rawPath ? rawPath : "";

        // 获取文件类型
        int64_t file_type = xpc_dictionary_get_int64(event, "type");
        
        // 直接调用你的状态机（已在主线程，无需再 dispatch_async）
        // stateMachine.HandleAction(action, safePath);
    });
    
    // 4. 激活连接
    xpc_connection_resume(conn);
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
        ret = videoRender.loadVideo(file.c_str());
        if (ret < 0){
            videoRender.clean();
            return;
        }
    }
    
    render.setExecPath(execPath);
    if (mode == ShaderMode::ModePic){
        render.setFilepath(file);
    }

    ret = render.init((void *)cppLayer, mode, videoRender);
    if (ret < 0){
        render.destroy();
        videoRender.clean();
        return;
    }
    
    if (mode == ShaderMode::ModeVideo){
        videoRender.startDecodeThread();
    }

    g_render = &render;
    g_videoRender = &videoRender;

    ticker = [[FrameTicker alloc] init];
    
    if (mode == ShaderMode::ModeVideo) {
        ticker.renderFunc = []() {
            g_render->drawVideoFrame(*g_videoRender);
        };
    } else {
        ticker.renderFunc = []() {
            g_render->draw();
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
        videoRender.stopDecodeThread();
        videoRender.clean();
    }

    [window orderOut:nil];
    window = nil;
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
                        videoRender.stopDecodeThread();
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
}

