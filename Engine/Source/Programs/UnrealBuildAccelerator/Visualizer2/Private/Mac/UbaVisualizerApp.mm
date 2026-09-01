// Copyright Epic Games, Inc. All Rights Reserved.

#import <Cocoa/Cocoa.h>

#include "UbaFile.h"
#include "UbaVisualizer.h"

namespace uba { class VisualizerMac; }

@interface VisualizerCanvasView : NSView
{
    NSTrackingArea* _tracking;
	NSTimer* _tickTimer;
	NSTimer* _panelTimer;
	uba::VisualizerMac* _visualizer;
	bool _mouseInside;
}
- (void)startTimer;
- (void)stopTimer;
- (void)tick:(NSTimer *)timer;
- (void)setPanelAnimationInterval:(double)interval;
- (void)panelTick:(NSTimer*)timer;
@end

enum
{
	Popup_CopySessionInfo = 3,
	Popup_CopyProcessInfo,
	Popup_CopyProcessLog,
	Popup_CopyProcessBreadcrumbs,
	Popup_CopyWorkInfo,
	Popup_Replay,
	Popup_Pause,
	Popup_Play,
	Popup_JumpToEnd,

	#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) Popup_##name,
	UBA_VISUALIZER_FLAGS2
	#undef UBA_VISUALIZER_FLAG

	Popup_IncreaseFontSize,
	Popup_DecreaseFontSize,

	Popup_SaveAs,
	Popup_SaveSettings,
	Popup_OpenSettings,
	Popup_Quit,
	Popup_LayerFirst = 1000,
	Popup_LayerLast = Popup_LayerFirst + uba::Visualizer::VisualizerFlag_Count - 1,
	Popup_ActiveWorkView,
	Popup_ExpandAll,
	Popup_CollapseAll,
	Popup_GraphCompact,
	Popup_GraphMedium,
	Popup_GraphLarge,
	Popup_GraphTall,
	Popup_TooltipOpen = 2000,
	Popup_TooltipCopyPath,
	Popup_TooltipCopySelection,
	Popup_TooltipCopyAll,
	Popup_TooltipSelectAll,
	Popup_Help,
	Popup_AnimatePanel,
};

namespace uba
{
	struct MessageBoxLogWriter : public LogWriter
	{
		NSWindow* _window;

		MessageBoxLogWriter(NSWindow* window) : _window(window) {}

		virtual void BeginScope() override
		{
		}

		virtual void EndScope() override
		{
		}

		virtual void Log(LogEntryType type, const tchar* str, u32 strLen, const tchar* prefix = nullptr, u32 prefixLen = 0) override
		{
			if (type > LogEntryType_Warning)
			{
				#if UBA_DEBUG
				StringBuffer<> buf;
				buf.Append(str, strLen).Append(TCV("\r\n"));
				//OutputDebugStringW(buf.data);
				#endif
				return;
			}
			NSString* text = [[NSString alloc] initWithBytes:str length:strLen encoding:NSUTF8StringEncoding];
			if (!text)
				text = @"Boo";

			auto createAlert = [&]()
			{
				NSAlert* alert = [[NSAlert alloc] init];
				alert.messageText = @"UbaVisualizer2";
				alert.informativeText = text;
				[alert addButtonWithTitle:@"OK"];
				alert.alertStyle = NSAlertStyleInformational;
				return alert;
			};

			if ([NSThread isMainThread])
			{
				[NSApp activateIgnoringOtherApps:YES];
				[createAlert() runModal];
			}
			else
			{
				dispatch_sync(dispatch_get_main_queue(), ^{
					[createAlert() beginSheetModalForWindow:_window completionHandler:nil];
				});
			}

			if (type == LogEntryType_Error)
				_Exit(-1);

			/*
			HWND hwnd = NULL;
			if (m_visualizer)
			{
				hwnd = m_visualizer->GetHwnd();
				m_visualizer->Lock(true);
			}

			UINT flags = type == LogEntryType_Error ? MB_ICONERROR : MB_ICONWARNING;
			if (!hwnd)
				flags |= MB_TOPMOST;
			MessageBox(hwnd, str, TC("UbaVisualizer2"), flags);
			if (type == LogEntryType_Error)
				ExitProcess(~0u);
			if (m_visualizer)
				m_visualizer->Lock(false);
			*/
		}
	};

	class VisualizerBackendMac final : public VisualizerBackend
	{
	public:
		static constexpr int BitmapCacheHeight = 16*1024;

		struct Bitmap
		{
			CGContextRef ctx;
			CGImageRef img;
			void* pixels;
		};

