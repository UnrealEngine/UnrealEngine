// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckCaptureToolset.h"
#include "PlayCheckModule.h"
#include "PlayCheckScreenshots.h"
#include "PlayCheckStills.h"
#include "PlayCheckToolsetErrors.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckCaptureToolset)

void FPlayCheckCaptureSettings::ApplyTo(FPlayCheckCaptureOptions& Options) const
{
	Options.Label = Label.Get(Options.Label);
	if (Pacing.IsSet())
	{
		Options.Pacing = Pacing;
	}
	Options.Fps = Fps.Get(Options.Fps);
	Options.Timing = Timing.Get(Options.Timing);
	Options.bDeprecatedTiming |= Timing.IsSet();
	Options.FixedFps = FixedFps.Get(Options.FixedFps);
	Options.Slomo = Slomo.Get(Options.Slomo);
	Options.Every = Every.Get(Options.Every);
	Options.RecordFps = RecordFps.Get(Options.RecordFps);
	Options.BitrateKbps = BitrateKbps.Get(Options.BitrateKbps);
	Options.SampleEvery = SampleEvery.Get(Options.SampleEvery);
	Options.Stills = Stills.Get(Options.Stills);
	Options.SheetCols = SheetCols.Get(Options.SheetCols);
	Options.SheetRows = SheetRows.Get(Options.SheetRows);
	Options.TileWidth = TileWidth.Get(Options.TileWidth);
	Options.TileHeight = TileHeight.Get(Options.TileHeight);
	Options.OverviewTiles = OverviewTiles.Get(Options.OverviewTiles);
	Options.OverviewTileHeight = OverviewTileHeight.Get(Options.OverviewTileHeight);
	Options.OverviewCols = OverviewCols.Get(Options.OverviewCols);
	Options.PlaybackFps = PlaybackFps.Get(Options.PlaybackFps);
	Options.WarmupFrames = WarmupFrames.Get(Options.WarmupFrames);
	Options.bSettleLighting = bSettleLighting.Get(Options.bSettleLighting);
	if (Resolution.IsSet())
	{
		Options.Resolution = Resolution;
	}
	Options.bShowUI = bShowUI.Get(Options.bShowUI);
	Options.bTimecode = bTimecode.Get(Options.bTimecode);
	Options.TimecodeScale = TimecodeScale.Get(Options.TimecodeScale);
	Options.bCameraTelemetry = bCameraTelemetry.Get(Options.bCameraTelemetry);
	Options.bInputData = bInputData.Get(Options.bInputData);
	Options.bInputBurnIn = bInputBurnIn.Get(Options.bInputBurnIn);
	Options.Players = Players.Get(Options.Players);
}

namespace UE::PlayCheckToolset
{
// File-local. A unity build compiles several toolset files as one translation unit, where an anonymous
// namespace no longer keeps them apart: a name here must not repeat one in another toolset file, and a
// helper two files need lives in PlayCheckToolsetErrors.
namespace
{
	// The longest edge GetCaptureImage returns. A 4K frame base64-encoded whole costs far more of an
	// agent's context than the detail it adds; contact sheets and 1440p frames fit.
	constexpr int32 MaxReturnedImageEdge = 2560;
	// The most pixels GetCaptureImage decodes. The full image is decoded on the game thread before it is
	// scaled, and the capture options allow a dense sheet of about 2 GB decoded; 64M pixels (an 8K
	// square) is 256 MB at 8 bits a channel, as every image PlayCheck writes is, and twice that for a
	// 16-bit PNG.
	constexpr int64 MaxDecodedImagePixels = 64LL * 1024 * 1024;

	FString GetCaptureRoot()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Capture"));
	}

	// Full, normalised path when Path is under the capture directory, else empty.
	FString ResolveUnderCaptureRoot(const FString& Path)
	{
		FString FullPath = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(FullPath);
		FPaths::CollapseRelativeDirectories(FullPath);
		return FPaths::IsUnderDirectory(FullPath, GetCaptureRoot()) ? FullPath : FString();
	}

