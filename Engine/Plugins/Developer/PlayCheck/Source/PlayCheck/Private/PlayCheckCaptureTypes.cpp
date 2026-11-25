// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckCaptureTypes.h"
#include "PlayCheckBurstManager.h"
#include "Algo/AllOf.h"
#include "Misc/Paths.h"

FPlayCheckCaptureOptions::FPlayCheckCaptureOptions()
{
	const FPlayCheckBurstOptions Defaults;
	Label = Defaults.Label;

	PRAGMA_DISABLE_UNREACHABLE_CODE_WARNINGS
	Timing = Defaults.bRealtime ? EPlayCheckCaptureTiming::Realtime
		: Defaults.bFixedTimestep ? EPlayCheckCaptureTiming::Fixed
		: EPlayCheckCaptureTiming::Dilation;
	Stills = Defaults.Stills == EPlayCheckBurstStills::Sheets ? EPlayCheckCaptureStills::Sheets
		: Defaults.Stills == EPlayCheckBurstStills::None ? EPlayCheckCaptureStills::None
		: EPlayCheckCaptureStills::Auto;
	PRAGMA_RESTORE_UNREACHABLE_CODE_WARNINGS

	FixedFps = Defaults.FixedFps;
	Slomo = Defaults.SlomoFactor;
	Every = Defaults.IntervalRenderFrames;
	RecordFps = Defaults.RecordFps;
	BitrateKbps = Defaults.BitrateKbps;
	SampleEvery = Defaults.SampleEveryEncodedFrames;
	SheetCols = Defaults.SheetGridCols;
	SheetRows = Defaults.SheetGridRows;
	TileWidth = Defaults.TileWidth;
	TileHeight = Defaults.TileHeight;
	OverviewTiles = Defaults.OverviewTileCount;
	OverviewTileHeight = Defaults.OverviewTileHeight;
	OverviewCols = Defaults.OverviewGridCols;
	PlaybackFps = Defaults.PlaybackFpsRequested;
	WarmupFrames = Defaults.WarmupFrames;
	bSettleLighting = Defaults.bSettleLighting;
	Resolution = Defaults.Resolution;
	bShowUI = Defaults.bShowUI;
	bTimecode = Defaults.bTimecode;
	TimecodeScale = Defaults.TimecodeScale;
	bCameraTelemetry = Defaults.bCameraTelemetry;
	bInputData = Defaults.bInputData;
	bInputBurnIn = Defaults.bInputBurnIn;
	Players = Defaults.Players;
}