		struct PaintContextMac final : PaintContext
		{
			virtual void PushClip(const RECT& r) override
			{
				if (!ctx) return;
				CGContextSaveGState(ctx);
				CGContextClipToRect(ctx, CGRectMake(r.left, r.top, r.right - r.left, r.bottom - r.top));
			}
			virtual void PopClip() override { if (ctx) CGContextRestoreGState(ctx); }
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
			virtual void Text(int x, int y, StringView str, const RECT* clipRect) override { TextF(float(x), float(y), str, clipRect); }
			virtual void TextF(float x, float y, StringView str, const RECT* clipRect) override
			{
				if (!ctx || !str.count || !activeFont.handle) return;
				CFStringRef text = CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(str.data), str.count, kCFStringEncodingUTF8, false);
				if (!text) return;
				const void* keys[] = {kCTFontAttributeName, kCTForegroundColorAttributeName};
				const void* values[] = {activeFont.handle, activeTextColorRef};
				CFDictionaryRef attrs = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
				CFAttributedStringRef attributed = CFAttributedStringCreate(kCFAllocatorDefault, text, attrs);
				CTLineRef line = CTLineCreateWithAttributedString(attributed);
				CGContextSaveGState(ctx);
				// Clip in absolute canvas coordinates, not relative to the text origin.
				// Keep the original glyphs: ellipsizing would disagree with selection offsets.
				if (clipRect) CGContextClipToRect(ctx, CGRectMake(clipRect->left, clipRect->top, Max(0, int(clipRect->right - clipRect->left)), Max(0, int(clipRect->bottom - clipRect->top))));
				CGContextSetAlpha(ctx, textOpacity);
				CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
				CGFloat ascent = CTFontGetAscent((CTFontRef)activeFont.handle), descent = CTFontGetDescent((CTFontRef)activeFont.handle);
				CGFloat baseline = y + (activeFont.height - ascent - descent) * .5 + ascent;
				CGContextTranslateCTM(ctx, x, baseline);
				CGContextScaleCTM(ctx, 1.0, -1.0);
				CGContextSetTextPosition(ctx, 0, 0);
				CTLineDraw(line, ctx);
				CGContextRestoreGState(ctx);
				CFRelease(line); CFRelease(attributed); CFRelease(attrs); CFRelease(text);
			}
			virtual void TextInBar(int x, const RECT& bar, StringView str, const RECT* clip = nullptr) override
			{
				TextInBarF(float(x), float(bar.left), float(bar.top), float(bar.right), float(bar.bottom), str, clip);
			}
			virtual void TextInBarF(float x, float left, float top, float right, float bottom, StringView str, const RECT* clip) override
			{
				if (!ctx || bottom <= top || right <= left) return;
				CGContextSaveGState(ctx);
				CGContextClipToRect(ctx, CGRectMake(left, top, right - left, bottom - top));
				TextF(x, top + (bottom - top - activeFont.height) * .5f, str, clip);
				CGContextRestoreGState(ctx);
			}
			void SetTextOpacity(float opacity) override { textOpacity = Max(0.0f, Min(1.0f, opacity)); }
			void SetSmoothGeometry(bool smooth) override { if (ctx) CGContextSetShouldAntialias(ctx, smooth); }
			void FillRectF(float left, float top, float right, float bottom, BrushHandle brush, float opacity = 1.0f) override
			{
				if (!ctx || right <= left || bottom <= top || opacity <= 0) return;
				CGContextSaveGState(ctx); CGContextSetAlpha(ctx, opacity);
				CGContextSetFillColorWithColor(ctx, (CGColorRef)brush);
				CGContextFillRect(ctx, CGRectMake(left, top, right - left, bottom - top));
				CGContextRestoreGState(ctx);
			}
			void LineF(float x1, float y1, float x2, float y2) override
			{
				CGContextSetLineWidth(ctx, 1.0); CGContextMoveToPoint(ctx, x1, y1);
				CGContextAddLineToPoint(ctx, x2, y2); CGContextStrokePath(ctx);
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
				if (!text || !activeFont.handle) { if (text) CFRelease(text); return {}; }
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
				return { int(ceil(width)), int(ceil(height)) };
			}
			virtual void DrawCached(TraceView::BitmapCache& process, RECT rect, Font& processFont, RECT clippingRect, const Function<void(PaintContext& textCacheContext)>& func) override
			{
				const int textHeight = rect.bottom - rect.top;
				if (!process.bitmap || process.bitmapDirty)
				{
					if (!process.bitmap)
					{
						if (owner.m_lastBitmapOffset + textHeight > BitmapCacheHeight)
						{
							if (owner.m_lastBitmap)
								owner.m_textBitmaps.push_back(owner.m_lastBitmap);

							CGFloat scale = NSScreen.mainScreen.backingScaleFactor;
							if (scale <= 0)
								scale = 1.0;

							auto& b = *new Bitmap;
							size_t w = 256;
							size_t h = BitmapCacheHeight;

							w = (size_t)lround((double)w * (double)scale);
							h = (size_t)lround((double)h * (double)scale);

							size_t bytesPerRow = w * 4;
							b.pixels = calloc(h, bytesPerRow);
							CGBitmapInfo info = kCGBitmapByteOrder32Little | kCGImageAlphaPremultipliedFirst;
							b.ctx = CGBitmapContextCreate(b.pixels, w, h, 8, bytesPerRow, owner.colorSpaceRef, info);
							CGContextScaleCTM(b.ctx, scale, scale);
							owner.m_lastBitmapOffset = 0;
							owner.m_textBitmaps.push_back(&b);
							owner.m_lastBitmap = &b;
						}
						process.bitmap = owner.m_lastBitmap;
						process.bitmapOffset = owner.m_lastBitmapOffset;
						owner.m_lastBitmapOffset += textHeight;
					}
					if (lastSelectedBitmap != (Bitmap*)process.bitmap)
						lastSelectedBitmap = (Bitmap*)process.bitmap;

					PaintContextMac textCacheContext{ owner, lastSelectedBitmap->ctx, { 256, BitmapCacheHeight } };
					textCacheContext.SetFont(activeFont);
					func(textCacheContext);

					if (lastSelectedBitmap->img)
						CGImageRelease(lastSelectedBitmap->img);
					lastSelectedBitmap->img = nullptr;
				}

				if (lastSelectedBitmap != (Bitmap*)process.bitmap)
					lastSelectedBitmap = (Bitmap*)process.bitmap;

				int processWidth = rect.right - rect.left;
				int width = Min(processWidth, 256);
				int bitmapOffsetY = process.bitmapOffset;// - processFont.height/4; // TODO: Revisit this.. something is going wrong with the bitmap offset
				int bltOffsetY = 0;
				if (bltOffsetY < 0)
				{
					bitmapOffsetY -= bltOffsetY;
					bltOffsetY = 0;
				}
				int height = textHeight;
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

				BlitInfo info
				{
					*lastSelectedBitmap,
					CGRectMake(float(rect.left), float(rect.top + bltOffsetY), float(width), float(height)), // dest
					CGRectMake(float(bitmapOffsetX), float(bitmapOffsetY), float(width), float(height)), // src
				};

				if (info.b.img)
					Blit(info);
				else
					m_deferredBlits.emplace_back(info);
			}

			struct BlitInfo
			{
				Bitmap& b;
				CGRect dest;
				CGRect source;
			};

			void Blit(BlitInfo& info)
			{
				CGImageRef img = info.b.img;
				CGContextSaveGState(ctx);
				CGContextClipToRect(ctx, info.dest);
				CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);

				CGFloat sx = info.dest.size.width  / info.source.size.width;
				CGFloat sy = info.dest.size.height / info.source.size.height;

				// pixel-snap translation
				CGFloat scale = NSScreen.mainScreen.backingScaleFactor;
				CGFloat tx = info.dest.origin.x - info.source.origin.x * sx;
				CGFloat ty = info.dest.origin.y - info.source.origin.y * sy;
				tx = round(tx * scale) / scale;
				ty = round(ty * scale) / scale;

				CGContextTranslateCTM(ctx, tx, ty);
				CGContextScaleCTM(ctx, sx, sy);
				CGRect full = CGRectMake(0, 0, (CGFloat)256, (CGFloat)BitmapCacheHeight); // Draw whole image; clip ensures only desired region shows
				CGContextDrawImage(ctx, full, img);
				CGContextRestoreGState(ctx);
			}