	FString DescribeOutsideCaptureRoot(const TCHAR* const What, const FString& Path)
	{
		return FString::Printf(TEXT("%s %s is not under the capture directory %s"), What, *Path, *GetCaptureRoot());
	}

	// ResolveUnderCaptureRoot, raising the tool error when Path is outside.
	FString RequireUnderCaptureRoot(const TCHAR* const What, const FString& Path)
	{
		const FString FullPath = ResolveUnderCaptureRoot(Path);
		if (FullPath.IsEmpty())
		{
			RaiseToolError(DescribeOutsideCaptureRoot(What, Path));
		}
		return FullPath;
	}

	FPlayCheckCaptureOptions MakeCaptureOptions(const FString& Tag, const float Seconds, const TOptional<FPlayCheckCaptureSettings>& Settings)
	{
		FPlayCheckCaptureOptions Options;
		Options.Tag = Tag;
		Options.Seconds = Seconds;
		if (Settings.IsSet())
		{
			Settings->ApplyTo(Options);
		}
		return Options;
	}

	constexpr float MinScreenshotTimeoutSeconds = 0.1f;
	constexpr float MaxScreenshotTimeoutSeconds = 60.0f;

	const TCHAR* GetScreenshotSourceName(const EPlayCheckScreenshotSource Source)
	{
		switch (Source)
		{
		// A capture's FrameSource names for the same two sources.
		case EPlayCheckScreenshotSource::Viewport:     return TEXT("render_target");
		case EPlayCheckScreenshotSource::Window:       return TEXT("on_screen");
		case EPlayCheckScreenshotSource::RenderTarget: return TEXT("texture_render_target");
		}
		checkNoEntry();
		return TEXT("");
	}

	// Empty when a screenshot call's Tag and TimeoutSeconds are usable, else what is wrong with them.
	FString DescribeBadScreenshotCall(const FString& Tag, const float TimeoutSeconds)
	{
		if (Tag.IsEmpty())
		{
			return TEXT("Tag must not be empty.");
		}
		if (!FMath::IsFinite(TimeoutSeconds) || TimeoutSeconds < MinScreenshotTimeoutSeconds || TimeoutSeconds > MaxScreenshotTimeoutSeconds)
		{
			return FString::Printf(TEXT("TimeoutSeconds must be in [%g, %g], got %g."), MinScreenshotTimeoutSeconds, MaxScreenshotTimeoutSeconds, TimeoutSeconds);
		}
		return FString();
	}

