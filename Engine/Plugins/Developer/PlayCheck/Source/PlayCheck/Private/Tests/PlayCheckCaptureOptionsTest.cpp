// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include <limits>
#include "PlayCheckBurstManager.h"
#include "PlayCheckCaptureTypes.h"
#include "PlayCheckConsoleCommands.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PlayCheckCaptureOptionsTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
}

// A default-constructed FPlayCheckCaptureOptions must convert to exactly the capture engine's own
// defaults. The console command parses into this struct and Postprocess backfills fall back to
// FPlayCheckBurstOptions defaults, so any drift here is a capture that behaves differently depending
// on which door it came in through.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckCaptureOptionsDefaultsTest,
	"PlayCheck.CaptureOptions.DefaultsMatchBurstOptions", PlayCheckCaptureOptionsTest::Flags)

bool FPlayCheckCaptureOptionsDefaultsTest::RunTest(const FString& Parameters)
{
	const FPlayCheckCaptureOptions Options;
	FPlayCheckBurstOptions Converted;
	FString Error;
	TestTrue(TEXT("default options convert"), Options.ToBurstOptions(Converted, Error));
	TestEqual(TEXT("no error"), Error, FString());

	const FPlayCheckBurstOptions Expected;
	TestEqual(TEXT("seconds"), Options.Seconds, 0.0f);
	TestTrue(TEXT("tag empty"), Options.Tag.IsEmpty());
	TestEqual(TEXT("timing"), Options.Timing, EPlayCheckCaptureTiming::Dilation);
	TestEqual(TEXT("bFixedTimestep"), Converted.bFixedTimestep, Expected.bFixedTimestep);
	TestEqual(TEXT("bRealtime"), Converted.bRealtime, Expected.bRealtime);
	TestEqual(TEXT("SlomoFactor"), Converted.SlomoFactor, Expected.SlomoFactor);
	TestEqual(TEXT("IntervalRenderFrames"), Converted.IntervalRenderFrames, Expected.IntervalRenderFrames);
	TestEqual(TEXT("SheetGridCols"), Converted.SheetGridCols, Expected.SheetGridCols);
	TestEqual(TEXT("SheetGridRows"), Converted.SheetGridRows, Expected.SheetGridRows);
	TestEqual(TEXT("TileWidth"), Converted.TileWidth, Expected.TileWidth);
	TestEqual(TEXT("TileHeight"), Converted.TileHeight, Expected.TileHeight);
	TestEqual(TEXT("OverviewTileCount"), Converted.OverviewTileCount, Expected.OverviewTileCount);
	TestEqual(TEXT("OverviewTileHeight"), Converted.OverviewTileHeight, Expected.OverviewTileHeight);
	TestEqual(TEXT("OverviewGridCols"), Converted.OverviewGridCols, Expected.OverviewGridCols);
	TestEqual(TEXT("PlaybackFpsRequested"), Converted.PlaybackFpsRequested, Expected.PlaybackFpsRequested);
	TestEqual(TEXT("Label"), Converted.Label, Expected.Label);
	TestEqual(TEXT("WarmupFrames"), Converted.WarmupFrames, Expected.WarmupFrames);
	TestEqual(TEXT("bShowUI"), Converted.bShowUI, Expected.bShowUI);
	TestEqual(TEXT("bTimecode"), Converted.bTimecode, Expected.bTimecode);
	TestEqual(TEXT("TimecodeScale"), Converted.TimecodeScale, Expected.TimecodeScale);
	TestEqual(TEXT("bCameraTelemetry"), Converted.bCameraTelemetry, Expected.bCameraTelemetry);
	TestEqual(TEXT("bInputData"), Converted.bInputData, Expected.bInputData);
	TestEqual(TEXT("bInputBurnIn"), Converted.bInputBurnIn, Expected.bInputBurnIn);
	TestEqual(TEXT("FixedFps"), Converted.FixedFps, Expected.FixedFps);
	TestEqual(TEXT("RecordFps"), Converted.RecordFps, Expected.RecordFps);
	TestEqual(TEXT("BitrateKbps"), Converted.BitrateKbps, Expected.BitrateKbps);
	TestEqual(TEXT("SampleEveryEncodedFrames"), Converted.SampleEveryEncodedFrames, Expected.SampleEveryEncodedFrames);
	TestEqual(TEXT("StopAfterFrames"), Converted.StopAfterFrames, Expected.StopAfterFrames);
	TestTrue(TEXT("Players"), Converted.Players == Expected.Players);
	TestFalse(TEXT("Resolution unset on the options"), Options.Resolution.IsSet());
	TestFalse(TEXT("Resolution unset on the engine's options"), Expected.Resolution.IsSet());
	TestFalse(TEXT("Resolution"), Converted.Resolution.IsSet());

	// The documented values, pinned: the struct's comments state these and Python docstrings carry
	// them, so a change to the engine default has to be a deliberate edit here too.
	TestEqual(TEXT("documented fixed_fps"), Options.FixedFps, 30);
	TestEqual(TEXT("documented slomo"), Options.Slomo, 1.0f);
	TestEqual(TEXT("documented every"), Options.Every, 1);
	TestEqual(TEXT("documented record_fps"), Options.RecordFps, 30);
	TestEqual(TEXT("documented bitrate_kbps"), Options.BitrateKbps, 12000);
	TestEqual(TEXT("documented sample_every"), Options.SampleEvery, 6);
	TestEqual(TEXT("documented stills"), Options.Stills, EPlayCheckCaptureStills::Auto);
	TestTrue(TEXT("default stills converts to the capture engine's default"), Converted.Stills == Expected.Stills && Expected.Stills == EPlayCheckBurstStills::Auto);
	TestEqual(TEXT("documented sheet_cols"), Options.SheetCols, 4);
	TestEqual(TEXT("documented sheet_rows"), Options.SheetRows, 3);
	TestEqual(TEXT("documented tile_width"), Options.TileWidth, 480);
	TestEqual(TEXT("documented tile_height"), Options.TileHeight, 270);
	TestEqual(TEXT("documented overview_tiles"), Options.OverviewTiles, 12);
	TestEqual(TEXT("documented overview_tile_height"), Options.OverviewTileHeight, 180);
	TestEqual(TEXT("documented overview_cols"), Options.OverviewCols, 4);
	TestEqual(TEXT("documented playback_fps"), Options.PlaybackFps, 0);
	TestEqual(TEXT("documented warmup_frames"), Options.WarmupFrames, 0);
	TestFalse(TEXT("documented show_ui"), Options.bShowUI);
	TestTrue(TEXT("documented timecode"), Options.bTimecode);
	TestEqual(TEXT("documented timecode_scale"), Options.TimecodeScale, 3);
	TestTrue(TEXT("documented camera_telemetry"), Options.bCameraTelemetry);
	TestTrue(TEXT("documented input_data"), Options.bInputData);
	TestTrue(TEXT("documented input_burn_in"), Options.bInputBurnIn);
	TestTrue(TEXT("documented players: empty films the first client"), Options.Players.IsEmpty());
	return true;
}