			Vector<BlitInfo> m_deferredBlits;

			virtual void EndCached() override
			{
				for (auto& blit : m_deferredBlits)
				{
					if (!blit.b.img)
						blit.b.img = CGBitmapContextCreateImage(blit.b.ctx);
					Blit(blit);
				}
				m_deferredBlits.clear();
			}

			virtual POINT GetCursorClientPos() override
			{
				return owner.m_mousePos;
			}

			PaintContextMac(VisualizerBackendMac& o, CGContextRef c, SIZE s) : owner(o), ctx(c), clientSize(s)
			{
			}
			~PaintContextMac() { if (activeTextColorRef) CFRelease(activeTextColorRef); }

			VisualizerBackendMac& owner;
			CGContextRef ctx;
			SIZE clientSize;
			Font activeFont;
			COLORREF activeTextColor;
			CGColorRef activeTextColorRef = nullptr;
			float textOpacity = 1.0f;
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

			for (auto b : m_textBitmaps)
			{
				CFRelease(b->ctx);
				if (b->img) CFRelease(b->img);
				free(b->pixels);
				delete b;
			}
			m_textBitmaps.clear();
			m_lastBitmap = 0;
			m_lastBitmapOffset = BitmapCacheHeight;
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
			if (TCV("Segoe UI").Equals(font)) font = "HelveticaNeue"; // Configs can be shared with Windows.
			const CGFloat fontSize = Max(1, height - 4);
			CFStringRef fontStr = CFStringCreateWithCString(kCFAllocatorDefault, font, kCFStringEncodingUTF8);
			auto res = (FontHandle)CTFontCreateWithName(fontStr, fontSize, nullptr);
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

