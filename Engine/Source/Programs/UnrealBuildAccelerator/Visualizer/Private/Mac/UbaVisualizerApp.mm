// Copyright Epic Games, Inc. All Rights Reserved.

#import <Cocoa/Cocoa.h>

#include "UbaFile.h"
#include "UbaVisualizer.h"

// If you want to call into C++ code, declare your C++ functions here:
#ifdef __cplusplus
extern "C" {
#endif
void cpp_render_example(float width, float height);
#ifdef __cplusplus
}
#endif

namespace uba
{
    class VisualizerBackendMac : public VisualizerBackend
    {
    public:
        struct PaintContextMac : PaintContext
        {
			virtual SIZE GetClientSize() override
            {
                return clientSize;
            }
			virtual void SetBkMode(int mode) override {}
			virtual void SetPen(HPEN pen) override {}
			virtual void SetBrush(HBRUSH b) override {}
			virtual void SetFont(const Font& font, bool underlined = false) override { activeFont = font; }
			virtual void SetTextColor(COLORREF color) override {}
			virtual u32 SetTextAlign(u32 align) override { return 0; }

            int textOffsetX = 0;
            int textOffsetY = 0;
            NSRect textRect;

			virtual void Text(int x, int y, const RECT* lprect, StringView str) override
            {         
                NSString *text = [NSString stringWithUTF8String:str.data];

                if (!lprect)
                {
                    NSDictionary *attrs = @{
                        NSFontAttributeName: [NSFont systemFontOfSize:10.0],
                        NSForegroundColorAttributeName: [NSColor blackColor],
                    };
                    NSPoint pos = NSMakePoint(x + textOffsetX, y + textOffsetY);
                    [text drawAtPoint:pos withAttributes:attrs];
                }
                else
                {
                    NSMutableParagraphStyle *style = [[NSMutableParagraphStyle alloc] init];
                    style.lineBreakMode = NSLineBreakByTruncatingTail; // ... at the end
                    style.alignment = NSTextAlignmentLeft;

                    NSDictionary *attrs = @{
                        NSFontAttributeName: [NSFont systemFontOfSize:10.0],
                        NSForegroundColorAttributeName: [NSColor blackColor],
                        NSParagraphStyleAttributeName: style
                    };
                    NSRect textRect = NSMakeRect(x + textOffsetX, y + textOffsetY, lprect->right - lprect->left, lprect->bottom - lprect->right); // narrow rect

                    NSAttributedString *attrText = [[NSAttributedString alloc] initWithString:text attributes:attrs];
                    [attrText drawWithRect:textRect
                                options:NSStringDrawingUsesLineFragmentOrigin
                                context:nil];
                }
            }

			virtual COLORREF GetTextColor() { return {}; }
			virtual Font& GetFont() { return activeFont; }
			virtual void FillRect(const RECT& r, HBRUSH b)
            {
                [[NSColor greenColor] setFill];
                NSRect rect = NSMakeRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
                NSRectFill(rect);
            }
			virtual void Rectangle(int left, int top, int right, int bottom) {}
			virtual void Line(int fromX, int fromY, int toX, int toY) {}
			virtual void Polyline(const Vector<POINT>& polyLine) {}
			virtual void PolyPolyline(const POINT* points, const u32* lines, u32 lineCount) {}
			virtual void DrawCenteredText(const StringBuffer<>* rows, u32 rowCount, HBRUSH backgroundBrush) {}
			virtual SIZE GetTextSize(StringView str)
            {
                return { int(str.count)*8, 10 };
            }
			virtual void DrawCached(TraceView::BitmapCache& process, RECT rect, int offsetY, int textHeight, Font& processFont, RECT clippingRect, const Function<void(PaintContext& textCacheContext)>& func)
            {
                textOffsetX = rect.left;
                textOffsetY = rect.top;
                func(*this);
                textOffsetX = 0;
                textOffsetY = 0;
            }

			virtual POINT GetCursorClientPos() { return {}; }

            SIZE clientSize;
			Font activeFont;
        };

		virtual void ResetCaches() override {}
        virtual HBRUSH CreateSolidBrush(COLORREF color) override { return 0; }
    };

    class VisualizerMac : public Visualizer
    {
    public:
        VisualizerMac(VisualizerConfig& config, Logger& logger, VisualizerBackend& backend) : Visualizer(config, logger, backend)
        {
            char path[512];
            GetFullPathNameW("~/Trace.uba", 512, path, nullptr);

            m_fileName.Append(path);
            if (true)
            {
                m_trace.ReadFile(m_traceView, path, true);

                m_startTime = GetTime();
                
                bool changed = true;
                u64 time = 0;
                m_traceView.finished = false;
                m_trace.UpdateReadFile(m_traceView, time, changed);
                m_pauseStart = m_startTime + time;
                m_pauseTime = m_startTime - m_pauseStart;
                m_autoScroll = true;
                m_replay = 1;
            }
            else
                m_trace.ReadFile(m_traceView, path, false);

		    m_defaultFont.height = 14;
		    m_processFont.height = 14;
		    m_timelineFont.height = 14;
    		m_popupFont.height = 14;
        }
		virtual void PaintEmptyScreen(PaintContext& context) override
        {
            [[NSColor blackColor] setFill];
            NSRect rect = NSMakeRect(50, 50, 200, 100);
            NSRectFill(rect);
        }
		virtual void FinishIncompatible()
        {
        }

