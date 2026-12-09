// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFScreenshotOps.h"

#include "E2E/MTFOpMacros.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ModularTestScreenshot)

bool FMTFScreenshotResult::IsValid() const
{
	return ErrorText.IsEmpty() && !FilePath.IsEmpty();
}

MTF_DEFINE_CLIENT_OPERATION(UMTFScreenshotClientOps, FMTFScreenshotResult, CaptureScreenshot, const FString&, BaseName)

FMTFScreenshotResult UMTFScreenshotClientOps::CaptureScreenshot_Impl(const FString& BaseName)
{
	FMTFScreenshotResult Result;

	// NullRHI's read-back does not fail: it zero-fills the full pixel count, which would pass every
	// size check and yield an opaque black image that reads as a successful capture.
	if (!FApp::CanEverRender())
	{
		Result.ErrorText = TEXT("This role launched without a renderer, so it cannot capture");
		return Result;
	}

	UWorld* World = GetHandlerWorld();

	if (World == nullptr)
	{
		Result.ErrorText = TEXT("No world on this role");
		return Result;
	}

	UGameViewportClient* GameViewport = World->GetGameViewport();

	if (GameViewport == nullptr || GameViewport->Viewport == nullptr)
	{
		Result.ErrorText = TEXT("This role has no game viewport, so it cannot render");
		return Result;
	}

	FViewport* Viewport = GameViewport->Viewport;
	const FIntPoint Size = Viewport->GetSizeXY();

	if (Size.X <= 0 || Size.Y <= 0)
	{
		Result.ErrorText = FString::Printf(TEXT("Viewport has no area (%dx%d)"), Size.X, Size.Y);
		return Result;
	}

	TArray<FColor> Pixels;

	if (!Viewport->ReadPixels(Pixels, FReadSurfaceDataFlags(), FIntRect(0, 0, Size.X, Size.Y)))
	{
		Result.ErrorText = TEXT("Viewport read-back failed");
		return Result;
	}

	if (Pixels.Num() < Size.X * Size.Y)
	{
		Result.ErrorText = FString::Printf(TEXT("Viewport returned %d pixels, expected %d"), Pixels.Num(), Size.X * Size.Y);
		return Result;
	}

	// Read-back leaves alpha at whatever the scene wrote; PNG consumers expect it opaque.
	for (FColor& Pixel : Pixels)
	{
		Pixel.A = 255;
	}

	// The writer creates missing parent directories, so a name with path segments would escape the folder.
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir() / FPaths::GetCleanFilename(BaseName) + TEXT(".png"));
	const FImageView Image(Pixels.GetData(), Size.X, Size.Y);

	if (!FImageUtils::SaveImageByExtension(*Path, Image))
	{
		Result.ErrorText = FString::Printf(TEXT("Could not write %ls"), *Path);
		return Result;
	}

	Result.FilePath = Path;
	Result.Width = Size.X;
	Result.Height = Size.Y;

	return Result;
}