		POINT m_mousePos = {};
	};

	class VisualizerMac : public Visualizer
	{
	public:
		VisualizerMac(VisualizerConfig& config, Logger& logger, VisualizerBackend& backend, VisualizerCanvasView* view) : Visualizer(config, logger, backend)
		{
			m_view = view;
			m_clientWidth = int(view.bounds.size.width); m_clientHeight = int(view.bounds.size.height);
			m_panelAnimationsAllowed = true;
		}

		void Init()
		{
			//m_config.boxHeight = 20;

			UpdateDefaultFont();
			UpdateProcessFont();
			m_popupFont.handle = m_backend.CreateFont(TC("Menlo"), 16, false);
			m_popupFont.height = 14;

			NSArray<NSString *> *args = [[NSProcessInfo processInfo] arguments];
			if (args.count > 1)
			{
				auto filePath = [args[1] UTF8String];
				char fixedPath[512];
				GetFullPathNameW(filePath, 512, fixedPath, nullptr);

				m_fileName.Append(fixedPath);
				NewTrace(0, false);
			}
			else
			{
				m_listenDone = false;
				m_listenThread.Start([this]() { ThreadListen(); return 0; });
			}
		}
		virtual void PaintEmptyScreen(PaintContext& context) override
		{
			//[[NSColor blackColor] setFill];
			//NSRect rect = NSMakeRect(50, 50, 200, 100);
			//NSRectFill(rect);
		}
		virtual void Redraw(bool now) override
		{
			[m_view setNeedsDisplay:YES];
		}
		virtual void StopUpdate() override
		{
			[m_view stopTimer];
		}
		void SchedulePanelAnimation(bool animate) override
		{
			bool visible = m_view.window && !m_view.window.miniaturized && !NSApp.hidden;
			double interval = visible && m_config.AnimateActiveWork && (animate || WantsPanelMotion()) ? (m_panelRows.size() > 256 ? 1.0 / 30.0 : 1.0 / 60.0) : 0;
			[m_view setPanelAnimationInterval:interval];
		}
		void GetFontMetrics(int& outFh, int& outOffset, int height) override
		{
			outFh = height;
			outOffset = 3 - height/4;
			if (height <= 13)
				++outFh;
			if (height <= 11)
				++outFh;
			if (height <= 9)
				++outFh;
			if (height <= 8)
				++outFh;
			if (height <= 6)
				++outFh;
		}
		virtual void FinishIncompatible() override
		{
		}
		virtual void PostNewTitle(const StringView& title)
		{
			if (NSString* nsTitle = [[NSString alloc] initWithBytes:title.data length:title.count encoding:NSUTF8StringEncoding])
				dispatch_async(dispatch_get_main_queue(), ^{ [m_view.window setTitle:nsTitle]; });
		}
		bool UpdateSelection() override
		{
			return Visualizer::UpdateSelection(((VisualizerBackendMac&)m_backend).m_mousePos);
		}
		void CopyTextToClipboard(const TString& str)
		{
			NSString* text = [[NSString alloc] initWithBytes:str.data() length:str.size() encoding:NSUTF8StringEncoding];
			if (!text)
				return;
			NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
			[pasteboard clearContents];
			[pasteboard setString:text forType:NSPasteboardTypeString];
		}

		void MenuClicked(int id)
		{
			if (id >= Popup_TooltipOpen && id <= Popup_TooltipSelectAll)
			{
				if (id == Popup_TooltipOpen) m_tooltipActionStatus = OpenSourceFile(m_tooltipMenuSource) ? TC("") : TC("Could not open here. Right-click the link to copy its path.");
				if (id == Popup_TooltipCopyPath) CopyTextToClipboard(m_tooltipMenuSource.path);
				if (id == Popup_TooltipCopySelection) CopyTextToClipboard(GetTooltipCopyText());
				if (id == Popup_TooltipCopyAll) CopyTextToClipboard(GetTooltipCopyText(true));
				if (id == Popup_TooltipSelectAll) SelectAllTooltipText();
				Redraw(false); return;
			}
			if (id >= Popup_GraphCompact && id <= Popup_GraphTall)
			{
				SetGraphHeight(int(GraphHeightPresets[id - Popup_GraphCompact]));
				m_settingsDirty = true;
				return;
			}
			if (id >= Popup_LayerFirst && id <= Popup_LayerLast)
			{
				bool* flags = &m_config.showProgress;
				flags[id - Popup_LayerFirst] = !flags[id - Popup_LayerFirst];
				RecalculateLayout();
				Redraw(false);
				return;
			}
			switch (id)
			{
			case Popup_ExpandAll: SetAllSessionsCollapsed(false); break;
			case Popup_CollapseAll: SetAllSessionsCollapsed(true); break;
			case Popup_ActiveWorkView:
				SetActiveWorkView(!IsActiveWorkView());
				break;
			case Popup_Help: ShowHelp(); return;
			case Popup_AnimatePanel:
				m_config.AnimateActiveWork = !m_config.AnimateActiveWork;
				SyncActiveWorkView(GetTime(), false); Redraw(false); break;
			case Popup_Replay:
				if (NewTrace(1, false)) { [m_view startTimer]; Redraw(false); }
				return;
			case Popup_Pause: SetPlaybackPaused(true); Redraw(false); return;
			case Popup_Play: SetPlaybackPaused(false); [m_view startTimer]; Redraw(false); return;
			case Popup_JumpToEnd:
				if (NewTrace(0, false)) { [m_view startTimer]; Redraw(false); }
				return;
			case Popup_CompactView:
				if (IsActiveWorkView()) { SetActiveWorkView(false); m_config.CompactView = true; }
				else m_config.CompactView = !m_config.CompactView;
				UpdateProcessFont();
				RecalculateLayout();
				Redraw(false);
				break;
			case Popup_AutoCollapseDisconnected:
				m_config.AutoCollapseDisconnected = !m_config.AutoCollapseDisconnected;
				RecalculateLayout();
				Redraw(false);
				break;
			case Popup_CollapseNewHelpers:
				SetCollapseNewHelpers(!m_config.CollapseNewHelpers);
				break;
			case Popup_AutoShowFirstError:
				m_config.AutoShowFirstError = !m_config.AutoShowFirstError;
				m_settingsDirty = true;
				break;
			case Popup_CopySessionInfo:
				CopyTextToClipboard(GetSelectedSessionInfo());
				break;
			case Popup_CopyProcessInfo:
				CopyTextToClipboard(GetSelectedProcessInfo());
				break;
			case Popup_CopyProcessLog:
				CopyTextToClipboard(GetSelectedProcessLog());
				break;
			case Popup_CopyProcessBreadcrumbs:
				CopyTextToClipboard(GetSelectedProcessBreadcrumbs());
				break;
			case Popup_CopyWorkInfo:
				CopyTextToClipboard(GetSelectedWorkInfo());
				break;
			case Popup_ShowProcessText:
				m_config.ShowProcessText = !m_config.ShowProcessText;
				Redraw(true);
				break;
			case Popup_ShowReadWriteColors:
				m_config.ShowReadWriteColors = !m_config.ShowReadWriteColors;
				DirtyBitmaps(false);
				Redraw(true);
				break;
			case Popup_ScaleHorizontalWithScrollWheel:
				m_config.ScaleHorizontalWithScrollWheel = !m_config.ScaleHorizontalWithScrollWheel;
				break;
			case Popup_ShowAllTraces:
				m_config.ShowAllTraces = !m_config.ShowAllTraces;
				break;
			case Popup_SortActiveRemoteSessions:
				m_config.SortActiveRemoteSessions = !m_config.SortActiveRemoteSessions;
				Redraw(true);
				break;
			case Popup_AutoScaleHorizontal:
				m_config.AutoScaleHorizontal = !m_config.AutoScaleHorizontal;
				if (m_config.AutoScaleHorizontal) { m_autoScroll = true; UpdateAutoscroll(); RecalculateLayout(); }
				UpdateScrollbars(true);
				Redraw(true);
				break;
			case Popup_LockTimelineToBottom:
				m_config.LockTimelineToBottom = !m_config.LockTimelineToBottom;
				Redraw(true);
				break;
			case Popup_DarkMode:
			{
				m_config.DarkMode = !m_config.DarkMode;
				UpdateDefaultFont();
				UpdateProcessFont();
				DirtyBitmaps(true);
				//UpdateTheme();
				Redraw(true);
				break;
			}
			case Popup_AutoSaveSettings:
				m_config.AutoSaveSettings = !m_config.AutoSaveSettings;
				break;

			}
		}

		void Paint(CGContextRef ctx, SIZE size)
		{
			auto& backend = (VisualizerBackendMac&)m_backend;

			if (backend.colors.empty())
				InitBrushes();

			m_clientWidth = size.cx;
			m_clientHeight = size.cy;

			uba::VisualizerBackendMac::PaintContextMac context(backend, ctx, size);
			RECT r { 0, 0, size.cx, size.cy };

			context.FillRect(r, m_backgroundBrush);
			PaintAll(context, r);
		}

		void PostNewTrace(const TString& newTrace)
		{
			m_newTraceName.Clear().Append(newTrace);
			m_usingNamed = true;
			if (!NewTrace(0, false))
			{
				// Attach failed - forget the name so the listen loop re-detects and retries on a later
				// poll instead of assuming we're attached (which would wedge with nothing rendering).
				m_newTraceName.Clear();
				m_usingNamed = false;
				return;
			}
			[m_view startTimer];
		}

		bool Update()
		{
			return UpdateTrace();
		}

		void MouseMove(CGFloat x, CGFloat y)
		{
			((VisualizerBackendMac&)m_backend).m_mousePos =  { (int)x, (int)y };
			if (m_panning)
			{
				PanView(float(x - m_panPoint.x), float(y - m_panPoint.y));
				m_panPoint = {int(x), int(y)}; return;
			}
			if (UpdateTooltipInteraction({int(x), int(y)}) || UpdateSelection() || m_config.showCursorLine)
				Redraw(false);
			if (m_selectionPinned && m_tooltipTextReport)
			{
				if (GetTooltipSourceLink({int(x), int(y)})) [[NSCursor pointingHandCursor] set];
				else if (x >= m_tooltipBounds.left && x < m_tooltipBounds.right && y >= m_tooltipBounds.top && y < m_tooltipBounds.bottom) [[NSCursor IBeamCursor] set];
				else [[NSCursor arrowCursor] set];
			}
			else if (m_buttonSelected != ~0u || m_sessionCollapseSelected || m_sessionInfoSelected || m_errorsSelected || !m_hyperLinkSelected.empty()) [[NSCursor pointingHandCursor] set];
			else [[NSCursor arrowCursor] set];
		}

		void MouseDown(CGFloat x, CGFloat y, bool extend = false)
		{
			((VisualizerBackendMac&)m_backend).m_mousePos =  { (int)x, (int)y };
			if (m_selectionPinned)
			{
				[m_view displayIfNeeded]; // Refresh text hit rectangles after scroll/resize.
				if (BeginTooltipSelection({int(x), int(y)}, extend)) return;
				if (HandlePinnedTooltipClick({int(x), int(y)})) return;
				m_selectionPinned = false; m_tooltipScroll = 0; UnselectAndRedraw(); return;
			}
			UpdateSelection();
			if (m_buttonSelected == Button_Help) { ShowHelp(); return; }
			if (m_errorsSelected || m_processSelected || m_workSelected || m_sessionInfoSelected || m_statsSelected || m_activeProcessGraphSelected)
			{
				m_tooltipAnchor = {int(x), int(y)}; m_selectionPinned = true; Redraw(false); return;
			}

			if (m_sessionCollapseSelected && m_sessionSelectedIndex != ~0u)
			{
				ToggleSession(m_sessionSelectedIndex);
				return;
			}
			if (m_buttonSelected < VisualizerFlag_Count)
			{
				bool* values = &m_config.showProgress;
				values[m_buttonSelected] = !values[m_buttonSelected];
				SaveSettings();

				PaintContext* context = m_backend.CreateContext(m_clientWidth, m_clientHeight);
				HitTestResult res;
				HitTest(res, *context, { -1, -1 });
				m_backend.DeleteContext(context);
				UpdateScrollbars(true);
				Redraw(false);
			}
			else if (!m_hyperLinkSelected.empty())
			{
				NSString* s = [NSString stringWithUTF8String:m_hyperLinkSelected.c_str()];
				if (NSURL* url = [NSURL URLWithString:s])
					[[NSWorkspace sharedWorkspace] openURL:url];
			}
			else if (m_timelineSelected != 0 && !m_client)
			{
				if (Seek(MsToTime(u64(Max(0.0f, m_timelineSelected) * 1000.0f))))
				{
					RecalculateLayout(); UpdateAutoscroll(); [m_view startTimer]; Redraw(false);
				}
			}
			else if (m_traceButtonSelected < m_traceButtons.size())
			{
				TString trace = m_traceButtons[m_traceButtonSelected].trace;
				PostNewTrace(trace);
			}
			else if (m_buttonSelected == ~0u) { m_panning = true; m_panPoint = {int(x), int(y)}; }
		}


		bool ThreadListen()
		{
			const tchar* channelName = TC("Default");

			TraceChannel channel(m_logger);
			if (!channel.Init(channelName))
			{
				m_logger.Error(TC("Failed to init trace channel '%s'"), channelName);
				return false;
			}

			m_listenChannel.Clear().Append(channelName);

			// Register as an active listener so the build side knows a visualizer is up on this channel.
			channel.StartListening();

			StringBuffer<> title;
			PostNewTitle(GetTitlePrefix(title).Appendf("Listening for new sessions on channel '%s'", channelName));

			m_listenTimeout.Create(EventResetType_Auto);

			while (!m_listenDone)
			{
				Vector<TString> traces;
				if (!channel.ReadAll(traces))
				{
					m_logger.Error(TC("Failed to read trace channel '%s'"), channelName);
					return false;
				}

				// Decide (off the main thread) whether we need to switch trace. The channel can
				// report the same live trace across many polls, so we must NOT tear down the
				// current view just because a poll returned no change - only switch when the
				// trace we are showing is no longer live on the channel.
				TString nextTrace;
				bool needSwitch = false;
				{
					SCOPED_FUTEX(m_activeTracesLock, lock);
					m_activeTraces = std::move(traces);

					bool currentAlive = false;
					for (auto& trace : m_activeTraces)
						if (m_newTraceName.Equals(trace.c_str()))
						{
							currentAlive = true;
							break;
						}

					// Stay on the current trace while its session is alive. When it finishes
					// (removes itself from the channel) attach to the newest active one; if
					// none is active the finished view stays up for post-mortem.
					if (!currentAlive && !m_holdTraceForReplay)
					{
						m_newTraceName.Clear(); // Forget the dead trace so the same name reappearing later counts as new

						StringBuffer<128> filter;
						if (!m_config.ShowAllTraces)
						{
							OwnerInfo ownerInfo = GetOwnerInfo();
							if (ownerInfo.pid)
								filter.Appendf(TC("_%s%u"), ownerInfo.id, ownerInfo.pid);
						}

						for (auto& trace : m_activeTraces)
							if (StringView(trace.c_str(), u32(trace.size())).EndsWith(filter.data))
							{
								nextTrace = trace;
								needSwitch = true;
								break;
							}
					}
				}

				if (needSwitch && !m_holdTraceForReplay)
					dispatch_sync(dispatch_get_main_queue(), ^{ if (!m_holdTraceForReplay) PostNewTrace(nextTrace); });

				Sleep(500);
			}
			return true;
		}

		bool OpenSourceFile(const SourceLocation& source) override
		{
			if (!IsSourceFilePath(source.path)) return false;
			NSString* path = [NSString stringWithUTF8String:source.path.c_str()];
			if (![[NSFileManager defaultManager] fileExistsAtPath:path]) return false;
			return [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:path]];
		}

		void SaveSettings()
		{
			m_config.Save(m_logger);
			m_settingsDirty = false;
		}

		VisualizerCanvasView* m_view;
		Event m_listenTimeout;
		Atomic<bool> m_listenDone;
		Thread m_listenThread;
		bool m_settingsDirty = false;
		bool m_panning = false;
		POINT m_panPoint = {};
		SourceLocation m_tooltipMenuSource;
	};
}

