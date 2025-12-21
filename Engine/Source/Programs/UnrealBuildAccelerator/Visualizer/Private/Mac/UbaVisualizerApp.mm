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
	class VisualizerBackendMac final : public VisualizerBackend
	{
	public:
		static constexpr int BitmapCacheHeight = 16*1024;

		struct Bitmap
		{
			size_t w, h;
			size_t bytesPerRow;
			CGColorSpaceRef cs;
			CGContextRef bmpCtx;
			CGImageRef img;
			void* pixels;
		};

		struct PaintContextMac final : PaintContext
		{
			virtual SIZE GetClientSize() override
 			{
				return clientSize;
			}
			virtual void SetPen(PenHandle pen) override
			{
				CGContextSetStrokeColorWithColor(ctx, (CGColorRef)pen);
			}
			virtual void SetBrush(BrushHandle b) override
			{
				CGContextSetFillColorWithColor(ctx, (CGColorRef)b);
			}
			virtual void SetFont(const Font& font, bool underlined = false) override
			{
				activeFont = font;
			}
			virtual void SetTextColor(COLORREF color) override
			{
				activeTextColor = color;
				if (activeTextColorRef)
					CFRelease(activeTextColorRef);
				float r = float(GET_RED(color))/255.0f;
				float g = float(GET_GREEN(color))/255.0f;
				float b = float(GET_BLUE(color))/255.0f;
				CGFloat comps[4] = { r, g, b, 1.0 }; // black
				activeTextColorRef = CGColorCreate(owner.colorSpaceRef, comps);
			}
			virtual void Text(int x, int y, StringView str, const RECT* clipRect) override
			{
				// --- Convert UTF-8 to CFString ---
				CFStringRef cfStr = CFStringCreateWithBytes(
					kCFAllocatorDefault,
					reinterpret_cast<const UInt8*>(str.data),
					static_cast<CFIndex>(str.count),
					kCFStringEncodingUTF8,
					kCFStringEncodingUTF8 == kCFStringEncodingUTF8 ? false : false // just "false"
				);
				if (!cfStr)
					return;

				y -= 2; // TODO: This should not be here

				const void* keys[]   = { kCTFontAttributeName,			kCTForegroundColorAttributeName };
				const void* values[] = { (CTFontRef)activeFont.handle,	activeTextColorRef };
				CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

				CFAttributedStringRef attrStr = CFAttributedStringCreate(kCFAllocatorDefault, cfStr, attrs);
				CTLineRef line = CTLineCreateWithAttributedString(attrStr);

				// Logical top-left position in your coordinate system
				CGFloat topLeftX = (CGFloat)x;
				CGFloat topLeftY = (CGFloat)y;

				CGContextSaveGState(ctx);

				// Optional clip in your normal (0,0 top-left, y-down) coordinates
				CGFloat maxWidth = 0.0f;
				if (clipRect)
				{
					CGFloat clipW = (CGFloat)(clipRect->right  - clipRect->left);
					CGFloat clipH = (CGFloat)(clipRect->bottom - clipRect->top);
					CGRect cgClip = CGRectMake(topLeftX, topLeftY, clipW, clipH);
					CGContextClipToRect(ctx, cgClip);

					maxWidth = clipW;
				}

				// Start with an identity text matrix
				CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);

				// Now make a local transform so Core Text sees y-up, but
				// the top of the text is at (topLeftX, topLeftY) in your coords.
				//
				// 1) Move origin to the *baseline*: (topLeftX, topLeftY + activeFont.height)
				// 2) Flip vertically so Core Text sees y-up.
				CGContextTranslateCTM(ctx, topLeftX, topLeftY + activeFont.height);
				CGContextScaleCTM(ctx, 1.0, -1.0);

				// Baseline at (0,0) in this local text space
				CGContextSetTextPosition(ctx, 0.0, 0.0);

				if (!clipRect)
				{
					CTLineDraw(line, ctx);
				}
				else
				{
					// Tail truncation to clip width
					CFStringRef ellipsisStr = CFSTR("\u2026");
					CFAttributedStringRef ellAttrStr = CFAttributedStringCreate(kCFAllocatorDefault, ellipsisStr, attrs);
					CTLineRef ellLine = CTLineCreateWithAttributedString(ellAttrStr);
					CTLineRef truncLine = CTLineCreateTruncatedLine(line, maxWidth, kCTLineTruncationEnd, ellLine);
					CTLineDraw(truncLine ? truncLine : line, ctx);
					CFRelease(ellLine);
					CFRelease(ellAttrStr);
					if (truncLine)
						CFRelease(truncLine);
				}

				CGContextRestoreGState(ctx);

				CFRelease(line);
				CFRelease(attrStr);
				CFRelease(attrs);
				CFRelease(cfStr);
			}

			virtual COLORREF GetTextColor() override
			{
				return activeTextColor;
			}
			virtual Font& GetFont() override
			{
				return activeFont;
			}
			virtual void FillRect(const RECT& r, BrushHandle b) override
			{
				CGContextSetFillColorWithColor(ctx, (CGColorRef)b);
				CGRect rect = CGRectMake(r.left, r.top, r.right - r.left, r.bottom - r.top);
				CGContextFillRect(ctx, rect);
			}
			virtual void Rectangle(int left, int top, int right, int bottom) override
			{
				CGRect rect = CGRectMake(left, top, right - left, bottom - top);
				CGContextSetLineWidth(ctx, 1.0);
				CGContextStrokeRect(ctx, rect);
			}
			virtual void Line(int fromX, int fromY, int toX, int toY) override
			{
				CGContextSetLineWidth(ctx, 1.0);
				CGContextMoveToPoint(ctx, fromX, fromY);
				CGContextAddLineToPoint(ctx, toX, toY);
				CGContextStrokePath(ctx);
			}
			virtual void Polyline(u32 cacheId, const Vector<POINT>& polyLine) override
			{
				Vector<CGPoint> points;
				points.resize(polyLine.size());
				u32 i = 0;
				for (auto& p : polyLine)
					points[i++] = CGPoint(p.x, p.y);
				CGContextBeginPath(ctx);
				CGContextAddLines(ctx, points.data(), points.size());
				CGContextStrokePath(ctx);
			}
			virtual void PolyPolyline(const POINT* points, const u32* lines, u32 lineCount) override
			{
				Vector<CGPoint> p;
				for (u32 i=0; i!=lineCount; ++i)
				{
					u32 pointCount = lines[i];
					p.resize(pointCount);
					for (u32 j=0; j!=pointCount; ++j, ++points)
						p[j] = CGPoint(points->x, points->y);
					CGContextBeginPath(ctx);
					CGContextAddLines(ctx, p.data(), p.size());
					CGContextStrokePath(ctx);
				}
			}
			virtual SIZE GetTextSize(StringView str) override
			{
				CFStringRef text = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(str.data), static_cast<CFIndex>(str.count), kCFStringEncodingUTF8, false);
				const void* keys[]   = { kCTFontAttributeName };
				const void* values[] = { activeFont.handle };
				CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
				CFAttributedStringRef attr = CFAttributedStringCreate(kCFAllocatorDefault, text, attrs);
				CTLineRef line = CTLineCreateWithAttributedString(attr);

				double ascent, descent, leading;
				double width = CTLineGetTypographicBounds(line, &ascent, &descent, &leading);
				double height = ascent + descent + leading;

				CFRelease(line);
				CFRelease(attr);
				CFRelease(attrs);
				CFRelease(text);
				return { int(width), int(height) };
			}
			virtual void DrawCached(TraceView::BitmapCache& process, RECT rect, int offsetY, int textHeight, Font& processFont, RECT clippingRect, const Function<void(PaintContext& textCacheContext)>& func) override
			{
				if (!process.bitmap || process.bitmapDirty)
				{
					if (!process.bitmap)
					{
						if (owner.m_lastBitmapOffset + processFont.height > BitmapCacheHeight)
						{
							if (owner.m_lastBitmap)
								owner.m_textBitmaps.push_back(owner.m_lastBitmap);

							auto& b = *new Bitmap;
							b.w = 256;
							b.h = BitmapCacheHeight;
							b.bytesPerRow = b.w * 4;
							b.cs = CGColorSpaceCreateDeviceRGB();
							b.pixels = calloc(b.h, b.bytesPerRow);
							CGBitmapInfo info = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
							b.bmpCtx = CGBitmapContextCreate(b.pixels, b.w, b.h, 8, b.bytesPerRow, b.cs, info);

							owner.m_lastBitmapOffset = 0;
							owner.m_lastBitmap = &b;
						}
						process.bitmap = (HBITMAP)owner.m_lastBitmap;
						process.bitmapOffset = owner.m_lastBitmapOffset;
						owner.m_lastBitmapOffset += processFont.height;
					}
					if (lastSelectedBitmap != (Bitmap*)process.bitmap)
						lastSelectedBitmap = (Bitmap*)process.bitmap;

					PaintContextMac textCacheContext{ owner, lastSelectedBitmap->bmpCtx, { 256, BitmapCacheHeight } };
					textCacheContext.SetFont(activeFont);
					func(textCacheContext);

					CGImageRelease(lastSelectedBitmap->img);
					lastSelectedBitmap->img = CGBitmapContextCreateImage(lastSelectedBitmap->bmpCtx);
				}

				if (lastSelectedBitmap != (Bitmap*)process.bitmap)
					lastSelectedBitmap = (Bitmap*)process.bitmap;

				int processWidth = rect.right - rect.left;
				int width = Min(processWidth, 256);
				int bitmapOffsetY = process.bitmapOffset;
				int bltOffsetY = offsetY;
				if (bltOffsetY < 0)
				{
					bitmapOffsetY -= bltOffsetY;
					bltOffsetY = 0;
				}
				int height = Min(textHeight, processFont.height);
				if (bltOffsetY + height > textHeight)
					height = textHeight - bltOffsetY;

				int left = rect.left;
				if (left <= -256 || height <= 0)
					return;

				int bitmapOffsetX = rect.left - left;

				if (left < clippingRect.left)
				{
					int diff = clippingRect.left - left;
					rect.left = clippingRect.left;
					width -= diff;
					bitmapOffsetX += diff;
				}

				CGImageRef img = lastSelectedBitmap->img;
				CGRect destRect = CGRectMake(float(rect.left), float(rect.top + bltOffsetY), float(width), float(height));
				CGRect sourceRect = CGRectMake(float(bitmapOffsetX), float(bitmapOffsetY), float(width), float(height));

				CGContextSaveGState(ctx);
				CGContextClipToRect(ctx, destRect);
				CGFloat sx = destRect.size.width  / sourceRect.size.width;
				CGFloat sy = destRect.size.height / sourceRect.size.height;
				CGContextTranslateCTM(ctx, destRect.origin.x - sourceRect.origin.x * sx, destRect.origin.y - sourceRect.origin.y * sy);
				CGContextScaleCTM(ctx, sx, sy);
				CGRect full = CGRectMake(0, 0, (CGFloat)256, (CGFloat)BitmapCacheHeight); // Draw whole image; clip ensures only desired region shows
				CGContextDrawImage(ctx, full, img);
				CGContextRestoreGState(ctx);
			}

			virtual POINT GetCursorClientPos() override
			{
				return owner.m_mousePos;
			}

			PaintContextMac(VisualizerBackendMac& o, CGContextRef c, SIZE s) : owner(o), ctx(c), clientSize(s)
			{
			}

			VisualizerBackendMac& owner;
			CGContextRef ctx;
			SIZE clientSize;
			Font activeFont;
			COLORREF activeTextColor;
			CGColorRef activeTextColorRef = nullptr;
			Bitmap* lastSelectedBitmap = 0;
		};

		VisualizerBackendMac()
		{
			colorSpaceRef = CGColorSpaceCreateDeviceRGB();
		}

		virtual const tchar* GetName() override
		{
			return "";
		}
		virtual void Init(void* windowHandle) override
		{
		}
		virtual void Reset() override
		{
			for (auto c : colors)
				CFRelease(c);
			colors.clear();
		}
		virtual void Resize(int width, int height) override
		{
		}
		virtual void Paint(const Function<void(PaintContext& context, RECT rect)>& func) override
		{
		}
		virtual PaintContext* CreateContext(int clientWidth, int clientHeight) override
		{
			return new PaintContextMac(*this, 0, {clientWidth, clientHeight});
		}
		virtual void DeleteContext(PaintContext* context) override
		{
			delete (PaintContextMac*)context;
		}
		virtual BrushHandle CreateSolidBrush(COLORREF color) override
		{
				float r = float(GET_RED(color))/255.0f;
				float g = float(GET_GREEN(color))/255.0f;
				float b = float(GET_BLUE(color))/255.0f;
				CGFloat comps[4] = { r, g, b, 1.0 }; // black
				CGColorRef ref = CGColorCreate(colorSpaceRef, comps);
				colors.push_back(ref);
				return ref;
		}
		virtual PenHandle CreatePen(COLORREF color) override
		{
			return CreateSolidBrush(color);
		}
		virtual FontHandle CreateFont(const tchar* font, int height, bool createUnderline) override
		{
			const CGFloat fontSize = height;
			CFStringRef fontStr = CFStringCreateWithCString(kCFAllocatorDefault, font, kCFStringEncodingUTF8);
			auto res = (FontHandle)CTFontCreateWithName(fontStr, fontSize-4, nullptr);
			UBA_ASSERT(res);
			CFRelease(fontStr);
			return res;
		}
		virtual void DeleteFont(FontHandle font) override
		{
			CFRelease((CTFontRef)font);
		}

		CGColorSpaceRef colorSpaceRef;
		List<CGColorRef> colors;

		Bitmap* m_lastBitmap = 0;
		int m_lastBitmapOffset = BitmapCacheHeight;
		Vector<Bitmap*> m_textBitmaps;

		POINT m_mousePos;
	};

	class VisualizerMac : public Visualizer
	{
	public:
		VisualizerMac(VisualizerConfig& config, Logger& logger, VisualizerBackend& backend) : Visualizer(config, logger, backend)
		{
			if (false)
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
			}
			//m_config.boxHeight = 20;

			UpdateDefaultFont();
			UpdateProcessFont();
			m_popupFont.handle = m_backend.CreateFont(TC("Menlo"), 16, false);
			m_popupFont.height = 14;

			m_listenThread.Start([this]() { ThreadListen(); return 0; });
		}
		virtual void PaintEmptyScreen(PaintContext& context) override
		{
			//[[NSColor blackColor] setFill];
			//NSRect rect = NSMakeRect(50, 50, 200, 100);
			//NSRectFill(rect);
		}
		virtual void FinishIncompatible() override
		{
		}
		bool UpdateSelection() override
		{
			return Visualizer::UpdateSelection(((VisualizerBackendMac&)m_backend).m_mousePos);
		}

		void Paint(SIZE size)
		{
			auto& backend = (VisualizerBackendMac&)m_backend;

			if (backend.colors.empty())
				InitBrushes();

			m_clientWidth = size.cx;
			m_clientHeight = size.cy;

			auto ctx = [[NSGraphicsContext currentContext] CGContext];
			uba::VisualizerBackendMac::PaintContextMac context(backend, ctx, size);
			RECT r { 0, 0, size.cx, size.cy };

			context.FillRect(r, m_backgroundBrush);
			PaintAll(context, r);
		}

		void Update()
		{
			//if (!m_started && m_hasTrace)
			{
				SCOPED_FUTEX(m_newTraceLock, lock);
				if (!m_newTraceName.Equals(m_newTrace))
				{
					m_newTraceName.Clear().Append(m_newTrace);
					m_usingNamed = true;
					//m_hasTrace = true;
					//m_started = true;
					NewTrace(0, false);
				}
			}

			UpdateTrace();
		}

		void MouseMove(CGFloat x, CGFloat y)
		{
			((VisualizerBackendMac&)m_backend).m_mousePos =  { (int)x, (int)y };
			if (UpdateSelection() || m_config.showCursorLine)
				;//Redraw(false);
		}

		void MouseDown(CGFloat x, CGFloat y)
		{
			((VisualizerBackendMac&)m_backend).m_mousePos =  { (int)x, (int)y };

			if (m_buttonSelected != ~0u)
			{
				bool* values = &m_config.showProgress;
				values[m_buttonSelected] = !values[m_buttonSelected];

				PaintContext* context = m_backend.CreateContext(m_clientWidth, m_clientHeight);
				HitTestResult res;
				HitTest(res, *context, { -1, -1 });
				m_backend.DeleteContext(context);
				UpdateScrollbars(true);
				Redraw(false);
			}
		}

		bool ThreadListen()
		{
			const tchar* channelName = TC("Default");

			TraceChannel channel(m_logger);
			if (!channel.Init(channelName))
			{
				m_logger.Error(TC("TODO"));
				return false;
			}

			m_listenTimeout.Create(EventResetType_Auto);
			
			StringBuffer<256> traceName;
			while (true)
			{
				traceName.Clear();
				if (!channel.Read(traceName))
				{
					m_logger.Error(TC("TODO2"));
					return false;
				}
				if (traceName.count)
				{
					if (!traceName.Equals(m_newTrace))
					{
						SCOPED_FUTEX(m_newTraceLock, lock);
						m_newTrace = traceName.ToString();
					}
				}
				else
				{
					SCOPED_FUTEX(m_newTraceLock, lock);
					m_newTrace.clear();
				}
				Sleep(500);
			}
			return true;
		}

		Event m_listenTimeout;
		Thread m_listenThread;
		Futex m_newTraceLock;
		TString m_newTrace;
	};
}

@interface MyCanvasView : NSView
{
	NSTimeInterval _time;
    NSTrackingArea* _tracking;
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
		config.DarkMode = true;
		auto logger = new uba::LoggerWithWriter(uba::g_consoleLogWriter);
		auto backend = new uba::VisualizerBackendMac;

		_visualizer = new uba::VisualizerMac(config, *logger, *backend);

		[NSTimer scheduledTimerWithTimeInterval:(1.0/60.0) target:self selector:@selector(tick:) userInfo:nil repeats:YES];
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
	uba::SIZE size = { (int)bounds.size.width, (int)bounds.size.height };
	_visualizer->Paint(size);
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];

    if (_tracking)
	{
        [self removeTrackingArea:_tracking];
        _tracking = nil;
    }

    NSTrackingAreaOptions opts = NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect;

    _tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect options:opts owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}

- (BOOL)acceptsFirstResponder { return YES; }

- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    [self.window setAcceptsMouseMovedEvents:YES];
}

- (void)mouseMoved:(NSEvent*)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	_visualizer->MouseMove(p.x, p.y);
}

- (void)mouseDown:(NSEvent*)event
{
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	_visualizer->MouseDown(p.x, p.y);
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