	// <capture root>/_screenshots/<Tag>_<Subject>_<pid>_<time>_<n>.png. <time> is this process's first screenshot and n
	// counts a tag's screenshots of one subject from 001, so they share a stem and read as consecutive frames. The process
	// id keeps two editors on one project apart.
	FString MakeScreenshotPath(const FString& Tag, const FString& Subject)
	{
		static const FString Process = FString::Printf(TEXT("%u_%s"), FPlatformProcess::GetCurrentProcessId(), *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")));
		static TMap<FString, int32> Numbers;
		const FString Name = FPaths::MakeValidFileName(Tag, TEXT('_')) + TEXT("_") + FPaths::MakeValidFileName(Subject, TEXT('_'));
		return GetCaptureRoot() / TEXT("_screenshots") / FString::Printf(TEXT("%s_%s_%03d.png"), *Name, *Process, ++Numbers.FindOrAdd(Name));
	}

	// One call's screenshots: the awaitable completes once the last of them has.
	struct FScreenshotBatch
	{
		TStrongObjectPtr<UPlayCheckScreenshotAsyncResult> Result;
		const TCHAR* ToolName = TEXT("");
		TArray<FPlayCheckScreenshotInfo> Infos;
		TArray<FString> Errors;
		int32 Remaining = 0;

		static FString DescribeSubject(const FPlayCheckScreenshotInfo& Info)
		{
			return Info.Player != INDEX_NONE ? FString::Printf(TEXT("player %d"), Info.Player) : Info.RenderTarget;
		}

		void Complete() const
		{
			TArray<FString> Failed;
			TArray<FString> Written;
			for (int32 Index = 0; Index < Infos.Num(); ++Index)
			{
				if (Errors[Index].IsEmpty())
				{
					Written.Add(FString::Printf(TEXT("%s -> %s"), *DescribeSubject(Infos[Index]), *Infos[Index].PngPath));
				}
				else
				{
					Failed.Add(FString::Printf(TEXT("%s (%s): %s"), *DescribeSubject(Infos[Index]), *Infos[Index].Source, *Errors[Index]));
				}
			}
			if (Failed.IsEmpty())
			{
				FPlayCheckScreenshotResult Value;
				Value.Screenshots = Infos;
				Result->SetValue(Value);
				return;
			}
			Result->SetError(FString::Printf(TEXT("%s: %s%s%s"), ToolName, *FString::Join(Failed, TEXT("; ")),
				Written.IsEmpty() ? TEXT("") : TEXT(" -- written: "), *FString::Join(Written, TEXT(", "))));
		}
	};

	FPlayCheckRecordingInfo MakeRecordingInfo(const FPlayCheckStillsSource& Source)
	{
		FPlayCheckRecordingInfo Info;
		Info.Mp4Path = Source.Mp4Path;
		Info.Player = Source.Player;
		Info.TimingMode = Source.TimingMode;
		Info.Mp4FrameCount = Source.Mp4FrameCount;
		Info.Mp4DurationSeconds = Source.Mp4DurationSeconds;
		Info.FrameSize = Source.FrameSize;
		Info.PixelFormat = Source.PixelFormat;
		Info.RowSource = Source.RowSource;
		Info.bNoManifest = Source.bNoManifest;
		Info.Note = Source.Note;
		return Info;
	}

	TArray<FPlayCheckStillInfo> MakeStillInfos(const TArray<FPlayCheckStill>& Stills)
	{
		TArray<FPlayCheckStillInfo> Infos;
		Infos.Reserve(Stills.Num());
		for (const FPlayCheckStill& Still : Stills)
		{
			FPlayCheckStillInfo& Info = Infos.AddDefaulted_GetRef();
			Info.Mp4Frame = Still.Mp4Frame;
			Info.Mp4TimeSeconds = Still.Mp4TimeSeconds;
			Info.PngPath = Still.PngPath;
			Info.EngineFrame = Still.EngineFrame;
			Info.WallClockTime = Still.WallClockSeconds;
			Info.WorldElapsedTime = Still.WorldElapsedTime;
			Info.WorldTickCounter = Still.WorldTickCounter;
			Info.WorldTimeSeconds = Still.WorldTimeSeconds;
			Info.RunFrameFile = Still.RunFrameFile;
			Info.Row = Still.RowJson;
		}
		return Infos;
	}

	// A negative seconds argument leaves that end of a range to the recording.
	TOptional<double> MakeRangeEnd(const double Seconds)
	{
		return Seconds < 0.0 ? TOptional<double>() : TOptional<double>(Seconds);
	}

	// Asks for every request; Infos[k] describes Requests[k] and takes its outcome.
	void RequestScreenshots(UPlayCheckScreenshotAsyncResult& Result, const TCHAR* const ToolName, const TArray<FPlayCheckScreenshotRequest>& Requests,
		TArray<FPlayCheckScreenshotInfo>&& Infos)
	{
		check(Requests.Num() == Infos.Num() && !Requests.IsEmpty());
		const TSharedRef<FScreenshotBatch> Batch = MakeShared<FScreenshotBatch>();
		Batch->Result.Reset(&Result);
		Batch->ToolName = ToolName;
		Batch->Infos = MoveTemp(Infos);
		Batch->Errors.SetNum(Requests.Num());
		Batch->Remaining = Requests.Num();
		FPlayCheckScreenshots& Screenshots = FPlayCheckModule::GetScreenshots();
		for (int32 Index = 0; Index < Requests.Num(); ++Index)
		{
			// On the game thread, from the service's tick, or at once for a request it refuses.
			Screenshots.Request(Requests[Index]).Next([Batch, Index](FPlayCheckScreenshot Shot)
			{
				FPlayCheckScreenshotInfo& Info = Batch->Infos[Index];
				Info.Size = Shot.Size;
				Info.EngineFrame = Shot.EngineFrame;
				Info.WallClockTime = Shot.WallClockSeconds;
				Info.WorldElapsedTime = Shot.WorldElapsedTime;
				Info.WorldTickCounter = Shot.WorldTickCounter;
				Info.WorldTimeSeconds = Shot.WorldTimeSeconds;
				Batch->Errors[Index] = MoveTemp(Shot.Error);
				if (--Batch->Remaining == 0)
				{
					Batch->Complete();
				}
			});
		}
	}
}
}

