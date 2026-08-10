// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/DoodleEditorCaptureFunctions.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Containers/Ticker.h"
#include "DoodleEditorToolboxContext.h"
#include "DoodleLog.h"
#include "Editor/EditorEngine.h"
#include "Engine/Texture.h"
#include "Engine/TextureDefines.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/Zip.h"
#include "Modules/ModuleManager.h"
#include "SDoodleSlateCanvas.h"
#include "SEditorViewport.h"
#include "Slate/SceneViewport.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UnrealClient.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "DoodleEditorCaptureFunctions"

namespace UE::Doodle
{
namespace Private
{
namespace 
{

/** Retrieves the scene viewport from the viewport toolbar context */
TSharedPtr<FSceneViewport> GetSceneViewport(TNotNull<const UUnrealEdViewportToolbarContext*> InViewportContext)
{
	if (const TSharedPtr<SEditorViewport> EditorViewport = InViewportContext->Viewport.Pin())
	{
		return EditorViewport->GetSceneViewport();
	}
	return nullptr;
}

/** Retrieves the color data from the given canvas */
bool GetCanvasColorData(TArray<FColor>& OutColorData, TSharedRef<SSlateCanvas> InDrawCanvas, FIntPoint InSize)
{
	// Temporarily set the draw canvas to cinematic mode to not draw things like mouse cursor + selection outline
	const bool bWasCinematicMode = InDrawCanvas->IsCinematicMode();
	InDrawCanvas->SetCinematicMode(true);
	ON_SCOPE_EXIT
	{
		InDrawCanvas->SetCinematicMode(bWasCinematicMode);
	};

	FWidgetRenderer WidgetRenderer;
	if (UTextureRenderTarget2D* const CanvasTarget = WidgetRenderer.DrawWidget(InDrawCanvas, FVector2D(InSize.X, InSize.Y)))
	{
		FTextureRenderTargetResource* const CanvasResource = CanvasTarget->GameThread_GetRenderTargetResource();
		return CanvasResource && CanvasResource->ReadPixels(OutColorData);
	}
	return false;
}

/** Creates a UTexture asset from the given image */
bool CreateAsset(const FImageView& InImage, FString&& InCustomOutputPath, const FString& InFilename)
{
	FString PackageName;
	FString AssetName;

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();

	FString OutputPath;

	const bool bInvalidCustomPath = !InCustomOutputPath.IsEmpty() && !FPackageName::IsValidLongPackageName(InCustomOutputPath);
	if (InCustomOutputPath.IsEmpty() || bInvalidCustomPath)
	{
		OutputPath = FPackageName::FilenameToLongPackageName(FPaths::GameUserDeveloperDir() / TEXT("Doodles"));
		UE_CLOGF(bInvalidCustomPath, LogDoodle, Warning, "Doodle capture custom asset output path '%ls' is invalid. Falling back to default output path '%ls'"
			, *InCustomOutputPath
			, *OutputPath);
	}
	else
	{
		OutputPath = MoveTemp(InCustomOutputPath);
	}

	if (!ensure(!OutputPath.IsEmpty()))
	{
		UE_LOGF(LogDoodle, Error, "Doodle capture failed to find an output for Texture2D asset.");
		return false;
	}

	AssetTools.CreateUniqueAssetName(OutputPath / TEXT("T_") + InFilename, TEXT(""), PackageName, AssetName);
	if (PackageName.IsEmpty())
	{
		return false;
	}

	UPackage* const Package = CreatePackage(*PackageName);
	if (!Package)
	{
		UE_LOGF(LogDoodle, Error, "Doodle capture failed to create package '%ls' for Texture2D asset.", *PackageName);
		return false;
	}

	UTexture* const Texture = FImageUtils::CreateTexture(ETextureClass::TwoD, InImage, Package, AssetName, RF_Public | RF_Standalone);
	if (!Texture)
	{
		UE_LOGF(LogDoodle, Error, "Doodle capture failed to create Texture2D '%ls' in Package '%ls'", *AssetName, *Package->GetPathName());
		return false;
	}

	Package->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(Texture);

	UE_LOGF(LogDoodle, Log, "Doodle capture Texture2D created: %ls", *Texture->GetPathName());

	FNotificationInfo Info = FNotificationInfo(FText::Format(LOCTEXT("DoodleTexture2DSaved", "Created Doodle Capture Texture2D\n{0}"), FText::FromString(PackageName)));
	Info.ExpireDuration = 10.0f;
	Info.FadeInDuration = 0.2f;
	Info.FadeOutDuration = 1.0f;
	Info.bAllowThrottleWhenFrameRateIsLow = false;
	Info.Hyperlink = FSimpleDelegate::CreateLambda(
		[TextureWeak=TWeakObjectPtr<UTexture>(Texture)]
		{
			// Defer the browse to action so that it updates outside of slate events
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[TextureWeak](float)->bool
				{
					UTexture* const Texture = TextureWeak.Get();
					if (GEditor && Texture)
					{
						GEditor->SyncBrowserToObject(Texture);
					}
					return false; // execute one time
				}));
		});

