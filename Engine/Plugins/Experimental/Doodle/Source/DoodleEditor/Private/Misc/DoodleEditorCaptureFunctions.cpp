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
#include "Layout/Geometry.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/Zip.h"
#include "Modes/DoodleEditorMode.h"
#include "Modules/ModuleManager.h"
#include "SEditorViewport.h"
#include "Slate/SceneViewport.h"
#include "Slate/WidgetRenderer.h"
#include "Templates/ValueOrError.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UnrealClient.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SNullWidget.h"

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

/** Returns the content widget of the given mode, or null if there is no mode or it has no content */
TSharedPtr<SWidget> GetContentWidget(const TSharedPtr<FMode>& InMode)
{
	if (InMode.IsValid())
	{
		const TSharedRef<SWidget> ContentWidget = InMode->GetWidget();
		if (ContentWidget != SNullWidget::NullWidget)
		{
			return ContentWidget;
		}
	}
	return nullptr;
}

/** Returns the drawn size of the given widget in pixels, or an empty size if it has not been laid out yet */
FIntPoint GetWidgetSize(TSharedRef<SWidget> InWidget)
{
	const FVector2f WidgetSize = InWidget->GetTickSpaceGeometry().GetAbsoluteSize();
	return FIntPoint(FMath::FloorToInt32(WidgetSize.X), FMath::FloorToInt32(WidgetSize.Y));
}

/** Renders the content widget of the given mode and retrieves its color data */
bool GetContentColorData(TArray<FColor>& OutColorData, FMode& InMode, TSharedRef<SWidget> InContentWidget, FIntPoint InSize)
{
	InMode.BeginCapture();
	ON_SCOPE_EXIT
	{
		InMode.EndCapture();
	};

	const FVector2D DrawSize(InSize.X, InSize.Y);

	UTextureRenderTarget2D* const ContentTarget = FWidgetRenderer::CreateTargetFor(DrawSize, TF_Bilinear, /*bUseGammaCorrection*/false);
	if (!ContentTarget)
	{
		return false;
	}

	FWidgetRenderer WidgetRenderer(/*bUseGammaCorrection*/true);
	WidgetRenderer.DrawWidget(ContentTarget, InContentWidget, DrawSize, /*DeltaTime*/0.f);

	FTextureRenderTargetResource* const ContentResource = ContentTarget->GameThread_GetRenderTargetResource();
	return ContentResource && ContentResource->ReadPixels(OutColorData);
}

/** Viewport and mode content a capture is made of */
struct FCaptureSource
{
	/** Mode whose content is captured */
	TSharedPtr<FMode> ActiveMode;
	/** Content widget of the active mode, if it has one */
	TSharedPtr<SWidget> ContentWidget;
	/** Viewport whose pixels go under the content, if the context is included */
	TSharedPtr<FSceneViewport> SceneViewport;
	/** Size of the captured image */
	FIntPoint Size = FIntPoint::ZeroValue;
};