// Every non-default value arrives in the engine's options, and each timing sets exactly one flag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckCaptureOptionsConversionTest,
	"PlayCheck.CaptureOptions.ConvertsEveryField", PlayCheckCaptureOptionsTest::Flags)

bool FPlayCheckCaptureOptionsConversionTest::RunTest(const FString& Parameters)
{
	FPlayCheckCaptureOptions Options;
	Options.Label = TEXT("label");
	Options.Timing = EPlayCheckCaptureTiming::Fixed;
	Options.FixedFps = 24;
	Options.Slomo = 0.5f;
	Options.Every = 2;
	Options.RecordFps = 60;
	Options.BitrateKbps = 8000;
	Options.SampleEvery = 3;
	Options.SheetCols = 5;
	Options.SheetRows = 2;
	Options.TileWidth = 320;
	Options.TileHeight = 200;
	Options.OverviewTiles = 9;
	Options.OverviewTileHeight = 150;
	Options.OverviewCols = 3;
	Options.PlaybackFps = 12;
	Options.WarmupFrames = 4;
	Options.bShowUI = true;
	Options.bTimecode = false;
	Options.TimecodeScale = 5;
	Options.bCameraTelemetry = false;
	Options.bInputData = false;
	Options.bInputBurnIn = false;
	Options.Players = { 3, 1 };

	FPlayCheckBurstOptions Converted;
	FString Error;
	TestTrue(TEXT("converts"), Options.ToBurstOptions(Converted, Error));
	// Passed through as given: resolving, ordering and refusing numbers is the capture engine's, against the live players.
	TestTrue(TEXT("Players"), Converted.Players == TArray<int32>({ 3, 1 }));
	TestTrue(TEXT("fixed"), Converted.bFixedTimestep && !Converted.bRealtime);
	TestEqual(TEXT("Label"), Converted.Label, FString(TEXT("label")));
	TestEqual(TEXT("FixedFps"), Converted.FixedFps, 24);
	TestEqual(TEXT("SlomoFactor"), Converted.SlomoFactor, 0.5f);
	TestEqual(TEXT("IntervalRenderFrames"), Converted.IntervalRenderFrames, 2);
	TestEqual(TEXT("RecordFps"), Converted.RecordFps, 60);
	TestEqual(TEXT("BitrateKbps"), Converted.BitrateKbps, 8000);
	TestEqual(TEXT("SampleEveryEncodedFrames"), Converted.SampleEveryEncodedFrames, 3);
	Options.Stills = EPlayCheckCaptureStills::Sheets;
	TestTrue(TEXT("stills sheets converts"), Options.ToBurstOptions(Converted, Error) && Converted.Stills == EPlayCheckBurstStills::Sheets);
	Options.Stills = EPlayCheckCaptureStills::None;
	TestTrue(TEXT("stills none converts"), Options.ToBurstOptions(Converted, Error) && Converted.Stills == EPlayCheckBurstStills::None);
	Options.Stills = EPlayCheckCaptureStills::Auto;
	TestTrue(TEXT("stills auto converts"), Options.ToBurstOptions(Converted, Error) && Converted.Stills == EPlayCheckBurstStills::Auto);
	TestEqual(TEXT("SheetGridCols"), Converted.SheetGridCols, 5);
	TestEqual(TEXT("SheetGridRows"), Converted.SheetGridRows, 2);
	TestEqual(TEXT("TileWidth"), Converted.TileWidth, 320);
	TestEqual(TEXT("TileHeight"), Converted.TileHeight, 200);
	TestEqual(TEXT("OverviewTileCount"), Converted.OverviewTileCount, 9);
	TestEqual(TEXT("OverviewTileHeight"), Converted.OverviewTileHeight, 150);
	TestEqual(TEXT("OverviewGridCols"), Converted.OverviewGridCols, 3);
	TestEqual(TEXT("PlaybackFpsRequested"), Converted.PlaybackFpsRequested, 12);
	TestEqual(TEXT("WarmupFrames"), Converted.WarmupFrames, 4);
	TestTrue(TEXT("bShowUI"), Converted.bShowUI);
	TestFalse(TEXT("bTimecode"), Converted.bTimecode);
	TestEqual(TEXT("TimecodeScale"), Converted.TimecodeScale, 5);
	TestFalse(TEXT("bCameraTelemetry"), Converted.bCameraTelemetry);
	TestFalse(TEXT("bInputData"), Converted.bInputData);
	TestFalse(TEXT("bInputBurnIn"), Converted.bInputBurnIn);

	TestEqual(TEXT("an open-ended Fixed run has no frame target"), Converted.StopAfterFrames, 0);

	Options.bInputBurnIn = true;
	TestTrue(TEXT("input_burn_in on converts"), Options.ToBurstOptions(Converted, Error));
	TestTrue(TEXT("bInputBurnIn on"), Converted.bInputBurnIn);

	// A resolution cannot ride with show_ui, so it is checked on its own.
	{
		FPlayCheckCaptureOptions ResolutionOptions;
		ResolutionOptions.Resolution = FIntPoint(2560, 1440);
		FPlayCheckBurstOptions ResolutionConverted;
		const bool bResolutionConverted = ResolutionOptions.ToBurstOptions(ResolutionConverted, Error);
		TestTrue(FString::Printf(TEXT("resolution 2560x1440 converts (%s)"), *Error), bResolutionConverted);
		TestTrue(TEXT("Resolution 2560x1440 arrives"),
			ResolutionConverted.Resolution.IsSet() && ResolutionConverted.Resolution.GetValue() == FIntPoint(2560, 1440));
	}

	// A Fixed window is an exact frame count: round(Seconds * FixedFps) ticks, one frame per `every`.
	Options.Seconds = 4.0f;
	Options.FixedFps = 30;
	Options.Every = 1;
	TestTrue(TEXT("fixed window converts"), Options.ToBurstOptions(Converted, Error));
	TestEqual(TEXT("4 s at 30 fps is 120 frames"), Converted.StopAfterFrames, 120);
	Options.Every = 2;
	TestTrue(TEXT("fixed window every=2 converts"), Options.ToBurstOptions(Converted, Error));
	TestEqual(TEXT("4 s at 30 fps every 2 is 60 frames"), Converted.StopAfterFrames, 60);
	Options.Seconds = 0.01f;
	Options.Every = 1;
	TestTrue(TEXT("a window shorter than a tick converts"), Options.ToBurstOptions(Converted, Error));
	TestEqual(TEXT("a window shorter than a tick still films one frame"), Converted.StopAfterFrames, 1);
	Options.Seconds = 4.0f;

	Options.Timing = EPlayCheckCaptureTiming::Realtime;
	TestTrue(TEXT("realtime converts"), Options.ToBurstOptions(Converted, Error));
	TestTrue(TEXT("realtime"), Converted.bRealtime && !Converted.bFixedTimestep);
	TestEqual(TEXT("realtime stops on the clock, not a frame target"), Converted.StopAfterFrames, 0);

	Options.Timing = EPlayCheckCaptureTiming::Dilation;
	TestTrue(TEXT("dilation converts"), Options.ToBurstOptions(Converted, Error));
	TestTrue(TEXT("dilation"), !Converted.bRealtime && !Converted.bFixedTimestep);
	TestEqual(TEXT("dilation stops on the clock, not a frame target"), Converted.StopAfterFrames, 0);
	return true;
}

