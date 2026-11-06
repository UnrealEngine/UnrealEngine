// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckCaptureToolset.h"
#include "PlayCheckModule.h"
#include "PlayCheckToolsetErrors.h"
#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckCaptureToolset)

void FPlayCheckCaptureSettings::ApplyTo(FPlayCheckCaptureOptions& Options) const
{
	Options.Label = Label.Get(Options.Label);
	Options.Timing = Timing.Get(Options.Timing);
	Options.FixedFps = FixedFps.Get(Options.FixedFps);
	Options.Slomo = Slomo.Get(Options.Slomo);
	Options.Every = Every.Get(Options.Every);
	Options.RecordFps = RecordFps.Get(Options.RecordFps);
	Options.BitrateKbps = BitrateKbps.Get(Options.BitrateKbps);
	Options.SampleEvery = SampleEvery.Get(Options.SampleEvery);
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