        void Paint(SIZE size)
        {
            m_clientWidth = size.cx;
            m_clientHeight = size.cy;

            uba::VisualizerBackendMac::PaintContextMac context;
            context.clientSize = size;
            RECT r { 0, 0, size.cx, size.cy };
            PaintAll(context, r);
        }

        void Update()
        {
            UpdateTrace();
        }
    };

	void Visualizer::UpdateFont(Font& font, int height, bool createUnderline)
    {
        font.height = height;
    }
}

@interface MyCanvasView : NSView
{
    NSTimeInterval _time;
    uba::VisualizerMac* _visualizer;
}
- (void)tick:(NSTimer *)timer;
@end

@implementation MyCanvasView


- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        _time = 0.0;

        uba::VisualizerConfig config("~/UbaVisualizerConfig.toml");
        config.boxHeight = 14;
        config.horizontalScaleValue = 1.0f;
        auto logger = new uba::LoggerWithWriter(uba::g_consoleLogWriter);
        auto backend = new uba::VisualizerBackendMac;

        _visualizer = new uba::VisualizerMac(config, *logger, *backend);

        // 60 FPS timer
        [NSTimer scheduledTimerWithTimeInterval:(1.0/60.0)
                                         target:self
                                       selector:@selector(tick:)
                                       userInfo:nil
                                        repeats:YES];
    }
    return self;
}

- (void)tick:(NSTimer *)timer {
    _time += 1.0 / 60.0;

    _visualizer->Update();

    // Request a redraw
    [self setNeedsDisplay:YES];
}



- (BOOL)isFlipped {
    // Use top-left origin like many 2D APIs (optional)
    return YES;
}

- (void)drawRect:(NSRect)dirtyRect {
   [super drawRect:dirtyRect];

    NSRect bounds = self.bounds;

    [[NSColor whiteColor] setFill];
    NSRectFill(bounds);
/*
    // Example: animate the line using _time
    [[NSColor blackColor] setStroke];
    NSBezierPath *path = [NSBezierPath bezierPath];

    CGFloat x = 10 + 50 * sin(_time * 2.0); // wiggle a bit

    [path moveToPoint:NSMakePoint(x, 10)];
    [path lineToPoint:NSMakePoint(bounds.size.width - x,
                                  bounds.size.height - 10)];
    [path stroke];
*/
    uba::SIZE size = { (int)bounds.size.width, (int)bounds.size.height };
    _visualizer->Paint(size);
}

@end

@interface AppDelegate : NSObject <NSWindowDelegate>
@end

@implementation AppDelegate
- (void)windowWillClose:(NSNotification *)notification {
    [NSApp terminate:nil];
}
@end

int main(int argc, const char * argv[]) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

        // --- Minimal menu bar with "Quit" (Cmd+Q) ---
        NSMenu *menubar = [[NSMenu alloc] init];
        NSMenuItem *appMenuItem = [[NSMenuItem alloc] init];
        [menubar addItem:appMenuItem];
        [NSApp setMainMenu:menubar];

        NSMenu *appMenu = [[NSMenu alloc] initWithTitle:@""];
        NSString *appName = [[NSProcessInfo processInfo] processName];
        NSMenuItem *quitItem =
            [[NSMenuItem alloc] initWithTitle:[NSString stringWithFormat:@"Quit %@", appName]
                                       action:@selector(terminate:)
                                keyEquivalent:@"q"];
        // Make sure it's Cmd+Q, not just 'q'
        [quitItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand];

        [appMenu addItem:quitItem];
        [appMenuItem setSubmenu:appMenu];
        // --- end menu setup ---

        // Create the window
        NSRect frame = NSMakeRect(200, 200, 800, 600);
        NSWindowStyleMask style =
            NSWindowStyleMaskTitled |
            NSWindowStyleMaskClosable |
            NSWindowStyleMaskResizable |
            NSWindowStyleMaskMiniaturizable;

        NSWindow *window = [[NSWindow alloc]
                            initWithContentRect:frame
                            styleMask:style
                            backing:NSBackingStoreBuffered
                            defer:NO];

        AppDelegate *delegate = [[AppDelegate alloc] init];
        [window setDelegate:delegate];
        [window setTitle:@"UbaVisualizer"];

        // Attach our canvas view
        MyCanvasView *view = [[MyCanvasView alloc] initWithFrame:frame];
        [window setContentView:view];
        [window makeKeyAndOrderFront:nil];

        // Make sure app shows in Dock and gets focus
        [NSApp activateIgnoringOtherApps:YES];

        // Enter the Cocoa event loop
        [NSApp run];
    }
    return 0;
}