UPlayCheckCaptureAsyncResult* UPlayCheckCaptureToolset::Capture(const FString& Tag, const float Seconds, const TOptional<FPlayCheckCaptureSettings>& Settings)
{
	UE_LOGF(LogPlayCheckToolset, Log, "Capture: tag=%ls seconds=%.2f", *Tag, Seconds);
	return UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem()->CaptureAsync(UE::PlayCheckToolset::MakeCaptureOptions(Tag, Seconds, Settings));
}

int64 UPlayCheckCaptureToolset::StartCapture(const FString& Tag, const float Seconds, const TOptional<FPlayCheckCaptureSettings>& Settings)
{
	FString Error;
	const int64 RunToken = UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem()->StartCapture(
		UE::PlayCheckToolset::MakeCaptureOptions(Tag, Seconds, Settings), Error);
	if (RunToken == 0)
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("capture '%s' was not started: %s"), *Tag, *Error));
	}
	return RunToken;
}

bool UPlayCheckCaptureToolset::StopCapture()
{
	return UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem()->StopCapture();
}

UPlayCheckCaptureAsyncResult* UPlayCheckCaptureToolset::WaitForCapture(const int64 RunToken)
{
	return UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem()->WaitForCaptureAsync(RunToken);
}

FPlayCheckCaptureStatus UPlayCheckCaptureToolset::GetCaptureStatus()
{
	const UPlayCheckCaptureSubsystem* const Subsystem = UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem();
	FPlayCheckCaptureStatus Status;
	Status.State = Subsystem->GetCaptureState();
	Status.ActiveRunToken = static_cast<int64>(FPlayCheckModule::Get().GetActiveRunToken());
	Status.LastResult = Subsystem->GetLastResult();
	return Status;
}

UPlayCheckCaptureAsyncResult* UPlayCheckCaptureToolset::Postprocess(const FString& RunDirectory, const TOptional<FPlayCheckCaptureSettings>& Settings)
{
	// The checked path is the one passed on, so nothing downstream can resolve the caller's string
	// against another base and open a directory that never passed the check.
	const FString FullRunDirectory = UE::PlayCheckToolset::ResolveUnderCaptureRoot(RunDirectory);
	if (FullRunDirectory.IsEmpty())
	{
		UPlayCheckCaptureAsyncResult* const Refused = NewObject<UPlayCheckCaptureAsyncResult>();
		Refused->SetError(UE::PlayCheckToolset::DescribeOutsideCaptureRoot(TEXT("RunDirectory"), RunDirectory));
		return Refused;
	}
	FPlayCheckCaptureOptions Options;
	if (Settings.IsSet())
	{
		Settings->ApplyTo(Options);
	}
	return UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem()->PostprocessAsync(FullRunDirectory, Options);
}