bool FPlayCheckCaptureOptions::ToBurstOptions(FPlayCheckBurstOptions& OutOptions, FString& OutError) const
{
	OutError.Reset();

	// A lower bound for every value the engine would otherwise clamp. A clamped value is one the
	// caller did not ask for, and manifest.json publishes several of these fields verbatim, so a
	// silent clamp would make the record disagree with the run.
	const auto RequireAtLeast = [&OutError](const TCHAR* const Name, const int32 Value, const int32 Minimum)
	{
		if (OutError.IsEmpty() && Value < Minimum)
		{
			OutError = FString::Printf(TEXT("%s must be at least %d, got %d"), Name, Minimum, Value);
		}
	};
	const auto RequireWithin = [&OutError](const TCHAR* const Name, const int32 Value, const int32 Minimum,
		const int32 Maximum)
	{
		if (OutError.IsEmpty() && (Value < Minimum || Value > Maximum))
		{
			OutError = FString::Printf(TEXT("%s must be %d..%d, got %d"), Name, Minimum, Maximum, Value);
		}
	};

	// A not-a-number passes every comparison below it, and a NaN window never satisfies its expiry.
	if (!FMath::IsFinite(Seconds) || Seconds < 0.0f)
	{
		OutError = FString::Printf(
			TEXT("seconds must be 0 (open-ended, end it with StopCapture) or a finite positive number, got %f"), Seconds);
	}
	if (OutError.IsEmpty() && (!FMath::IsFinite(Slomo) || Slomo <= 0.0f))
	{
		OutError = FString::Printf(TEXT("slomo must be a finite positive time dilation, got %f"), Slomo);
	}
	// Pacing, once set, is the whole choice: WorldTime is the Fixed path and Realtime the Realtime path, each at Fps.
	const bool bPaced = Pacing.IsSet();
	const EPlayCheckCaptureTiming PathTiming = !bPaced ? Timing
		: Pacing.GetValue() == EPlayCheckCapturePacing::WorldTime ? EPlayCheckCaptureTiming::Fixed : EPlayCheckCaptureTiming::Realtime;
	const int32 PathFixedFps = bPaced ? Fps : FixedFps;
	const int32 PathRecordFps = bPaced ? Fps : RecordFps;
	RequireWithin(bPaced ? TEXT("fps") : TEXT("fixed_fps"), PathFixedFps, 1, FPlayCheckBurstOptions::MaxFps);
	RequireWithin(TEXT("every"), Every, 1, FPlayCheckBurstOptions::MaxIntervalRenderFrames);
	RequireWithin(bPaced ? TEXT("fps") : TEXT("record_fps"), PathRecordFps, 1, FPlayCheckBurstOptions::MaxFps);
	RequireWithin(TEXT("bitrate_kbps"), BitrateKbps, 1000, FPlayCheckBurstOptions::MaxBitrateKbps);
	RequireAtLeast(TEXT("sample_every"), SampleEvery, 1);
	// The composer's sheet buffers are TArray<FColor> indexed by int32. Each dimension is bounded on
	// its own so no product of two wraps, and the two budgets below refuse the combinations whose
	// sheet would not fit -- the composer asserts that, and reaching the assert would crash the
	// process after the whole capture was filmed.
	RequireWithin(TEXT("sheet_cols"), SheetCols, 1, FPlayCheckBurstOptions::MaxSheetGridDimension);
	RequireWithin(TEXT("sheet_rows"), SheetRows, 1, FPlayCheckBurstOptions::MaxSheetGridDimension);
	RequireWithin(TEXT("tile_width"), TileWidth, 1, FPlayCheckBurstOptions::MaxTileDimension);
	RequireWithin(TEXT("tile_height"), TileHeight, 1, FPlayCheckBurstOptions::MaxTileDimension);
	RequireWithin(TEXT("overview_tiles"), OverviewTiles, 0, FPlayCheckBurstOptions::MaxOverviewTileCount);
	RequireWithin(TEXT("overview_tile_height"), OverviewTileHeight, 1, FPlayCheckBurstOptions::MaxOverviewTileHeight);
	RequireWithin(TEXT("overview_cols"), OverviewCols, 1, FPlayCheckBurstOptions::MaxOverviewGridCols);
	RequireWithin(TEXT("playback_fps"), PlaybackFps, 0, FPlayCheckBurstOptions::MaxFps);
	RequireAtLeast(TEXT("warmup_frames"), WarmupFrames, 0);
	RequireWithin(TEXT("timecode_scale"), TimecodeScale, 1, 16);
	// A Fixed window becomes a frame count, which must fit the int32 it is counted in.
	if (OutError.IsEmpty() && PathTiming == EPlayCheckCaptureTiming::Fixed
		&& static_cast<double>(Seconds) * PathFixedFps > static_cast<double>(MAX_int32))
	{
		OutError = FString::Printf(
			TEXT("seconds x %s (%f x %d) is more frames than a fixed capture can count -- shorten the window, or use seconds=0 and stop it"),
			bPaced ? TEXT("fps") : TEXT("fixed_fps"), Seconds, PathFixedFps);
	}
	// 0,0 asks for each viewport as it is, which is what show_ui films too, so only a size is refused beside it.
	if (OutError.IsEmpty() && Resolution.IsSet() && Resolution.GetValue() != FIntPoint::ZeroValue)
	{
		const FIntPoint RequestedResolution = Resolution.GetValue();
		if (bShowUI)
		{
			OutError = TEXT("resolution cannot be combined with show_ui: show_ui films the viewport as shown, UI included, at its on-screen size, while a resolution frame holds the 3D view and HUD canvas only -- drop one of them");
		}
		else if (RequestedResolution.X % 2 != 0 || RequestedResolution.Y % 2 != 0
			|| RequestedResolution.X < FPlayCheckBurstOptions::MinResolutionX || RequestedResolution.X > FPlayCheckBurstOptions::MaxResolutionX
			|| RequestedResolution.Y < FPlayCheckBurstOptions::MinResolutionY || RequestedResolution.Y > FPlayCheckBurstOptions::MaxResolutionY)
		{
			OutError = FString::Printf(
				TEXT("resolution must be 0,0 (the viewport's own size) or even values with %d <= x <= %d and %d <= y <= %d, got %dx%d"),
				FPlayCheckBurstOptions::MinResolutionX, FPlayCheckBurstOptions::MaxResolutionX,
				FPlayCheckBurstOptions::MinResolutionY, FPlayCheckBurstOptions::MaxResolutionY,
				RequestedResolution.X, RequestedResolution.Y);
		}
	}
	if (!OutError.IsEmpty())
	{
		return false;
	}

	// A fitted dense tile never exceeds its box, so the box is the dense sheet's worst case.
	const int64 DenseSheetPixels = static_cast<int64>(SheetCols) * TileWidth * static_cast<int64>(SheetRows) * TileHeight;
	if (DenseSheetPixels > MAX_int32)
	{
		OutError = FString::Printf(
			TEXT("sheet_cols x tile_width by sheet_rows x tile_height (%d x %d by %d x %d) is a %lld-pixel contact sheet, more than the %d one sheet can index -- lower the grid or the tile box"),
			SheetCols, TileWidth, SheetRows, TileHeight, DenseSheetPixels, MAX_int32);
		return false;
	}

	// The overview's tile width follows the source aspect, so its worst case is taken at the widest
	// source the bounds budget for; the composer refuses by name an overview of a wider one.
	if (OverviewTiles > 0)
	{
		// The composer lays out no more columns than it has tiles.
		const int64 ComposedOverviewCols = FMath::Min(OverviewCols, OverviewTiles);
		const int64 OverviewRows = FMath::DivideAndRoundUp(static_cast<int64>(OverviewTiles), ComposedOverviewCols);
		const int64 WidestOverviewTileWidth =
			static_cast<int64>(OverviewTileHeight) * FPlayCheckBurstOptions::MaxCheckedOverviewSourceAspect;
		const int64 OverviewSheetPixels =
			ComposedOverviewCols * WidestOverviewTileWidth * OverviewRows * OverviewTileHeight;
		if (OverviewSheetPixels > MAX_int32)
		{
			OutError = FString::Printf(
				TEXT("overview_tiles=%d at overview_tile_height=%d in overview_cols=%d can compose a %lld-pixel overview (for a source up to %d:1), more than the %d one sheet can index -- lower overview_tiles, overview_tile_height or overview_cols"),
				OverviewTiles, OverviewTileHeight, OverviewCols, OverviewSheetPixels,
				FPlayCheckBurstOptions::MaxCheckedOverviewSourceAspect, MAX_int32);
			return false;
		}
	}

	OutOptions = FPlayCheckBurstOptions();
	OutOptions.Label = Label;
	OutOptions.bFixedTimestep = PathTiming == EPlayCheckCaptureTiming::Fixed;
	OutOptions.bRealtime = PathTiming == EPlayCheckCaptureTiming::Realtime;
	OutOptions.bDeprecatedTiming = bDeprecatedTiming && !bPaced;
	OutOptions.FixedFps = PathFixedFps;
	// Under Fixed timing every tick advances the world exactly 1/FixedFps, so a seconds window is a
	// whole number of ticks, and with `every` a whole number of captured frames. Counted, not timed,
	// so the frame count is exact rather than whatever a float countdown's residue leaves.
	if (OutOptions.bFixedTimestep && Seconds > 0.0f)
	{
		// In int64: the check above lets the window reach MAX_int32 ticks, and rounding up adds Every - 1.
		const int64 WindowTicks = FMath::Max<int64>(1, FMath::RoundToInt64(static_cast<double>(Seconds) * PathFixedFps));
		OutOptions.StopAfterFrames = static_cast<int32>(FMath::DivideAndRoundUp<int64>(WindowTicks, Every));
	}
	OutOptions.SlomoFactor = Slomo;
	OutOptions.IntervalRenderFrames = Every;
	OutOptions.RecordFps = PathRecordFps;
	OutOptions.BitrateKbps = BitrateKbps;
	OutOptions.SampleEveryEncodedFrames = SampleEvery;
	OutOptions.Stills = Stills == EPlayCheckCaptureStills::Sheets ? EPlayCheckBurstStills::Sheets
		: Stills == EPlayCheckCaptureStills::None ? EPlayCheckBurstStills::None
		: EPlayCheckBurstStills::Auto;
	OutOptions.SheetGridCols = SheetCols;
	OutOptions.SheetGridRows = SheetRows;
	OutOptions.TileWidth = TileWidth;
	OutOptions.TileHeight = TileHeight;
	OutOptions.OverviewTileCount = OverviewTiles;
	OutOptions.OverviewTileHeight = OverviewTileHeight;
	OutOptions.OverviewGridCols = OverviewCols;
	OutOptions.PlaybackFpsRequested = PlaybackFps;
	OutOptions.WarmupFrames = WarmupFrames;
	OutOptions.bSettleLighting = bSettleLighting;
	OutOptions.Resolution = Resolution;
	OutOptions.bShowUI = bShowUI;
	OutOptions.bTimecode = bTimecode;
	OutOptions.TimecodeScale = TimecodeScale;
	OutOptions.bCameraTelemetry = bCameraTelemetry;
	OutOptions.bInputData = bInputData;
	OutOptions.bInputBurnIn = bInputBurnIn;
	// Resolved, deduplicated and refused by number in the capture engine's Begin, which is the one place
	// that sees the live players.
	OutOptions.Players = Players;
	return true;
}

