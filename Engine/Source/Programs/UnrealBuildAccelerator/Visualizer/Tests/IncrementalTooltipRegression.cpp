// Copyright Epic Games, Inc. All Rights Reserved.
#define UBA_TOOLTIP_SELECTION_TEST_ENTRY FixtureSelectionMain
#include "TooltipSelectionRegression.cpp"
#include <chrono>
#include <dwrite.h>

struct IncrementalContext : SelectionContext
{
	u32 largestMeasurement = 0;
	bool preparing = false;
	SIZE GetTextSize(StringView text) override
	{
		largestMeasurement = Max(largestMeasurement, text.count);
		if (text.count)
		{
			Check(!(text.data[0] >= 0xdc00 && text.data[0] <= 0xdfff), "measurement does not start inside a surrogate pair");
			Check(!(text.data[text.count - 1] >= 0xd800 && text.data[text.count - 1] <= 0xdbff), "measurement does not end inside a surrogate pair");
		}
		return SelectionContext::GetTextSize(text);
	}
	void Text(int x, int y, StringView text, const RECT* clip) override
	{
		preparing |= text.Equals(TCV("Preparing diagnostics..."));
		SelectionContext::Text(x, y, text, clip);
	}
};

// Exercise actual DirectWrite shaping as well as the deterministic operation
// limits above. Deliberately omit a cache to cover cold/evicted layout entries.
struct NativeMeasurementContext : IncrementalContext
{
	IDWriteFactory* factory = nullptr;
	IDWriteTextFormat* format = nullptr;
	NativeMeasurementContext()
	{
		Check(SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&factory))), "create DirectWrite factory");
		Check(SUCCEEDED(factory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14, L"en-us", &format)), "create DirectWrite format");
	}
	~NativeMeasurementContext() { format->Release(); factory->Release(); }
	SIZE GetTextSize(StringView text) override
	{
		IncrementalContext::GetTextSize(text);
		IDWriteTextLayout* layout = nullptr;
		Check(SUCCEEDED(factory->CreateGdiCompatibleTextLayout(text.data, text.count, format, 10000, 1000, 1, nullptr, FALSE, &layout)), "create GDI-compatible text layout");
		DWRITE_OVERHANG_METRICS ink{};
		DWRITE_TEXT_METRICS metrics{};
		layout->GetOverhangMetrics(&ink);
		layout->GetMetrics(&metrics);
		layout->Release();
		return {int(metrics.width), int(metrics.height)};
	}
};