FPlayCheckComposeCapturesResult UPlayCheckCaptureToolset::ComposeCaptures(const TArray<FString>& Inputs, const bool bSideBySide, const FString& OutputPath)
{
	// As Postprocess: the checked full paths are the ones passed on.
	FString FullOutputPath;
	if (!OutputPath.IsEmpty())
	{
		FullOutputPath = UE::PlayCheckToolset::RequireUnderCaptureRoot(TEXT("OutputPath"), OutputPath);
		if (FullOutputPath.IsEmpty())
		{
			return FPlayCheckComposeCapturesResult();
		}
		if (!FPaths::GetExtension(FullOutputPath).Equals(TEXT("mp4"), ESearchCase::IgnoreCase))
		{
			UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("OutputPath %s must be an .mp4"), *OutputPath));
			return FPlayCheckComposeCapturesResult();
		}
	}
	TArray<FString> FullInputs;
	for (const FString& Input : Inputs)
	{
		const FString FullInput = UE::PlayCheckToolset::RequireUnderCaptureRoot(TEXT("Input"), Input);
		if (FullInput.IsEmpty())
		{
			return FPlayCheckComposeCapturesResult();
		}
		FullInputs.Add(FullInput);
	}
	FPlayCheckComposeCapturesResult Result = UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem()->ComposeCaptures(FullInputs, bSideBySide, FullOutputPath);
	if (!Result.bSuccess)
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("compose failed (%s): %s"), *Result.Status, *Result.FailureReason));
	}
	return Result;
}

UPlayCheckScreenshotAsyncResult* UPlayCheckCaptureToolset::Screenshot(const FString& Tag, const TOptional<TArray<int32>>& Players, const bool bShowUI,
	const float TimeoutSeconds)
{
	UPlayCheckScreenshotAsyncResult* const Result = NewObject<UPlayCheckScreenshotAsyncResult>();
	FString Error = UE::PlayCheckToolset::DescribeBadScreenshotCall(Tag, TimeoutSeconds);
	if (!Error.IsEmpty())
	{
		Result->SetError(FString::Printf(TEXT("Screenshot: %s"), *Error));
		return Result;
	}
	// Every player is checked before any is asked for, so a refusal takes no screenshot.
	const TConstArrayView<int32> Selector = Players.IsSet() ? TConstArrayView<int32>(Players.GetValue()) : TConstArrayView<int32>();
	TArray<FPlayCheckPlayer> Resolved;
	if (!UE::PlayCheck::ResolvePlayers(Selector, Resolved, Error))
	{
		Result->SetError(FString::Printf(TEXT("Screenshot: %s"), *Error));
		return Result;
	}
	if (Resolved.IsEmpty())
	{
		Result->SetError(TEXT("Screenshot: nothing is playing -- start Play In Editor or a -game session first."));
		return Result;
	}
	const EPlayCheckScreenshotSource Source = bShowUI ? EPlayCheckScreenshotSource::Window : EPlayCheckScreenshotSource::Viewport;
	// Before any file is named: a refused call uses up no number.
	for (const FPlayCheckPlayer& Player : Resolved)
	{
		if (!Player.HasViewport())
		{
			Result->SetError(Player.Role == EPlayCheckPlayerRole::DedicatedServer
				? FString::Printf(TEXT("Screenshot: player %d is the dedicated server and has no viewport -- name a client instead. No screenshot was taken."), Player.Number)
				: FString::Printf(TEXT("Screenshot: player %d has no viewport (%s). No screenshot was taken."), Player.Number, *UE::PlayCheck::DescribePlayer(Player)));
			return Result;
		}
	}
	TArray<FPlayCheckScreenshotRequest> Requests;
	TArray<FPlayCheckScreenshotInfo> Infos;
	for (const FPlayCheckPlayer& Player : Resolved)
	{
		FPlayCheckScreenshotRequest& Request = Requests.AddDefaulted_GetRef();
		Request.Source = Source;
		Request.ViewportClient = Player.ViewportClient;
		Request.TimeoutSeconds = TimeoutSeconds;
		Request.PngPath = UE::PlayCheckToolset::MakeScreenshotPath(Tag, FString::Printf(TEXT("player%d%s"), Player.Number, bShowUI ? TEXT("_ui") : TEXT("")));
		FPlayCheckScreenshotInfo& Info = Infos.AddDefaulted_GetRef();
		Info.Player = Player.Number;
		Info.Source = UE::PlayCheckToolset::GetScreenshotSourceName(Source);
		Info.PngPath = Request.PngPath;
	}
	UE_LOGF(LogPlayCheckToolset, Log, "Screenshot: tag=%ls players=%d show_ui=%d timeout=%.1f", *Tag, Requests.Num(), bShowUI ? 1 : 0, TimeoutSeconds);
	UE::PlayCheckToolset::RequestScreenshots(*Result, TEXT("Screenshot"), Requests, MoveTemp(Infos));
	return Result;
}