	Info.HyperlinkText = LOCTEXT("BrowseToResultAsset", "Browse to Result");
	FSlateNotificationManager::Get().AddNotification(Info);
	return true;
}

/** Saves the color data as a PNG */
bool CreatePng(const FImageView& InImage, FString&& InCustomOutputPath, const FString& InFilename)
{
	const FString OutputDirectory = FPaths::ConvertRelativePathToFull(!InCustomOutputPath.IsEmpty()
		? MoveTemp(InCustomOutputPath)
		: FPaths::ProjectSavedDir() / TEXT("Doodles"));

	auto MakeFilename = [&OutputDirectory, &InFilename](int32 InSuffix)->FString
		{
			FString Suffix;
			if (InSuffix > 0)
			{
				Suffix += TEXT("_") + FString::FromInt(InSuffix);
			}
			return OutputDirectory / InFilename + MoveTemp(Suffix) + TEXT(".png");
		};

	FString Filename;
	{
		IFileManager& FileManager = IFileManager::Get();
		int32 Suffix = 0;
		do
		{
			Filename = MakeFilename(Suffix++);
		}
		while (FileManager.FileExists(*Filename) && Suffix < 8);
		// Skip trying to find a unique file and clobber if already generating too many files within the second
	}

	if (FImageUtils::SaveImageByExtension(*Filename, InImage))
	{
		UE_LOGF(LogDoodle, Log, "Doodle capture saved to %ls", *Filename);

		FNotificationInfo Info = FNotificationInfo(FText::Format(LOCTEXT("DoodleImageSaved", "Created Doodle Capture Image\n{0}"), FText::FromString(Filename)));
		Info.ExpireDuration = 10.0f;
		Info.FadeInDuration = 0.2f;
		Info.FadeOutDuration = 1.0f;
		Info.bAllowThrottleWhenFrameRateIsLow = false;
		Info.Hyperlink = FSimpleDelegate::CreateLambda(
			[OutputDirectory]
			{
				const FString HyperlinkTarget = TEXT("file:///") + OutputDirectory / TEXT("");
				FPlatformProcess::LaunchURL(*HyperlinkTarget, nullptr, nullptr);
			});

		Info.HyperlinkText = LOCTEXT("OpenOutputDirectory", "Open Output Directory");
		FSlateNotificationManager::Get().AddNotification(Info);
		return true;
	}

	UE_LOGF(LogDoodle, Error, "Failed to save Doodle capture to %ls", *Filename);
	return false;
}

} // Anonymous namespace
} // Private

