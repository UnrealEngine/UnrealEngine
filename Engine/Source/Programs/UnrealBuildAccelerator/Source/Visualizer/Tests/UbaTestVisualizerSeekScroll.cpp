// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Timeline seeks rebuild the trace; the helper being looked at must stay where it was on screen.
#define wmain FixtureReplayMain
#include "UbaTestVisualizerReplay.cpp"
#undef wmain

struct MeasureContext : VisualizerBackend::PaintContext
{
	VisualizerBackend::Font font; COLORREF color = 0;
	SIZE GetClientSize() override { return {1100, 450}; }
	void SetPen(PenHandle) override {} void SetBrush(BrushHandle) override {}
	void SetFont(const VisualizerBackend::Font& f, bool = false) override { font = f; }
	void SetTextColor(COLORREF c) override { color = c; }
	COLORREF GetTextColor() override { return color; }
	VisualizerBackend::Font& GetFont() override { return font; }
	void Text(int, int, StringView, const RECT*) override {}
	void FillRect(const RECT&, BrushHandle) override {}
	void Rectangle(int,int,int,int) override {} void Line(int,int,int,int) override {}
	void Polyline(u32,const Vector<POINT>&) override {} void PolyPolyline(const POINT*,const u32*,u32) override {}
	SIZE GetTextSize(StringView text) override { return {int(text.count) * 7, font.height}; }
	void DrawCached(TraceView::BitmapCache&, RECT, VisualizerBackend::Font&, RECT, const Function<void(PaintContext&)>&) override {}
	POINT GetCursorClientPos() override { return {-1, -1}; }
};

struct MeasureBackend : HeadlessBackend
{
	MeasureContext context;
	PaintContext* CreateContext(int, int) override { return &context; }
};

int wmain(int argc, wchar_t** argv)
{
	Check(argc >= 2, "pass the generated 40-second fixture");
	TestLogger logger; MeasureBackend backend;
	VisualizerConfig config(TC("")); Visualizer v(config, logger, backend);
	v.m_config.boxHeight = 14; v.m_config.AutoScaleHorizontal = false; v.m_config.showStatus = false;
	v.m_config.horizontalScaleValue = 1;
	v.m_clientWidth = 1100; v.m_clientHeight = 450;
	v.UpdateDefaultFont(); v.UpdateProcessFont();
	v.m_fileName.Append(argv[1]);
	const u64 second = MsToTime(1000);

	Check(v.NewTrace(4, true), "open paused replay");
	Check(v.Seek(20 * second), "seek to 20s");
	Check(v.m_scrollPosY == 0, "a view scrolled to the top stays at the top");
	Check(v.MeasureLayout() && v.m_contentHeight > 2 * v.m_clientHeight, "fixture is more than two screens tall");

	// Scroll a middle helper near the top of the view. Helpers above it disconnect (and
	// collapse) from 26s on, so a forward seek shrinks the rows above the viewed one.
	const u32 count = u32(v.m_sessionExtents.size());
	const u32 target = count / 2 + 1;
	Check(target < count, "fixture has a middle helper");
	int viewTop = v.IsCompactView() ? v.GetSummaryHeight() : 0;
	v.m_scrollPosY = float(viewTop + 20 - v.m_sessionExtents[target].top);
	const Visualizer::ScrollAnchor anchor = v.CaptureScrollAnchor();
	Check(anchor.sessionIndex < count, "a helper is anchored");
	auto contentTop = [&]() { return v.m_sessionExtents[anchor.sessionIndex].top; };
	auto screenTop = [&]() { return contentTop() + int(v.m_scrollPosY); };
	const int contentTopBefore = contentTop();
	printf("20s: %u sessions, content %d px, anchored session %u at screen y %d\n", count, v.m_contentHeight, anchor.sessionIndex, anchor.screenTop);

	Check(v.Seek(33 * second), "seek forward");
	Check(v.MeasureLayout(), "measure after forward seek");
	printf("33s: content %d px, session content y %d -> %d, screen y %d\n", v.m_contentHeight, contentTopBefore, contentTop(), screenTop());
	Check(contentTop() != contentTopBefore, "forward seek moves the rows above the viewed helper (test exercises the shift)");
	Check(screenTop() == anchor.screenTop, "forward seek keeps the viewed helper at the same screen position");

	Check(v.Seek(10 * second), "seek backward");
	Check(v.MeasureLayout(), "measure after backward seek");
	printf("10s: content %d px, session content y %d, screen y %d\n", v.m_contentHeight, contentTop(), screenTop());
	Check(screenTop() == anchor.screenTop, "backward seek keeps the viewed helper at the same screen position");

	// Before the helper joins there is nothing to anchor to; the scroll must stay in range.
	Check(v.Seek(3 * second), "seek before the helper joined");
	Check(v.m_scrollPosY <= 0 && v.m_scrollPosY >= Min(0.0f, float(v.m_clientHeight - v.m_contentHeight)), "missing anchor clamps into the shorter content");

	v.m_scrollPosY = 0;
	Check(v.Seek(30 * second) && v.m_scrollPosY == 0, "top stays at top after a forward seek");
	puts("PASS: forward/backward seeks keep the viewed helper on screen, missing helper clamps, top stays top");
	return 0;
}