UPlayCheckScreenshotAsyncResult* UPlayCheckCaptureToolset::ScreenshotRenderTarget(const FString& Tag, const FString& RenderTarget, const float TimeoutSeconds)
{
	UPlayCheckScreenshotAsyncResult* const Result = NewObject<UPlayCheckScreenshotAsyncResult>();
	const FString Error = UE::PlayCheckToolset::DescribeBadScreenshotCall(Tag, TimeoutSeconds);
	if (!Error.IsEmpty())
	{
		Result->SetError(FString::Printf(TEXT("ScreenshotRenderTarget: %s"), *Error));
		return Result;
	}
	// Loaded objects only: nothing renders into an unloaded target, and a load would stall the frame this tool spares.
	UObject* const Found = RenderTarget.IsEmpty() ? nullptr : StaticFindObject(UObject::StaticClass(), nullptr, *RenderTarget);
	UTextureRenderTarget2D* const Target = Cast<UTextureRenderTarget2D>(Found);
	if (Target == nullptr)
	{
		Result->SetError(Found != nullptr
			? FString::Printf(TEXT("ScreenshotRenderTarget: %s is a %s, not a UTextureRenderTarget2D."), *RenderTarget, *Found->GetClass()->GetName())
			: FString::Printf(TEXT("ScreenshotRenderTarget: no loaded object has the path '%s' -- pass the object path of a loaded UTextureRenderTarget2D, e.g. /Game/UI/RT_Minimap.RT_Minimap."), *RenderTarget));
		return Result;
	}
	TArray<FPlayCheckScreenshotRequest> Requests;
	FPlayCheckScreenshotRequest& Request = Requests.AddDefaulted_GetRef();
	Request.Source = EPlayCheckScreenshotSource::RenderTarget;
	Request.RenderTarget = Target;
	Request.ClockWorld = UE::PlayCheck::ResolveDefaultPlayWorld();
	Request.TimeoutSeconds = TimeoutSeconds;
	Request.PngPath = UE::PlayCheckToolset::MakeScreenshotPath(Tag, Target->GetName());
	TArray<FPlayCheckScreenshotInfo> Infos;
	FPlayCheckScreenshotInfo& Info = Infos.AddDefaulted_GetRef();
	Info.Source = UE::PlayCheckToolset::GetScreenshotSourceName(Request.Source);
	Info.RenderTarget = Target->GetPathName();
	Info.PngPath = Request.PngPath;
	UE_LOGF(LogPlayCheckToolset, Log, "ScreenshotRenderTarget: tag=%ls target=%ls %dx%d timeout=%.1f", *Tag, *Info.RenderTarget, Target->SizeX, Target->SizeY, TimeoutSeconds);
	UE::PlayCheckToolset::RequestScreenshots(*Result, TEXT("ScreenshotRenderTarget"), Requests, MoveTemp(Infos));
	return Result;
}