// Each bound refuses by name. One field out of range at a time, starting from valid defaults.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckCaptureOptionsRejectionTest,
	"PlayCheck.CaptureOptions.RejectsOutOfRange", PlayCheckCaptureOptionsTest::Flags)

bool FPlayCheckCaptureOptionsRejectionTest::RunTest(const FString& Parameters)
{
	struct FRejectionCase
	{
		const TCHAR* ExpectedName;
		TFunction<void(FPlayCheckCaptureOptions&)> Apply;
	};
	const TArray<FRejectionCase> Cases = {
		{ TEXT("seconds"), [](FPlayCheckCaptureOptions& Options) { Options.Seconds = -1.0f; } },
		{ TEXT("seconds"), [](FPlayCheckCaptureOptions& Options) { Options.Seconds = std::numeric_limits<float>::quiet_NaN(); } },
		// A Fixed window's frame count must fit an int32: 1e8 s at 30 fps is 3e9 frames.
		{ TEXT("seconds"), [](FPlayCheckCaptureOptions& Options) { Options.Timing = EPlayCheckCaptureTiming::Fixed; Options.Seconds = 1.0e8f; } },
		{ TEXT("slomo"), [](FPlayCheckCaptureOptions& Options) { Options.Slomo = 0.0f; } },
		{ TEXT("fixed_fps"), [](FPlayCheckCaptureOptions& Options) { Options.FixedFps = 0; } },
		{ TEXT("every"), [](FPlayCheckCaptureOptions& Options) { Options.Every = 0; } },
		{ TEXT("record_fps"), [](FPlayCheckCaptureOptions& Options) { Options.RecordFps = 0; } },
		{ TEXT("bitrate_kbps"), [](FPlayCheckCaptureOptions& Options) { Options.BitrateKbps = 999; } },
		{ TEXT("sample_every"), [](FPlayCheckCaptureOptions& Options) { Options.SampleEvery = 0; } },
		{ TEXT("sheet_cols"), [](FPlayCheckCaptureOptions& Options) { Options.SheetCols = 0; } },
		{ TEXT("sheet_rows"), [](FPlayCheckCaptureOptions& Options) { Options.SheetRows = 0; } },
		{ TEXT("tile_width"), [](FPlayCheckCaptureOptions& Options) { Options.TileWidth = 0; } },
		{ TEXT("tile_height"), [](FPlayCheckCaptureOptions& Options) { Options.TileHeight = 0; } },
		{ TEXT("overview_tiles"), [](FPlayCheckCaptureOptions& Options) { Options.OverviewTiles = -1; } },
		{ TEXT("overview_tile_height"), [](FPlayCheckCaptureOptions& Options) { Options.OverviewTileHeight = FPlayCheckBurstOptions::MaxOverviewTileHeight + 1; } },
		{ TEXT("overview_cols"), [](FPlayCheckCaptureOptions& Options) { Options.OverviewCols = 0; } },
		{ TEXT("playback_fps"), [](FPlayCheckCaptureOptions& Options) { Options.PlaybackFps = -1; } },
		{ TEXT("warmup_frames"), [](FPlayCheckCaptureOptions& Options) { Options.WarmupFrames = -1; } },
		{ TEXT("timecode_scale"), [](FPlayCheckCaptureOptions& Options) { Options.TimecodeScale = 17; } },
		// Upper bounds: every size or count that reaches the composer's int32-indexed sheet buffer, or the
		// encoder's int32 bit rate.
		{ TEXT("bitrate_kbps"), [](FPlayCheckCaptureOptions& Options) { Options.BitrateKbps = FPlayCheckBurstOptions::MaxBitrateKbps + 1; } },
		{ TEXT("sheet_cols"), [](FPlayCheckCaptureOptions& Options) { Options.SheetCols = FPlayCheckBurstOptions::MaxSheetGridDimension + 1; } },
		{ TEXT("sheet_rows"), [](FPlayCheckCaptureOptions& Options) { Options.SheetRows = FPlayCheckBurstOptions::MaxSheetGridDimension + 1; } },
		{ TEXT("tile_width"), [](FPlayCheckCaptureOptions& Options) { Options.TileWidth = FPlayCheckBurstOptions::MaxTileDimension + 1; } },
		{ TEXT("tile_height"), [](FPlayCheckCaptureOptions& Options) { Options.TileHeight = FPlayCheckBurstOptions::MaxTileDimension + 1; } },
		{ TEXT("overview_tiles"), [](FPlayCheckCaptureOptions& Options) { Options.OverviewTiles = FPlayCheckBurstOptions::MaxOverviewTileCount + 1; } },
		{ TEXT("overview_cols"), [](FPlayCheckCaptureOptions& Options) { Options.OverviewCols = FPlayCheckBurstOptions::MaxOverviewGridCols + 1; } },
		// And every frame rate, which the encoders' sample times and capture.compose take.
		{ TEXT("fixed_fps"), [](FPlayCheckCaptureOptions& Options) { Options.FixedFps = FPlayCheckBurstOptions::MaxFps + 1; } },
		{ TEXT("record_fps"), [](FPlayCheckCaptureOptions& Options) { Options.RecordFps = FPlayCheckBurstOptions::MaxFps + 1; } },
		{ TEXT("playback_fps"), [](FPlayCheckCaptureOptions& Options) { Options.PlaybackFps = FPlayCheckBurstOptions::MaxFps + 1; } },
		// Each value in range, the composed sheet not: 64x1024 by 64x1024 is 4.3e9 pixels.
		{ TEXT("sheet_cols"), [](FPlayCheckCaptureOptions& Options)
			{ Options.SheetCols = 64; Options.SheetRows = 64; Options.TileWidth = 1024; Options.TileHeight = 1024; } },
		// The reviewer's case: a single-column overview of 1024 tiles at height 4096.
		{ TEXT("overview_tiles"), [](FPlayCheckCaptureOptions& Options)
			{ Options.OverviewTiles = 1024; Options.OverviewCols = 1; Options.OverviewTileHeight = 4096; } },
		// Resolution: odd, too small, too large, one axis zero, negative, and any size beside show_ui.
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(1001, 1000); } },
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(318, 180); } },
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(320, 178); } },
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(4098, 2304); } },
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(4096, 2306); } },
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(0, 1080); } },
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(1920, 0); } },
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(-1920, -1080); } },
		{ TEXT("resolution"), [](FPlayCheckCaptureOptions& Options) { Options.Resolution = FIntPoint(1920, 1080); Options.bShowUI = true; } },
	};

	for (const FRejectionCase& Case : Cases)
	{
		FPlayCheckCaptureOptions Options;
		Case.Apply(Options);
		FPlayCheckBurstOptions Converted;
		FString Error;
		const bool bConverted = Options.ToBurstOptions(Converted, Error);
		TestFalse(FString::Printf(TEXT("%s is refused"), Case.ExpectedName), bConverted);
		TestTrue(FString::Printf(TEXT("%s is named in '%s'"), Case.ExpectedName, *Error),
			Error.StartsWith(Case.ExpectedName));
	}

	FPlayCheckCaptureOptions ZeroOverview;
	ZeroOverview.OverviewTiles = 0;
	FPlayCheckBurstOptions Converted;
	FString Error;
	TestTrue(TEXT("overview_tiles=0 is the documented off switch"), ZeroOverview.ToBurstOptions(Converted, Error));

	// The budgets refuse only what cannot fit: large sheets that do fit still convert.
	FPlayCheckCaptureOptions LargeDense;
	LargeDense.SheetCols = 8;
	LargeDense.SheetRows = 8;
	LargeDense.TileWidth = 4096;
	LargeDense.TileHeight = 2048;
	// Converted before the message is formatted: as arguments of one call, the conversion and the read
	// of Error are unsequenced, and the message could show the previous conversion's Error.
	const bool bLargeDenseFits = LargeDense.ToBurstOptions(Converted, Error);
	TestTrue(FString::Printf(TEXT("an 8x8 grid of 4096x2048 tiles fits one sheet (%s)"), *Error), bLargeDenseFits);

	FPlayCheckCaptureOptions LargeOverview;
	LargeOverview.OverviewTiles = 12;
	LargeOverview.OverviewCols = 4;
	LargeOverview.OverviewTileHeight = FPlayCheckBurstOptions::MaxOverviewTileHeight;
	const bool bLargeOverviewFits = LargeOverview.ToBurstOptions(Converted, Error);
	TestTrue(FString::Printf(TEXT("12 overview tiles at the maximum height in 4 columns fit one sheet (%s)"), *Error), bLargeOverviewFits);

	// The frame-rate bound is inclusive.
	FPlayCheckCaptureOptions FastestRates;
	FastestRates.FixedFps = FPlayCheckBurstOptions::MaxFps;
	FastestRates.RecordFps = FPlayCheckBurstOptions::MaxFps;
	FastestRates.PlaybackFps = FPlayCheckBurstOptions::MaxFps;
	const bool bFastestRatesConvert = FastestRates.ToBurstOptions(Converted, Error);
	TestTrue(FString::Printf(TEXT("every rate at exactly %d fps converts (%s)"), FPlayCheckBurstOptions::MaxFps, *Error), bFastestRatesConvert);

	// 0,0 asks for each viewport as it is, which show_ui films too; the resolution bounds are inclusive.
	struct FAcceptedResolution
	{
		FIntPoint Resolution;
		bool bShowUI;
	};
	const TArray<FAcceptedResolution> AcceptedResolutions = {
		{ FIntPoint::ZeroValue, false },
		{ FIntPoint::ZeroValue, true },
		{ FIntPoint(FPlayCheckBurstOptions::MinResolutionX, FPlayCheckBurstOptions::MinResolutionY), false },
		{ FIntPoint(FPlayCheckBurstOptions::MaxResolutionX, FPlayCheckBurstOptions::MaxResolutionY), false },
	};
	for (const FAcceptedResolution& Accepted : AcceptedResolutions)
	{
		FPlayCheckCaptureOptions ResolutionOptions;
		ResolutionOptions.Resolution = Accepted.Resolution;
		ResolutionOptions.bShowUI = Accepted.bShowUI;
		const bool bResolutionConverts = ResolutionOptions.ToBurstOptions(Converted, Error);
		TestTrue(FString::Printf(TEXT("resolution %dx%d with show_ui %d converts (%s)"),
			Accepted.Resolution.X, Accepted.Resolution.Y, Accepted.bShowUI ? 1 : 0, *Error), bResolutionConverts);
	}
	return true;
}