uba::VisualizerMac* g_visualizerMac = nullptr;


@implementation VisualizerCanvasView


- (instancetype)initWithFrame:(NSRect)frame {
	self = [super initWithFrame:frame];
	if (self)
	{
		using namespace uba;
		char fixedPath[512];
		GetFullPathNameW("~/.epic/UbaVisualizer2Config.toml", 512, fixedPath, nullptr);
		VisualizerConfig config(fixedPath);
		config.boxHeight = 14;
		config.horizontalScaleValue = 1.0f;
		config.DarkMode = true;
		config.AutoScaleHorizontal = false;
		auto writer = new MessageBoxLogWriter(self.window);

		SetCustomAssertHandler([](const tchar* text, u32 textLen, void* userData)
		{
			((MessageBoxLogWriter*)userData)->Log(LogEntryType_Error, text, textLen);
		}, writer);

		auto logger = new LoggerWithWriter(*writer);
		auto backend = new VisualizerBackendMac;

		config.Load(*logger);

		_visualizer = new VisualizerMac(config, *logger, *backend, self);
		g_visualizerMac = _visualizer;
	}
	return self;
}

- (void)startTimer {
	if (_visualizer->m_traceView.finished) return;
	if (_tickTimer) return;
	_tickTimer = [NSTimer scheduledTimerWithTimeInterval:(1.0/60.0) target:self selector:@selector(tick:) userInfo:nil repeats:YES];
}