UPlayCheckStillsAsyncResult* UPlayCheckCaptureToolset::ExtractStills(const FString& Run, const int32 Player, const TOptional<TArray<int32>>& Frames,
	const TOptional<TArray<double>>& Times, const int32 Every, const double FromSeconds, const double ToSeconds)
{
	UPlayCheckStillsAsyncResult* const Result = NewObject<UPlayCheckStillsAsyncResult>();
	FPlayCheckStillsRequest Request;
	// As Postprocess: the checked full path is the one passed on.
	Request.Run = UE::PlayCheckToolset::ResolveUnderCaptureRoot(Run);
	if (Request.Run.IsEmpty())
	{
		Result->SetError(FString::Printf(TEXT("ExtractStills: %s"), *UE::PlayCheckToolset::DescribeOutsideCaptureRoot(TEXT("Run"), Run)));
		return Result;
	}
	Request.Player = Player < 0 ? INDEX_NONE : Player;
	Request.Selection.Frames = Frames.Get(TArray<int32>());
	Request.Selection.Times = Times.Get(TArray<double>());
	Request.Selection.Every = Every;
	Request.Selection.FromSeconds = UE::PlayCheckToolset::MakeRangeEnd(FromSeconds);
	Request.Selection.ToSeconds = UE::PlayCheckToolset::MakeRangeEnd(ToSeconds);
	UE_LOGF(LogPlayCheckToolset, Log, "ExtractStills: run=%ls player=%d frames=%d times=%d every=%d range=%g..%g", *Request.Run, Player,
		Request.Selection.Frames.Num(), Request.Selection.Times.Num(), Every, FromSeconds, ToSeconds);
	// On the game thread, from the service's tick, or at once for a request it refuses.
	FPlayCheckModule::GetStills().ExtractStills(Request).Next([Result = TStrongObjectPtr<UPlayCheckStillsAsyncResult>(Result)](FPlayCheckStillsResult Stills)
	{
		if (!Stills.Error.IsEmpty())
		{
			Result->SetError(FString::Printf(TEXT("ExtractStills: %s%s"), *Stills.Error, Stills.Stills.IsEmpty() ? TEXT("")
				: *FString::Printf(TEXT(" -- %d still(s) were written to %s before it"), Stills.Stills.Num(), *Stills.OutputDirectory)));
			return;
		}
		FPlayCheckExtractStillsResult Value;
		Value.Recording = UE::PlayCheckToolset::MakeRecordingInfo(Stills.Source);
		Value.OutputDirectory = Stills.OutputDirectory;
		Value.IndexPath = Stills.IndexPath;
		Value.Stills = UE::PlayCheckToolset::MakeStillInfos(Stills.Stills);
		Result->SetValue(Value);
	});
	return Result;
}

UPlayCheckContactSheetAsyncResult* UPlayCheckCaptureToolset::MakeContactSheet(const FString& Run, const int32 Player, const int32 Columns, const int32 Rows,
	const double FromSeconds, const double ToSeconds)
{
	UPlayCheckContactSheetAsyncResult* const Result = NewObject<UPlayCheckContactSheetAsyncResult>();
	FPlayCheckContactSheetRequest Request;
	Request.Run = UE::PlayCheckToolset::ResolveUnderCaptureRoot(Run);
	if (Request.Run.IsEmpty())
	{
		Result->SetError(FString::Printf(TEXT("MakeContactSheet: %s"), *UE::PlayCheckToolset::DescribeOutsideCaptureRoot(TEXT("Run"), Run)));
		return Result;
	}
	Request.Player = Player < 0 ? INDEX_NONE : Player;
	Request.Columns = Columns;
	Request.Rows = Rows;
	Request.FromSeconds = UE::PlayCheckToolset::MakeRangeEnd(FromSeconds);
	Request.ToSeconds = UE::PlayCheckToolset::MakeRangeEnd(ToSeconds);
	UE_LOGF(LogPlayCheckToolset, Log, "MakeContactSheet: run=%ls player=%d grid=%dx%d range=%g..%g", *Request.Run, Player, Columns, Rows,
		FromSeconds, ToSeconds);
	FPlayCheckModule::GetStills().MakeContactSheet(Request).Next([Result = TStrongObjectPtr<UPlayCheckContactSheetAsyncResult>(Result)](FPlayCheckContactSheetResult Sheet)
	{
		if (!Sheet.Error.IsEmpty())
		{
			Result->SetError(FString::Printf(TEXT("MakeContactSheet: %s"), *Sheet.Error));
			return;
		}
		FPlayCheckMakeContactSheetResult Value;
		Value.Recording = UE::PlayCheckToolset::MakeRecordingInfo(Sheet.Source);
		Value.PngPath = Sheet.PngPath;
		Value.IndexPath = Sheet.IndexPath;
		Value.Size = Sheet.Size;
		Value.Columns = Sheet.Columns;
		Value.Rows = Sheet.Rows;
		Value.TileSize = Sheet.TileSize;
		Value.Tiles = UE::PlayCheckToolset::MakeStillInfos(Sheet.Tiles);
		Result->SetValue(Value);
	});
	return Result;
}