// The size Begin fixes every filmed viewport at: the default or the Resolution asked for, and nothing when the
// viewport is filmed as it is (0,0) or as shown (show_ui).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckCaptureOptionsWantedSizeTest,
	"PlayCheck.CaptureOptions.ResolvesWantedSize", PlayCheckCaptureOptionsTest::Flags)

bool FPlayCheckCaptureOptionsWantedSizeTest::RunTest(const FString& Parameters)
{
	const FIntPoint DefaultSize(FPlayCheckBurstOptions::DefaultResolutionX, FPlayCheckBurstOptions::DefaultResolutionY);
	TestTrue(TEXT("the documented default is 1920x1080"), DefaultSize == FIntPoint(1920, 1080));

	const auto WantedSize = [this](const FPlayCheckCaptureOptions& Options)
	{
		FPlayCheckBurstOptions Converted;
		FString Error;
		const bool bConverted = Options.ToBurstOptions(Converted, Error);
		TestTrue(FString::Printf(TEXT("options convert (%s)"), *Error), bConverted);
		return Converted.GetWantedViewportSize();
	};

	FPlayCheckCaptureOptions Options;
	Options.Timing = EPlayCheckCaptureTiming::Fixed;
	const TOptional<FIntPoint> DefaultFixed = WantedSize(Options);
	TestTrue(TEXT("default Fixed films 1920x1080"), DefaultFixed.IsSet() && DefaultFixed.GetValue() == DefaultSize);

	Options.Timing = EPlayCheckCaptureTiming::Dilation;
	const TOptional<FIntPoint> DefaultDilation = WantedSize(Options);
	TestTrue(TEXT("default Dilation films 1920x1080"), DefaultDilation.IsSet() && DefaultDilation.GetValue() == DefaultSize);

	Options.Resolution = FIntPoint(1000, 1000);
	const TOptional<FIntPoint> Explicit = WantedSize(Options);
	TestTrue(TEXT("1000x1000 films 1000x1000"), Explicit.IsSet() && Explicit.GetValue() == FIntPoint(1000, 1000));

	Options.Resolution = FIntPoint::ZeroValue;
	TestFalse(TEXT("0,0 fixes no size"), WantedSize(Options).IsSet());

	Options.Resolution.Reset();
	Options.bShowUI = true;
	TestFalse(TEXT("show_ui fixes no size"), WantedSize(Options).IsSet());

	// Realtime films the render target at Resolution like the other timings, and the window as shown with show_ui.
	Options.bShowUI = false;
	Options.Timing = EPlayCheckCaptureTiming::Realtime;
	const TOptional<FIntPoint> DefaultRealtime = WantedSize(Options);
	TestTrue(TEXT("default Realtime films 1920x1080"), DefaultRealtime.IsSet() && DefaultRealtime.GetValue() == DefaultSize);

	Options.bShowUI = true;
	TestFalse(TEXT("Realtime with show_ui fixes no size"), WantedSize(Options).IsSet());
	return true;
}