int wmain()
{
	TestLogger logger; SelectionBackend backend; VisualizerConfig config(TC("")); Visualizer v(config, logger, backend);
	IncrementalContext context;
	v.m_clientWidth = context.size.cx; v.m_clientHeight = context.size.cy;
	v.UpdateDefaultFont(); v.UpdateProcessFont(); v.m_selectionPinned = true;
	for (u32 scenario : {0u, 1u, 2u})
	{
		TooltipReport report; report.diagnosticLayout = true; report.interactive = true; report.incrementalLayout = true;
		TString text; text.resize(scenario ? 100000 : 200);
		for (size_t i = 0; i < text.size(); ++i) text[i] = tchar('a' + i % 26);
		// UTF-16 boundaries, explicit line endings, and exact logical copy text.
		text[62] = tchar(0xd83d); text[63] = tchar(0xde42);
		text[130] = '\r'; text[131] = '\n'; text[132] = '\n'; text[133] = '\t';
		for (u32 i = 0; i < (scenario ? 1u : 500u); ++i)
		{
			auto& group = report.errorGroups.emplace_back(); group.firstRow = u32(report.rows.size());
			report.Add(TooltipReport::Section, TCV("Compile error"));
			report.rows.back().copyBlankLineBefore = i != 0;
			for (u32 j = 0; j < (scenario ? 1u : 10u); ++j)
			{
				report.Add(scenario == 2 || j % 2 ? TooltipReport::SourceLink : TooltipReport::Text, text);
				report.rows.back().copyContinuation = j % 3 == 1;
			}
			group.endRow = u32(report.rows.size());
		}
		report.layoutRows.resize(report.rows.size());
		v.UpdateTooltipCopyText(report, false);
		TString expected = report.copyText;
		u32 slices = 0;
		double maxSliceMs = 0;
		for (;;)
		{
			Check(++slices < 20000, "incremental layout makes progress");
			context.largestMeasurement = 0; context.preparing = false;
			int measurements = context.measurements;
			v.m_tooltipLayoutPending = false;
			auto start = std::chrono::steady_clock::now();
			v.PaintTooltipReport(context, report);
			double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
			maxSliceMs = Max(maxSliceMs, ms);
			Check(context.largestMeasurement <= 512, "individual measurements are bounded even for a huge link");
			Check(context.measurements - measurements <= 528, "a paint has a bounded measurement budget");
			if (!report.layoutProgress.pending) break;
			Check(v.m_tooltipLayoutPending && context.preparing, "pending work requests another paint and displays feedback");
			Check(!v.m_tooltipTextReport && v.m_tooltipTextRuns.empty(), "partial copy text is never exposed");
			if (slices == 2) context.size.cx -= 100; // Cancel and restart a partial layout on resize.
		}
		Check(slices > 2, "cold layout yields to the window message pump");
		Check(report.copyText == expected, "incremental copy text matches the existing logical report exactly");
		Check(report.tops.size() == report.rows.size(), "every row is laid out once after resize");
		for (size_t i = 0; i < report.rows.size(); ++i)
		{
			auto& row = report.rows[i]; auto& layout = report.layoutRows[i];
			if (row.kind == TooltipReport::SourceLink) Check(layout.linkWidths.size() == layout.label.size(), "all wrapped links have hit-test widths");
			for (size_t part = 0; part < layout.label.size(); ++part)
				Check(ToView(layout.label[part]).Equals(StringView(report.copyText.data() + layout.copyOffset + layout.labelOffsets[part], u32(layout.label[part].size()))), "wrapped copy offsets retain source characters");
		}
		int measurements = context.measurements;
		for (int frame = 0; frame < 40; ++frame)
		{
			v.m_tooltipLayoutPending = false;
			v.m_tooltipScroll = int(u64(v.m_tooltipScrollMax) * frame / 39);
			v.PaintTooltipReport(context, report);
			Check(!v.m_tooltipLayoutPending, "completed cards do not create an idle repaint loop");
			Check(!v.m_tooltipTextRuns.empty(), "completed cards support selection while scrolling");
		}
		Check(context.measurements == measurements, "warm scrolling does not remeasure");
		printf("Scenario %u: %u layout slices, max %.3f ms (headless backend)\n", scenario, slices, maxSliceMs);
		v.ClearTooltipInteraction();
	}
	// The parser resumes at complete physical lines, preserving source links and
	// continuation rows. A live revision must not restart an unfinished snapshot.
	TString log; log.reserve(400000);
	for (u32 i = 0; i < 5000; ++i) log += TC("D:/src/File.cpp(42,7): error: missing symbol\r\n  source context\r\n");
	auto& trace = v.m_traceView;
	trace.sessions.emplace_back().name = TC("Local");
	auto& process = trace.sessions.back().processors.emplace_back().processes.emplace_back();
	process.description = TC("Compile error"); process.exitCode = 1;
	process.logLines.emplace_back().text = log;
	trace.failedProcesses.push_back({0, 0, 0}); trace.progressErrorCount = 1;
	TooltipReport expectedReport; v.BuildErrorTooltip(expectedReport);
	expectedReport.layoutRows.resize(expectedReport.rows.size());
	v.UpdateTooltipCopyText(expectedReport, false);
	v.PaintErrorTooltip(context);
	Check(v.m_errorReport.buildProgress.pending, "large log parsing yields before layout");
	trace.failedProcesses.push_back({0, 0, 0}); trace.progressErrorCount = 2;
	u32 buildSlices = 0;
	while (v.m_errorReport.buildProgress.pending || v.m_errorReport.layoutProgress.pending)
	{
		Check(++buildSlices < 20000, "live snapshot finishes despite new failures");
		Check(v.m_errorReportFailures == 1, "pending snapshot retains its original revision");
		v.PaintErrorTooltip(context);
	}
	Check(v.m_errorReport.copyText == expectedReport.copyText, "batched parsing and layout preserve the synchronous report");
	v.PaintErrorTooltip(context);
	Check(v.m_errorReportFailures == 2, "next revision is accepted after the snapshot finishes");
	while (v.m_errorReport.buildProgress.pending || v.m_errorReport.layoutProgress.pending)
	{
		Check(++buildSlices < 40000, "next live revision finishes");
		v.PaintErrorTooltip(context);
	}
	v.ClearTooltipInteraction();
	printf("Live parsing/layout: %u slices, both revisions completed\n", buildSlices);

	NativeMeasurementContext native;
	TooltipReport nativeReport; nativeReport.diagnosticLayout = true; nativeReport.incrementalLayout = true;
	TString nativeText; nativeText.resize(100000);
	for (size_t i = 0; i < nativeText.size(); ++i) nativeText[i] = tchar('a' + i % 26);
	nativeReport.Add(TooltipReport::Section, TCV("Large diagnostic"));
	nativeReport.Add(TooltipReport::SourceLink, nativeText);
	TooltipReport baseline;
	baseline.diagnosticLayout = true;
	baseline.Add(TooltipReport::Section, TCV("Large diagnostic"));
	baseline.Add(TooltipReport::SourceLink, nativeText);
	auto baselineStart = std::chrono::steady_clock::now();
	v.PaintTooltipReport(native, baseline);
	double baselineMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - baselineStart).count();
	Check(native.largestMeasurement == nativeText.size(), "control reproduces the old unbounded measurement");
	v.ClearTooltipInteraction(); native.largestMeasurement = 0;
	u32 nativeSlices = 0;
	double nativeMaxMs = 0;
	do
	{
		Check(++nativeSlices < 20000, "native DirectWrite layout makes progress");
		auto start = std::chrono::steady_clock::now();
		v.PaintTooltipReport(native, nativeReport);
		nativeMaxMs = Max(nativeMaxMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	}
	while (nativeReport.layoutProgress.pending);
	Check(native.largestMeasurement <= 512, "native DirectWrite never receives the full large diagnostic");
	printf("DirectWrite cold 100k-character link: control %.3f ms in one paint; incremental %u slices, max %.3f ms (timing is observational)\n", baselineMs, nativeSlices, nativeMaxMs);
	v.ClearTooltipInteraction();
	puts("Incremental tooltip regression passed");
	return 0;
}