FPlayCheckCaptureResult FPlayCheckCaptureResult::FromBurstResult(const FPlayCheckBurstResult& BurstResult)
{
	// The engine builds run paths from FPaths::ProjectSavedDir(), which is relative to the binary
	// directory in an editor process, while a backfill's are absolute -- so the same run came back
	// under two spellings. Every published path is made absolute; an empty one stays empty rather
	// than becoming the base directory.
	const auto ToFullPath = [](const FString& Path)
	{
		return Path.IsEmpty() ? Path : FPaths::ConvertRelativePathToFull(Path);
	};

	FPlayCheckCaptureResult Result;
	Result.RunToken = static_cast<int64>(BurstResult.RunToken);
	Result.bSuccess = BurstResult.bSuccess;
	Result.FailureReason = BurstResult.FailureReason;
	Result.FailureCause = BurstResult.FailureCause;
	Result.bLightingRecipeSuppressed = BurstResult.bLightingRecipeSuppressed;
	Result.Tag = BurstResult.Tag;
	Result.RunTimestamp = BurstResult.RunTimestamp;
	Result.RunDirectory = ToFullPath(BurstResult.OutputDirectory);
	Result.ManifestPath = ToFullPath(BurstResult.ManifestPath);
	Result.OverviewSheetPath = ToFullPath(BurstResult.OverviewSheetPath);
	for (const FString& SheetPath : BurstResult.ContactSheetPaths)
	{
		Result.ContactSheetPaths.Add(ToFullPath(SheetPath));
	}
	Result.Mp4Path = ToFullPath(BurstResult.Mp4Path);
	Result.Mp4MissingPlayers = BurstResult.Mp4MissingPlayers;
	Result.Mp4FramesPath = ToFullPath(BurstResult.Mp4FramesPath);
	Result.Mp4Status = BurstResult.Mp4Status;
	Result.Mp4CodecUsed = BurstResult.Mp4CodecUsed;
	Result.Mp4Error = BurstResult.Mp4Error;
	Result.FrameCount = BurstResult.FrameCount;
	Result.MissingFrameCount = BurstResult.MissingFrameCount;
	Result.MissingFrameReasons = BurstResult.MissingFrameReasons;
	Result.PlaybackFpsRequested = BurstResult.PlaybackFpsRequested;
	Result.PlaybackFpsUsed = BurstResult.PlaybackFpsUsed;
	Result.LogErrorCount = BurstResult.LogErrorCount;
	Result.LogWarningCount = BurstResult.LogWarningCount;
	Result.LogScriptErrorCount = BurstResult.LogScriptErrorCount;
	for (const UE::PlayCheckScene::FLogMessageCount& Message : BurstResult.LogTopMessages)
	{
		FPlayCheckCaptureLogMessage& Published = Result.LogTopMessages.AddDefaulted_GetRef();
		Published.Category = Message.Category;
		Published.Verbosity = Message.Verbosity;
		Published.Message = Message.Message;
		Published.CallStack = Message.CallStack;
		Published.Count = Message.Count;
	}
	for (const FPlayCheckBurstClientResult& BurstClient : BurstResult.Clients)
	{
		FPlayCheckCaptureClientResult& Client = Result.Clients.AddDefaulted_GetRef();
		Client.Player = BurstClient.Player;
		Client.Directory = ToFullPath(BurstClient.OutputDirectory);
		Client.ManifestPath = ToFullPath(BurstClient.ManifestPath);
		Client.OverviewSheetPath = ToFullPath(BurstClient.OverviewSheetPath);
		for (const FString& SheetPath : BurstClient.ContactSheetPaths)
		{
			Client.ContactSheetPaths.Add(ToFullPath(SheetPath));
		}
		Client.Mp4Path = ToFullPath(BurstClient.Mp4Path);
		Client.Mp4FramesPath = ToFullPath(BurstClient.Mp4FramesPath);
		Client.Mp4Status = BurstClient.Mp4Status;
		Client.Mp4Error = BurstClient.Mp4Error;
		Client.FailureCause = BurstClient.FailureCause;
		Client.FrameCount = BurstClient.FrameCount;
		Client.MissingFrameCount = BurstClient.MissingFrameCount;
		Client.MissingFrameReasons = BurstClient.MissingFrameReasons;
		Client.FramesNotDrawn = BurstClient.FramesNotDrawn;
		Client.FrameSize = BurstClient.FrameSize;
		Client.FrameSource = BurstClient.FrameSource;
		for (const FPlayCheckBurstShotEnd& BurstShotEnd : BurstClient.ShotsEnded)
		{
			FPlayCheckCaptureShotEnd& ShotEnd = Client.ShotsEnded.AddDefaulted_GetRef();
			ShotEnd.Reason = BurstShotEnd.End.Reason;
			ShotEnd.FirstFrameAfterPath = BurstShotEnd.FirstFrameAfter.IsEmpty()
				? FString()
				: ToFullPath(BurstClient.OutputDirectory / BurstShotEnd.FirstFrameAfter);
			ShotEnd.FirstMp4FrameAfter = BurstShotEnd.FirstMp4FrameAfter;
			ShotEnd.ShotFrames = BurstShotEnd.End.Progress.FramesElapsed;
			ShotEnd.ShotWorldSeconds = BurstShotEnd.End.Progress.ElapsedWorldSeconds;
		}
	}
	// One player's frames describe the run; several players' sizes are each in Clients, and only a source they share is the run's.
	if (Result.Clients.Num() == 1)
	{
		Result.FrameSize = Result.Clients[0].FrameSize;
		Result.FrameSource = Result.Clients[0].FrameSource;
	}
	else if (Result.Clients.Num() > 1)
	{
		const FString& FirstFrameSource = Result.Clients[0].FrameSource;
		const bool bSourcesAgree = Algo::AllOf(Result.Clients, [&FirstFrameSource](const FPlayCheckCaptureClientResult& Client)
		{
			return Client.FrameSource == FirstFrameSource;
		});
		Result.FrameSource = bSourcesAgree ? FirstFrameSource : FString();
	}
	Result.OtherPlayers = BurstResult.OtherPlayers;
	return Result;
}

FString FPlayCheckCaptureResult::DescribeFailure() const
{
	FString Text = FString::Printf(TEXT("capture '%s' (token %lld) failed: %s; mp4_status=%s; %d frames; manifest %s"),
		*Tag, RunToken, FailureReason.IsEmpty() ? TEXT("no reason recorded") : *FailureReason, *Mp4Status, FrameCount, *ManifestPath);
	if (!FailureCause.IsEmpty())
	{
		Text += TEXT("; cause: ") + FailureCause;
	}
	return Text;
}
