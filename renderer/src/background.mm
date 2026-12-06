#import <Cocoa/Cocoa.h>
#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/QuartzCore.h>
#import <AppKit/AppKit.h>
#include <QuartzCore/QuartzCore.hpp>
#include <Metal/Metal.hpp>
#include <functional>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include "utils.h"
#include "backgroundrender.h"
#include "application.h"
#include "videodecoder.h"
#include "state.h"
#include "ipc.h"

using namespace Render;
using namespace State;

// 用于调试
static inline void println(const char *cStr){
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

// 创建窗口函数
static bool createWallpaperWindow(uint32_t screenId){
    // 窗口大小和渲染像素大小不同，需要乘缩放
    NSScreen *screen = nil;

    // 通过屏幕ID筛选
    for (NSScreen *screen_ in [NSScreen screens]) {
        NSDictionary *desc = [screen_ deviceDescription];
        NSNumber *screenNumber = [desc objectForKey:@"NSScreenNumber"];
        if ([screenNumber unsignedIntValue] == screenId) {
            screen = screen_;
        }
    }

    if (!screen){
        NSLog(@"Wallpaper screen not found: %u\n", screenId);
        return false;
    }

    NSRect screenRect = screen.frame;
    CGFloat h = screenRect.size.height;
    CGFloat w = screenRect.size.width;
    CGFloat scale = screen.backingScaleFactor;
    // 这里是用屏幕的左下角为起点
    CGFloat screenOrgx = screenRect.origin.x;
    CGFloat screenOrdy = screenRect.origin.y;
    NSRect rect = NSMakeRect(screenOrgx, screenOrdy, w, h);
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
    return true;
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

static bool needStop(std::atomic<uint32_t>& state){
    return state.load() == WALLPAPER_EXIT || state.load() == WALLPAPER_STOP || 
                                        state.load() == WALLPAPER_SWITCH;
}

void Application::run1(const std::string& file, int type, 
const std::string& execPath, std::atomic<uint32_t>& state, const ScreenInfo& info){
    @autoreleasepool {
        [NSApplication sharedApplication];
        if (!createWallpaperWindow(info.displayID)){
            return;
        }
        init(file, type, execPath);

        // 进入主事件循环，窗口会一直显示
        while (!needStop(state)){

            [[NSRunLoop mainRunLoop]
                runMode:NSDefaultRunLoopMode
            beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
        }

        clean();
    }
}