void CaptureScene(const UDoodleEditorToolboxContext* InContext, TFunctionRef<void(FImageView)> InFunc, FCaptureSceneOptions InOptions)
{
	if (!InContext)
	{
		return;
	}

	const TSharedPtr<SSlateCanvas> DrawCanvas = InContext->GetDrawCanvas();
	if (!DrawCanvas.IsValid())
	{
		UE_LOGF(LogDoodle, Warning, "Context '%ls' does not contain a valid draw canvas.", *InContext->GetPathName());
		return;
	}

	TArray<FColor> ContextColorData;
	FIntPoint ContextSize(ForceInit);

	if (const UUnrealEdViewportToolbarContext* const ViewportContext = InContext->FindCanvasContext<UUnrealEdViewportToolbarContext>())
	{
		if (const TSharedPtr<FSceneViewport> SceneViewport = Private::GetSceneViewport(ViewportContext))
		{
			ContextSize = SceneViewport->GetSizeXY();
			if (InOptions.bIncludeContext && !SceneViewport->ReadPixels(ContextColorData))
			{
				UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Unable to retrieve viewport pixels.", *InContext->GetPathName());
				return;
			}
		}
		else
		{
			UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Unable to retrieve scene viewport from context.", *InContext->GetPathName());
			return;
		}
	}
	else
	{
		UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Could not find a valid supported context.", *InContext->GetPathName());
		return;
	}

	TArray<FColor> CanvasColorData;
	if (!Private::GetCanvasColorData(CanvasColorData, DrawCanvas.ToSharedRef(), ContextSize))
	{
		UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Unable to retrieve canvas color data.", *InContext->GetPathName());
		return;
	}

	if (CanvasColorData.Num() != ContextSize.X * ContextSize.Y)
	{
		UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Canvas color data (%d) does not match the capture size (%dx%d)."
			, *InContext->GetPathName()
			, CanvasColorData.Num()
			, ContextSize.X
			, ContextSize.Y);
		return;
	}

	if (InOptions.bIncludeContext)
	{
		if (ContextColorData.Num() != CanvasColorData.Num())
		{
			UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Context color data (%d) and canvas color data (%d) count mismatch."
				, *InContext->GetPathName()
				, ContextColorData.Num()
				, CanvasColorData.Num());
			return;
		}

		// Composite canvas on top of the context.
		// Canvas color data is already alpha premultiplied
		for (const auto& [ContextPixel, CanvasPixel] : UE::Zip(AsConst(ContextColorData), CanvasColorData))
		{
			const float InvAlpha = 1.f - CanvasPixel.A / 255.f;
			CanvasPixel.R = (uint8)FMath::Clamp(FMath::RoundToInt(CanvasPixel.R + ContextPixel.R * InvAlpha), 0, 255);
			CanvasPixel.G = (uint8)FMath::Clamp(FMath::RoundToInt(CanvasPixel.G + ContextPixel.G * InvAlpha), 0, 255);
			CanvasPixel.B = (uint8)FMath::Clamp(FMath::RoundToInt(CanvasPixel.B + ContextPixel.B * InvAlpha), 0, 255);
			CanvasPixel.A = 255;
		}
	}
	else
	{
		// Unapply the premultiplied alpha for the canvas
		for (FColor& CanvasPixel : CanvasColorData)
		{
			if (CanvasPixel.A != 0)
			{
				CanvasPixel.R = (uint8)FMath::Min(255, FMath::DivideAndRoundNearest((int32)CanvasPixel.R * 255, (int32)CanvasPixel.A));
				CanvasPixel.G = (uint8)FMath::Min(255, FMath::DivideAndRoundNearest((int32)CanvasPixel.G * 255, (int32)CanvasPixel.A));
				CanvasPixel.B = (uint8)FMath::Min(255, FMath::DivideAndRoundNearest((int32)CanvasPixel.B * 255, (int32)CanvasPixel.A));
			}
		}
	}

	InFunc(FImageView(CanvasColorData.GetData(), ContextSize.X, ContextSize.Y, EGammaSpace::sRGB));
}

bool ExportSceneImage(FImageView InImageView, FExportSceneOptions InOptions)
{
	// No outputs set to true, nothing to do.
	if (!InOptions.bOutputAsset && !InOptions.bOutputPng)
	{
		return false;
	}

	if (InImageView.GetNumPixels() <= 0)
	{
		return false;
	}

	bool bResult = true;
	const FString Filename = FDateTime::UtcNow().ToString(TEXT("%Y%m%d%H%M%S_")) + FPlatformProcess::UserName();
	if (InOptions.bOutputAsset)
	{
		bResult &= Private::CreateAsset(InImageView, MoveTemp(InOptions.OutputAssetPath), Filename);
	}
	if (InOptions.bOutputPng)
	{
		bResult &= Private::CreatePng(InImageView, MoveTemp(InOptions.OutputPngPath), Filename);
	}
	return bResult;
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