- (void)stopTimer {
	if (!_tickTimer) return;
	[_tickTimer invalidate];
	_tickTimer = nil;
}

- (void)tick:(NSTimer *)timer {
	if (_visualizer->Update())
		[self setNeedsDisplay:YES];
}

- (BOOL)isFlipped { return YES; } // top-left is 0,0

- (void)drawRect:(NSRect)dirtyRect {
   [super drawRect:dirtyRect];
	CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
	NSRect bounds = self.bounds;
	uba::SIZE size = { (int)bounds.size.width, (int)bounds.size.height };
	_visualizer->Paint(ctx, size);
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];

    if (_tracking)
	{
        [self removeTrackingArea:_tracking];
        _tracking = nil;
    }

    NSTrackingAreaOptions opts = NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect | NSTrackingMouseEnteredAndExited;

    _tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect options:opts owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}

- (BOOL)acceptsFirstResponder { return YES; }

- (BOOL)performKeyEquivalent:(NSEvent*)event
{
	NSString* key = event.charactersIgnoringModifiers.lowercaseString;
	if (_visualizer->m_selectionPinned && (event.modifierFlags & NSEventModifierFlagCommand) &&
		([key isEqualToString:@"a"] || [key isEqualToString:@"c"]))
	{
		[self keyDown:event]; return YES;
	}
	return [super performKeyEquivalent:event];
}

- (void)setPanelAnimationInterval:(double)interval
{
	if (_panelTimer && _panelTimer.timeInterval == interval) return;
	[_panelTimer invalidate]; _panelTimer = nil;
	if (interval <= 0) return;
	_panelTimer = [NSTimer timerWithTimeInterval:interval target:self selector:@selector(panelTick:) userInfo:nil repeats:YES];
	[[NSRunLoop mainRunLoop] addTimer:_panelTimer forMode:NSRunLoopCommonModes];
}

- (void)panelTick:(NSTimer*)timer
{
	if (_visualizer->AdvancePanelAnimation(uba::GetTime()) || _visualizer->WantsPanelMotion()) [self setNeedsDisplay:YES];
	_visualizer->SchedulePanelAnimation(_visualizer->m_panelAnimationActive);
}

- (void)keyDown:(NSEvent*)event
{
	using namespace uba;
	NSString* key = event.charactersIgnoringModifiers.lowercaseString;
	bool command = (event.modifierFlags & NSEventModifierFlagCommand) != 0;
	bool control = (event.modifierFlags & NSEventModifierFlagControl) != 0;
	if (event.keyCode == 122) { _visualizer->ShowHelp(); return; } // F1 (Fn+F1 on media-key keyboards).
	if (_visualizer->m_selectionPinned)
	{
		if (command && [key isEqualToString:@"a"]) _visualizer->SelectAllTooltipText();
		if (command && [key isEqualToString:@"c"])
		{
			auto text = _visualizer->GetTooltipCopyText(); if (!text.empty()) _visualizer->CopyTextToClipboard(text);
		}
		if (event.keyCode == 53)
		{
			_visualizer->m_selectionPinned = false; _visualizer->m_tooltipScroll = 0;
			_visualizer->UnselectAndRedraw();
		}
		return; // Never filter, seek or zoom the view behind pinned details.
	}
	if (control && event.keyCode == 48)
	{
		_visualizer->SetActiveWorkView(!_visualizer->IsActiveWorkView()); _visualizer->SaveSettings(); return;
	}
	if ((control || command) && [key isEqualToString:@"l"])
	{
		if (!_visualizer->IsActiveWorkView())
		{
			NSMenu* menu = [self menuForEvent:event];
			auto r = _visualizer->GetSummaryButtonRect(Visualizer::Button_Layers);
			[menu.itemArray.firstObject.submenu popUpMenuPositioningItem:nil atLocation:NSMakePoint(r.left, r.bottom) inView:self];
		}
		return;
	}
	if (command || control) { [super keyDown:event]; return; }
	if (event.keyCode == 49) { _visualizer->SetPlaybackPaused(!_visualizer->m_paused); [self startTimer]; [self setNeedsDisplay:YES]; return; }
	if ([event.characters isEqualToString:@"+"] || [event.characters isEqualToString:@"-"])
	{
		_visualizer->SetReplaySpeed(Max(1u, _visualizer->m_replay) + ([event.characters isEqualToString:@"+"] ? 1 : -1));
		[self setNeedsDisplay:YES]; return;
	}
	if (event.keyCode == 53) { _visualizer->m_filterString.clear(); _visualizer->Unselect(); [self setNeedsDisplay:YES]; return; }
	if (event.keyCode == 51 && !_visualizer->m_filterString.empty())
	{
		auto& text = _visualizer->m_filterString;
		size_t last = text.size() - 1;
		while (last && (u8(text[last]) & 0xc0) == 0x80) --last;
		text.resize(last); [self setNeedsDisplay:YES]; return;
	}
	NSString* characters = event.characters;
	if (characters.length && [characters characterAtIndex:0] > 32 && [characters characterAtIndex:0] < 0xf700)
	{
		_visualizer->m_filterString += characters.UTF8String; [self setNeedsDisplay:YES]; return;
	}
	[super keyDown:event];
}

- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    [self.window setAcceptsMouseMovedEvents:YES];
}

- (void)mouseMoved:(NSEvent*)event {
	if (_mouseInside)
	{
		NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
		_visualizer->MouseMove(p.x, p.y);
	}
}

- (void)mouseEntered:(NSEvent*)event
{
    _mouseInside = true;
}

- (void)mouseExited:(NSEvent*)event
{
    _mouseInside = false;
	_visualizer->UnselectAndRedraw();
	if (_visualizer->m_tooltipHoveredSource) { _visualizer->m_tooltipHoveredSource = nullptr; _visualizer->Redraw(false); }
}

- (void)mouseDragged:(NSEvent*)event
{
	NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	_visualizer->MouseMove(p.x, p.y);
}

- (void)mouseUp:(NSEvent*)event
{
	NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	_visualizer->EndTooltipSelection({int(p.x), int(p.y)});
	_visualizer->m_panning = false;
}