/** Resolves what CaptureScene should capture, or error if the source cannot be retrieved */
TValueOrError<FCaptureSource, FString> ResolveCaptureSource(TNotNull<const UDoodleEditorToolboxContext*> InContext, const FCaptureSceneOptions& InOptions)
{
	FCaptureSource Source;
	Source.ActiveMode = InContext->GetActiveMode();
	Source.ContentWidget = GetContentWidget(Source.ActiveMode);

	if (const UUnrealEdViewportToolbarContext* const ViewportContext = InContext->FindOverlayContext<UUnrealEdViewportToolbarContext>())
	{
		const TSharedPtr<FSceneViewport> SceneViewport = GetSceneViewport(ViewportContext);
		if (!SceneViewport)
		{
			return MakeError(TEXT("Unable to retrieve scene viewport from context."));
		}

		Source.Size = SceneViewport->GetSizeXY();
		if (InOptions.bIncludeContext)
		{
			Source.SceneViewport = SceneViewport;
		}
	}
	else if (Source.ContentWidget.IsValid())
	{
		// No context to composite against, so the mode content is captured on its own at the size it is drawn
		Source.Size = GetWidgetSize(Source.ContentWidget.ToSharedRef());
	}

	if (!Source.SceneViewport.IsValid() && !Source.ContentWidget.IsValid())
	{
		return MakeError(TEXT("Nothing to capture without the context or mode content."));
	}

	if (Source.Size.X <= 0 || Source.Size.Y <= 0)
	{
		return MakeError(FString::Printf(TEXT("Capture size (%dx%d) is invalid."), Source.Size.X, Source.Size.Y));
	}

	return MakeValue(MoveTemp(Source));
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

	AssetTools.CreateUniqueAssetName(OutputPath / InFilename, TEXT(""), PackageName, AssetName);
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

bool CanCaptureScene(const UDoodleEditorToolboxContext* InContext, FCaptureSceneOptions InOptions)
{
	return InContext && Private::ResolveCaptureSource(InContext, InOptions).HasValue();
}

bool CaptureScene(const UDoodleEditorToolboxContext* InContext, TFunctionRef<bool(FImageView)> InFunc, FCaptureSceneOptions InOptions)
{
	if (!InContext)
	{
		return false;
	}

	TValueOrError<Private::FCaptureSource, FString> SourceResult = Private::ResolveCaptureSource(InContext, InOptions);
	if (SourceResult.HasError())
	{
		UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. %ls", *InContext->GetPathName(), *SourceResult.GetError());
		return false;
	}

	const Private::FCaptureSource Source = SourceResult.StealValue();
	const FIntPoint CaptureSize = Source.Size;

	TArray<FColor> ContextColorData;
	if (Source.SceneViewport.IsValid())
	{
		if (!Source.SceneViewport->ReadPixels(ContextColorData))
		{
			UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Unable to retrieve viewport pixels.", *InContext->GetPathName());
			return false;
		}

		if (ContextColorData.Num() != CaptureSize.X * CaptureSize.Y)
		{
			UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Context color data (%d) does not match the capture size (%dx%d)."
				, *InContext->GetPathName()
				, ContextColorData.Num()
				, CaptureSize.X
				, CaptureSize.Y);
			return false;
		}
	}

	if (!Source.ContentWidget.IsValid())
	{
		// Viewport alpha is not opacity
		for (FColor& ContextPixel : ContextColorData)
		{
			ContextPixel.A = 255;
		}
		return InFunc(FImageView(ContextColorData.GetData(), CaptureSize.X, CaptureSize.Y, EGammaSpace::sRGB));
	}

	TArray<FColor> ContentColorData;
	if (!Private::GetContentColorData(ContentColorData, *Source.ActiveMode, Source.ContentWidget.ToSharedRef(), CaptureSize))
	{
		UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Unable to retrieve mode content color data.", *InContext->GetPathName());
		return false;
	}

	if (ContentColorData.Num() != CaptureSize.X * CaptureSize.Y)
	{
		UE_LOGF(LogDoodle, Warning, "Doodle capture failed for context '%ls'. Content color data (%d) does not match the capture size (%dx%d)."
			, *InContext->GetPathName()
			, ContentColorData.Num()
			, CaptureSize.X
			, CaptureSize.Y);
		return false;
	}

	if (!ContextColorData.IsEmpty())
	{
		// Composite the content on top of the context.
		// Rendered widget color data is already alpha premultiplied
		for (const auto& [ContextPixel, ContentPixel] : UE::Zip(AsConst(ContextColorData), ContentColorData))
		{
			const float InvAlpha = 1.f - ContentPixel.A / 255.f;
			ContentPixel.R = (uint8)FMath::Clamp(FMath::RoundToInt(ContentPixel.R + ContextPixel.R * InvAlpha), 0, 255);
			ContentPixel.G = (uint8)FMath::Clamp(FMath::RoundToInt(ContentPixel.G + ContextPixel.G * InvAlpha), 0, 255);
			ContentPixel.B = (uint8)FMath::Clamp(FMath::RoundToInt(ContentPixel.B + ContextPixel.B * InvAlpha), 0, 255);
			ContentPixel.A = 255;
		}
	}
	else
	{
		// Unapply the premultiplied alpha for the content
		for (FColor& ContentPixel : ContentColorData)
		{
			if (ContentPixel.A != 0)
			{
				ContentPixel.R = (uint8)FMath::Min(255, FMath::DivideAndRoundNearest((int32)ContentPixel.R * 255, (int32)ContentPixel.A));
				ContentPixel.G = (uint8)FMath::Min(255, FMath::DivideAndRoundNearest((int32)ContentPixel.G * 255, (int32)ContentPixel.A));
				ContentPixel.B = (uint8)FMath::Min(255, FMath::DivideAndRoundNearest((int32)ContentPixel.B * 255, (int32)ContentPixel.A));
			}
		}
	}

	return InFunc(FImageView(ContentColorData.GetData(), CaptureSize.X, CaptureSize.Y, EGammaSpace::sRGB));
}

bool SaveImageAsPNG(FImageView InImageView, FString InFilepath, TOptional<FString> InFilename)
{
	if (InImageView.GetNumPixels() <= 0)
	{
		return false;
	}
	if (!InFilename.IsSet())
	{
		InFilename = FDateTime::UtcNow().ToString(TEXT("%Y%m%d%H%M%S_")) + FPlatformProcess::UserName();
	}
	return Private::CreatePng(InImageView, MoveTemp(InFilepath), *InFilename);
}

bool SaveImageAsTexture(FImageView InImageView, FString InAssetPath, TOptional<FString> InAssetName)
{
	if (InImageView.GetNumPixels() <= 0)
	{
		return false;
	}
	if (!InAssetName.IsSet())
	{
		InAssetName = TEXT("T_") + FDateTime::UtcNow().ToString(TEXT("%Y%m%d%H%M%S_")) + FPlatformProcess::UserName();
	}
	return Private::CreateAsset(InImageView, MoveTemp(InAssetPath), *InAssetName);
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