FToolsetImage UPlayCheckCaptureToolset::GetCaptureImage(const FString& ImagePath)
{
	FToolsetImage Image;
	const FString FullPath = UE::PlayCheckToolset::RequireUnderCaptureRoot(TEXT("ImagePath"), ImagePath);
	if (FullPath.IsEmpty())
	{
		return Image;
	}
	const FString Extension = FPaths::GetExtension(FullPath).ToLower();
	if (Extension != TEXT("png") && Extension != TEXT("jpg") && Extension != TEXT("jpeg"))
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("%s is not a .png or .jpg image"), *ImagePath));
		return Image;
	}
	if (!IFileManager::Get().FileExists(*FullPath))
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("%s does not exist"), *FullPath));
		return Image;
	}
	// The size is read from the header before anything is decoded, so an image too large to decode is
	// refused by name rather than allocated.
	TArray64<uint8> Compressed;
	if (!FFileHelper::LoadFileToArray(Compressed, *FullPath))
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("%s could not be read"), *FullPath));
		return Image;
	}
	IImageWrapperModule& ImageWrapperModule = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	const EImageFormat Format = ImageWrapperModule.DetectImageFormat(Compressed.GetData(), Compressed.Num());
	const TSharedPtr<IImageWrapper> HeaderReader = Format != EImageFormat::Invalid ? ImageWrapperModule.CreateImageWrapper(Format) : nullptr;
	if (!HeaderReader.IsValid() || !HeaderReader->SetCompressed(Compressed.GetData(), Compressed.Num()))
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("%s could not be read as an image"), *FullPath));
		return Image;
	}
	const int64 HeaderPixels = HeaderReader->GetWidth() * HeaderReader->GetHeight();
	if (HeaderPixels > UE::PlayCheckToolset::MaxDecodedImagePixels)
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(
			TEXT("%s is %lldx%lld, %lld pixels, more than the %lld this tool decodes -- read the overview sheet, a frame, or a sheet composed with fewer or smaller tiles"),
			*FullPath, HeaderReader->GetWidth(), HeaderReader->GetHeight(), HeaderPixels, UE::PlayCheckToolset::MaxDecodedImagePixels));
		return Image;
	}

	// Decoded here rather than by FToolsetImage::SetFromFile, which takes PNG only, so a .jpg reads too
	// and an oversized frame is scaled down before it is base64-encoded into the reply.
	// Through FImageUtils rather than the reader above: IImageWrapper::GetRawImage is not exported from
	// its module, so the header is parsed twice.
	FImage Decoded;
	if (!FImageUtils::DecompressImage(Compressed.GetData(), Compressed.Num(), Decoded))
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("%s could not be read as an image"), *FullPath));
		return Image;
	}
	const int32 LongEdge = FMath::Max(Decoded.SizeX, Decoded.SizeY);
	FString Label = FPaths::GetCleanFilename(FullPath);
	if (LongEdge > UE::PlayCheckToolset::MaxReturnedImageEdge)
	{
		const double Scale = static_cast<double>(UE::PlayCheckToolset::MaxReturnedImageEdge) / LongEdge;
		const int32 ScaledX = FMath::Max(1, FMath::RoundToInt32(Decoded.SizeX * Scale));
		const int32 ScaledY = FMath::Max(1, FMath::RoundToInt32(Decoded.SizeY * Scale));
		Label += FString::Printf(TEXT(" (scaled from %dx%d to %dx%d)"), Decoded.SizeX, Decoded.SizeY, ScaledX, ScaledY);
		FImageCore::ResizeImageInPlace(Decoded, ScaledX, ScaledY);
	}
	if (!Image.SetFromImageView(Decoded, /*bForceOpaque=*/true))
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("%s decoded but could not be re-encoded for the reply"), *FullPath));
		return Image;
	}
	Image.Label = Label;
	UE_LOGF(LogPlayCheckToolset, Log, "GetCaptureImage: %ls -> %ls", *FullPath, *Label);
	return Image;
}