- (void)otherMouseDown:(NSEvent*)event
{
	if (event.buttonNumber != 2 || _visualizer->m_selectionPinned) return;
	NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	_visualizer->m_panning = true; _visualizer->m_panPoint = {int(p.x), int(p.y)};
}
- (void)otherMouseDragged:(NSEvent*)event { if (event.buttonNumber == 2) [self mouseDragged:event]; }
- (void)otherMouseUp:(NSEvent*)event { if (event.buttonNumber == 2) _visualizer->m_panning = false; }

- (void)mouseDown:(NSEvent*)event
{
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	[self.window makeFirstResponder:self];
	_visualizer->MouseMove(p.x, p.y);
	if (_visualizer->m_selectionPinned)
	{
		_visualizer->MouseDown(p.x, p.y, (event.modifierFlags & NSEventModifierFlagShift) != 0); return;
	}
	if (_visualizer->m_buttonSelected == uba::Visualizer::Button_Help) { _visualizer->ShowHelp(); return; }
	if (_visualizer->m_buttonSelected == uba::Visualizer::Button_Layers)
	{
		if (_visualizer->IsActiveWorkView())
		{
			_visualizer->SetActiveWorkView(false);
			_visualizer->SaveSettings();
			return;
		}
		NSMenu* menu = [self menuForEvent:event];
		[NSMenu popUpContextMenu:menu.itemArray.firstObject.submenu withEvent:event forView:self];
		return;
	}
	if (_visualizer->m_buttonSelected == uba::Visualizer::Button_Options)
	{
		[NSMenu popUpContextMenu:[self menuForEvent:event] withEvent:event forView:self];
		return;
	}
	_visualizer->MouseDown(p.x, p.y);
}

- (void)scrollWheel:(NSEvent *)event
{
	NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	_visualizer->MouseMove(p.x, p.y);
	bool control = (event.modifierFlags & NSEventModifierFlagControl) != 0;
	bool horizontal = (event.modifierFlags & (NSEventModifierFlagShift | NSEventModifierFlagCommand)) != 0;
	// Continuous trackpad input retains fractions; discrete mouse notches resize
	// by one step. The shared handler routes pinned-card input before modifiers.
	float multiplier = event.hasPreciseScrollingDeltas ? 3.0f : 120.0f;
	_visualizer->m_settingsDirty |= _visualizer->HandleScroll({int(p.x), int(p.y)},
		float(event.scrollingDeltaX) * multiplier, float(event.scrollingDeltaY) * multiplier, control, horizontal);
	if ((event.phase == NSEventPhaseEnded || !event.hasPreciseScrollingDeltas) && _visualizer->m_settingsDirty)
		_visualizer->SaveSettings();
}

- (void)magnifyWithEvent:(NSEvent *)event
{
	if (_visualizer->m_selectionPinned) return;
	NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	if (event.phase == NSEventPhaseBegan) _visualizer->m_zoomScrollRemainder = 0;
	_visualizer->m_settingsDirty |= _visualizer->HandleScroll({int(p.x), int(p.y)}, 0, float(event.magnification) * 1200.0f, true, false);
	if ((event.phase == NSEventPhaseEnded || event.phase == NSEventPhaseCancelled) && _visualizer->m_settingsDirty)
		_visualizer->SaveSettings();
}