// capture.start res=: WxH (either x) or native, anything else refused by name before a capture starts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckCaptureOptionsResolutionKeyTest,
	"PlayCheck.CaptureOptions.ParsesResolutionKey", PlayCheckCaptureOptionsTest::Flags)

bool FPlayCheckCaptureOptionsResolutionKeyTest::RunTest(const FString& Parameters)
{
	struct FParsedCase
	{
		const TCHAR* Argument;
		FIntPoint Expected;
	};
	const TArray<FParsedCase> ParsedCases = {
		{ TEXT("res=1920x1080"), FIntPoint(1920, 1080) },
		{ TEXT("res=2560X1440"), FIntPoint(2560, 1440) },
		{ TEXT("res=native"), FIntPoint::ZeroValue },
		{ TEXT("res=NATIVE"), FIntPoint::ZeroValue },
		{ TEXT("res=0x0"), FIntPoint::ZeroValue },
	};
	for (const FParsedCase& Case : ParsedCases)
	{
		FPlayCheckCaptureOptions Options;
		const bool bParsed = FPlayCheckConsoleCommands::ParseOptions({ FString(Case.Argument) }, 0, Options);
		TestTrue(FString::Printf(TEXT("%s parses"), Case.Argument), bParsed);
		TestTrue(FString::Printf(TEXT("%s is %dx%d"), Case.Argument, Case.Expected.X, Case.Expected.Y),
			Options.Resolution.IsSet() && Options.Resolution.GetValue() == Case.Expected);
	}

	const TArray<const TCHAR*> RefusedArguments = {
		TEXT("res=abc"),
		TEXT("res=1920"),
		TEXT("res=1920x"),
		TEXT("res=x1080"),
		TEXT("res=1920x1080x2"),
	};
	AddExpectedMessagePlain(TEXT("capture.start: res must be"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		RefusedArguments.Num());
	for (const TCHAR* const Argument : RefusedArguments)
	{
		FPlayCheckCaptureOptions Options;
		TestFalse(FString::Printf(TEXT("%s is refused"), Argument),
			FPlayCheckConsoleCommands::ParseOptions({ FString(Argument) }, 0, Options));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckCaptureOptionsStillsKeyTest,
	"PlayCheck.CaptureOptions.ParsesStillsKey", PlayCheckCaptureOptionsTest::Flags)

bool FPlayCheckCaptureOptionsStillsKeyTest::RunTest(const FString& Parameters)
{
	struct FParsedCase
	{
		const TCHAR* Argument;
		EPlayCheckCaptureStills Expected;
	};
	const TArray<FParsedCase> ParsedCases = {
		{ TEXT("stills=auto"), EPlayCheckCaptureStills::Auto },
		{ TEXT("stills=sheets"), EPlayCheckCaptureStills::Sheets },
		{ TEXT("stills=none"), EPlayCheckCaptureStills::None },
		{ TEXT("stills=NONE"), EPlayCheckCaptureStills::None },
	};
	for (const FParsedCase& Case : ParsedCases)
	{
		FPlayCheckCaptureOptions Options;
		// From a value the argument does not name, so the parse is what sets it.
		Options.Stills = Case.Expected == EPlayCheckCaptureStills::Auto ? EPlayCheckCaptureStills::None : EPlayCheckCaptureStills::Auto;
		TestTrue(FString::Printf(TEXT("%s parses"), Case.Argument), FPlayCheckConsoleCommands::ParseOptions({ FString(Case.Argument) }, 0, Options));
		TestEqual(FString::Printf(TEXT("%s sets Stills"), Case.Argument), Options.Stills, Case.Expected);
	}

	const TArray<const TCHAR*> RefusedArguments = {
		TEXT("stills=all"),
		TEXT("stills=1"),
		TEXT("stills=sheet"),
	};
	AddExpectedMessagePlain(TEXT("capture.start: stills must be"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		RefusedArguments.Num());
	for (const TCHAR* const Argument : RefusedArguments)
	{
		FPlayCheckCaptureOptions Options;
		TestFalse(FString::Printf(TEXT("%s is refused"), Argument),
			FPlayCheckConsoleCommands::ParseOptions({ FString(Argument) }, 0, Options));
	}
	return true;
}

#endif