- (NSMenu *)menuForEvent:(NSEvent *)event
{
	using namespace uba;
	[self.window makeFirstResponder:self];
	[self displayIfNeeded];
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Context"];
	NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
	auto& bounds = _visualizer->m_tooltipBounds;
	if (_visualizer->m_selectionPinned && _visualizer->m_tooltipTextReport && p.x >= bounds.left && p.x < bounds.right && p.y >= bounds.top && p.y < bounds.bottom)
	{
		_visualizer->m_tooltipMenuSource = {};
		if (auto* link = _visualizer->GetTooltipSourceLink({int(p.x), int(p.y)})) _visualizer->m_tooltipMenuSource = *link;
		auto add = [&](NSString* title, int tag, bool enabled = true) {
			NSMenuItem* item = [menu addItemWithTitle:title action:@selector(onMenuItem:) keyEquivalent:@""];
			item.target = self; item.tag = tag; item.enabled = enabled;
		};
		if (!_visualizer->m_tooltipMenuSource.path.empty())
		{
			add(@"Open path", Popup_TooltipOpen); add(@"Copy path", Popup_TooltipCopyPath);
			[menu addItem:[NSMenuItem separatorItem]];
		}
		add(@"Copy selected text", Popup_TooltipCopySelection, !_visualizer->GetTooltipCopyText().empty());
		add(_visualizer->m_tooltipTextReport->diagnosticLayout ? @"Copy all errors" : @"Copy all details", Popup_TooltipCopyAll); add(@"Select all", Popup_TooltipSelectAll);
		menu.autoenablesItems = NO;
		return menu;
	}
	NSMenu* layers = [[NSMenu alloc] initWithTitle:@"Overview layers"];
	NSMenuItem* layersItem = [menu addItemWithTitle:@"Overview layers" action:nil keyEquivalent:@""];
	layersItem.enabled = !_visualizer->IsActiveWorkView();
	[menu setSubmenu:layers forItem:layersItem];
	int layerIndex = 0;
	#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) \
		{ NSMenuItem* item = [layers addItemWithTitle:@desc action:@selector(onMenuItem:) keyEquivalent:@""]; \
			item.target = self; \
			item.tag = Popup_LayerFirst + layerIndex++; \
			item.state = _visualizer->m_config.show##name ? NSControlStateValueOn : NSControlStateValueOff; \
		}
	UBA_VISUALIZER_FLAGS1
	#undef UBA_VISUALIZER_FLAG
	layers.autoenablesItems = NO;
	[layers addItem:[NSMenuItem separatorItem]];
	NSMenuItem* expand = [layers addItemWithTitle:@"Expand all helpers" action:@selector(onMenuItem:) keyEquivalent:@""];
	expand.target = self; expand.tag = Popup_ExpandAll;
	NSMenuItem* collapse = [layers addItemWithTitle:@"Collapse all helpers" action:@selector(onMenuItem:) keyEquivalent:@""];
	collapse.target = self; collapse.tag = Popup_CollapseAll;
	[layers addItem:[NSMenuItem separatorItem]];
	NSArray<NSString*>* heights = @[@"Graphs: Compact (24 px)", @"Graphs: Medium (48 px)", @"Graphs: Large (80 px)", @"Graphs: Tall (128 px)"];
	for (int i = 0; i != 4; ++i)
	{
		NSMenuItem* item = [layers addItemWithTitle:heights[i] action:@selector(onMenuItem:) keyEquivalent:@""];
		item.target = self; item.tag = Popup_GraphCompact + i;
		item.state = _visualizer->m_config.graphHeight == uba::Visualizer::GraphHeightPresets[i] ? NSControlStateValueOn : NSControlStateValueOff;
	}
	[menu addItem:[NSMenuItem separatorItem]];
	NSMenuItem* activeView = [menu addItemWithTitle:@"Active Work view" action:@selector(onMenuItem:) keyEquivalent:@""];
	activeView.target = self;
	activeView.tag = Popup_ActiveWorkView;
	activeView.state = _visualizer->IsActiveWorkView() ? NSControlStateValueOn : NSControlStateValueOff;
	NSMenuItem* animate = [menu addItemWithTitle:@"Animate Active Work transitions" action:@selector(onMenuItem:) keyEquivalent:@""];
	animate.target = self; animate.tag = Popup_AnimatePanel;
	animate.state = _visualizer->m_config.AnimateActiveWork ? NSControlStateValueOn : NSControlStateValueOff;

	if (_visualizer->m_sessionSelectedIndex != ~0u)
	{
		NSMenuItem* item = [menu addItemWithTitle:@"Copy Session Info" action:@selector(onMenuItem:) keyEquivalent:@""];
		item.tag = Popup_CopySessionInfo;
		[menu addItem:[NSMenuItem separatorItem]];
	}
	else if (_visualizer->m_processSelected)
	{
		const TraceView::Process& process = _visualizer->m_traceView.GetProcess(_visualizer->m_processSelectedLocation);

		NSMenuItem* item = [menu addItemWithTitle:@"Copy Process Info" action:@selector(onMenuItem:) keyEquivalent:@""];
		item.tag = Popup_CopyProcessInfo;
		if (!process.logLines.empty())
		{
			NSMenuItem* logItem = [menu addItemWithTitle:@"Copy Process Log" action:@selector(onMenuItem:) keyEquivalent:@""];
			logItem.tag = Popup_CopyProcessLog;
		}
		if (!process.breadcrumbs.empty())
		{
			NSMenuItem* breadcrumbsItem = [menu addItemWithTitle:@"Copy Process Breadcrumbs" action:@selector(onMenuItem:) keyEquivalent:@""];
			breadcrumbsItem.tag = Popup_CopyProcessBreadcrumbs;
		}
		[menu addItem:[NSMenuItem separatorItem]];
	}
	else if (_visualizer->m_workSelected)
	{
		NSMenuItem* item = [menu addItemWithTitle:@"Copy Work Info" action:@selector(onMenuItem:) keyEquivalent:@""];
		item.tag = Popup_CopyWorkInfo;
		[menu addItem:[NSMenuItem separatorItem]];
	}

	#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) \
		{ NSMenuItem* item = [menu addItemWithTitle:@desc action:@selector(onMenuItem:) keyEquivalent:@""]; \
			item.target = self; \
			item.tag = Popup_##name; \
			item.state = _visualizer->m_config.name ? NSControlStateValueOn : NSControlStateValueOff; \
		}
				UBA_VISUALIZER_FLAGS2
	#undef UBA_VISUALIZER_FLAG

	[menu addItem:[NSMenuItem separatorItem]];
	auto addAction = [&](NSString* title, int tag) {
		NSMenuItem* item = [menu addItemWithTitle:title action:@selector(onMenuItem:) keyEquivalent:@""];
		item.target = self; item.tag = tag;
	};
	if (!_visualizer->m_traceView.sessions.empty() && !_visualizer->m_client)
	{
		addAction(@"Replay Trace", Popup_Replay);
		if (!_visualizer->m_traceView.finished) addAction(_visualizer->m_paused ? @"Play (Space)" : @"Pause (Space)", _visualizer->m_paused ? Popup_Play : Popup_Pause);
		addAction(_visualizer->m_fileName.IsEmpty() ? @"Return to Live" : @"Jump to End", Popup_JumpToEnd);
	}
	addAction(@"Help (F1)", Popup_Help);
	menu.autoenablesItems = NO;
	return menu;
}

- (void)onMenuItem:(NSMenuItem*)sender {
	_visualizer->MenuClicked(sender.tag);
	_visualizer->SaveSettings();
}

- (void)onAction2:(id)sender {

}

@end

@interface AppDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

@implementation AppDelegate
- (void)windowWillClose:(NSNotification *)notification {
	[NSApp terminate:nil];
}

- (BOOL)application:(NSApplication *)sender openFile:(NSString *)filename
{
	using namespace uba;
	const char* pendingFile = [filename UTF8String];
	auto& visualizer = *g_visualizerMac;
	//m_newTraceName.Clear();//.Append(newTrace);

	visualizer.m_listenDone = true;
	visualizer.m_listenThread.Wait();

	visualizer.m_usingNamed = false;
	char fixedPath[512];
	GetFullPathNameW([filename UTF8String], 512, fixedPath, nullptr);
	visualizer.m_fileName.Append(fixedPath);
	visualizer.NewTrace(0, false);
    return YES;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender
{
	using namespace uba;
	auto& visualizer = *g_visualizerMac;
	LoggerWithWriter nullLogger(g_nullLogWriter);
	visualizer.m_config.Save(nullLogger);
    return NSTerminateNow;
}
@end

int main(int argc, const char * argv[]) {
	@autoreleasepool {
		NSApplication* app = [NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

		AppDelegate* delegate = [[AppDelegate alloc] init];
		app.delegate = delegate; 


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

		NSRect frame = NSMakeRect(200, 200, 800, 600);
		NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable;
		NSWindow* window = [[NSWindow alloc] initWithContentRect:frame styleMask:style backing:NSBackingStoreBuffered defer:NO];

		[window setDelegate:delegate];
		[window setTitle:@"UbaVisualizer2"];

		VisualizerCanvasView *view = [[VisualizerCanvasView alloc] initWithFrame:frame];
		[window setContentView:view];
		[window makeKeyAndOrderFront:nil];
		[NSApp activateIgnoringOtherApps:YES]; // Make sure app shows in Dock and gets focus
		g_visualizerMac->Init();
		[NSApp run];
	}
	return 0;
}
