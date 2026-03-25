// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAppToolset.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Animation/AnimationAsset.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "HAL/ConsoleManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Modules/ModuleManager.h"
#include "Misc/ObjectThumbnail.h"
#include "Misc/PackageName.h"
#include "ObjectTools.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "SLevelViewport.h"
#include "Templates/SharedPointer.h"
#include "ToolsetRegistry/DelegateHandle.h"
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/ToolCallAsyncResultImage.h"
#include "ToolsetRegistry/ToolsetImage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "UnrealClient.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorAppToolset)

namespace
{
	// Helper that captures a single viewport screenshot and resolves a result.
	// The object is kept alive by a strong reference captured in the screenshot
	// delegate lambda, which is released once the callback fires.
	class FViewportScreenshotCapture : public TSharedFromThis<FViewportScreenshotCapture>
	{
	public:
		FViewportScreenshotCapture() : Result(NewObject<UToolCallAsyncResultImage>()) {}
		~FViewportScreenshotCapture()
		{
			if (LevelEditorViewport.IsValid())
			{
				LevelEditorViewport->GetLevelViewportClient().RemoveRealtimeOverride(
					FText::FromString(Label));
			}
		}

		static TStrongObjectPtr<UToolCallAsyncResultImage> Start()
		{
			return MakeShared<FViewportScreenshotCapture>()->StartCapture();
		}

	private:
		TStrongObjectPtr<UToolCallAsyncResultImage> StartCapture()
		{
			if (!ConfigureViewport())
			{
				Result->SetError(TEXT("Editor viewport is not available."));
				return Result;
			}
			FOnScreenshotCaptured& OnScreenshotCaptured =
				FScreenshotRequest::OnScreenshotCaptured();
			Handle =
				UE::ToolsetRegistry::FDelegateHandleRaii::Create(
					OnScreenshotCaptured,
					OnScreenshotCaptured.AddLambda(
						[This = AsShared().ToSharedPtr()](
							int32 Width, int32 Height, const TArray<FColor>& Colors) mutable
						{
							This->OnCaptured(Width, Height, Colors);
							This.Reset();
						}));
			FScreenshotRequest::RequestScreenshot(false);
			return Result;
		}

		bool ConfigureViewport()
		{
			check(!LevelEditorViewport.IsValid());
			FLevelEditorModule* LevelEditor =
					FModuleManager::Get().IsModuleLoaded(TEXT("LevelEditor"))
						? &FModuleManager::GetModuleChecked<FLevelEditorModule>(
							TEXT("LevelEditor"))
						: nullptr;
			if (!LevelEditor) return false;

			LevelEditorViewport = LevelEditor->GetFirstActiveLevelViewport();
			if (!LevelEditorViewport) return false;

			LevelEditorViewport->GetLevelViewportClient().AddRealtimeOverride(
				true, FText::FromString(Label));
			return true;
		}

		void OnCaptured(int32 Width, int32 Height, const TArray<FColor>& Colors)
		{
			const int32 MaxSize = 1280;
			FIntPoint Dimensions(Width, Height);
			TArray<FColor> ScaledPixels;
			if (Width > MaxSize || Height > MaxSize)
			{
				const float Scale =
					(Width >= Height) ? (float)MaxSize / Width : (float)MaxSize / Height;
				Dimensions.X = FMath::Max(1, (int32)(Width * Scale));
				Dimensions.Y = FMath::Max(1, (int32)(Height * Scale));
				ScaledPixels.SetNumUninitialized(Dimensions.X * Dimensions.Y);
				for (int32 Y = 0; Y < Dimensions.Y; ++Y)
				{
					for (int32 X = 0; X < Dimensions.X; ++X)
					{
						ScaledPixels[Y * Dimensions.X + X] =
							Colors[(int32)(Y / Scale) * Width + (int32)(X / Scale)];
					}
				}
			}

			FToolsetImage Image;
			const TArray<FColor>& Final = ScaledPixels.Num() > 0 ? ScaledPixels : Colors;
			if (Image.SetFromBitmap(Final, Dimensions))
			{
				Result->SetValue(Image);
			}
			else
			{
				Result->SetError(TEXT("Failed to encode viewport screenshot."));
			}
		}

	private:
		TStrongObjectPtr<UToolCallAsyncResultImage> Result;
		UE::ToolsetRegistry::FDelegateHandleRaii Handle;
		TSharedPtr<SLevelViewport> LevelEditorViewport;

	private:
		static constexpr TCHAR Label[] = TEXT("ViewportScreenshotCapture");
	};

	// Helper that renders an asset thumbnail and resolves a result.
	// Initiates an async load then polls each tick until the asset is loaded and
	// all compilation (assets and shaders) is complete before rendering.
	struct FAssetThumbnailCapture : public TSharedFromThis<FAssetThumbnailCapture>
	{
		explicit FAssetThumbnailCapture(const FString& InAssetPath) :
			AssetPath(InAssetPath),
			Result(NewObject<UToolCallAsyncResultImage>()),
			StartTime(FPlatformTime::Seconds())
		{
		}
		~FAssetThumbnailCapture() = default;

		static TStrongObjectPtr<UToolCallAsyncResultImage> Start(const FString& InAssetPath)
		{
			return MakeShared<FAssetThumbnailCapture>(InAssetPath)->StartCapture();
		}

	private:
		TStrongObjectPtr<UToolCallAsyncResultImage> StartCapture()
		{
			// Initiate async load; the ticker polls for completion.
			StreamableHandle = UAssetManager::Get().GetStreamableManager().RequestAsyncLoad(
				FSoftObjectPath(AssetPath), FStreamableDelegate());
			TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda(
					[This = AsShared().ToSharedPtr()](float) mutable -> bool
					{
						bool bContinue = This->OnTick();
						if (!bContinue) This.Reset();
						return bContinue;
					}));
			return Result;
		}

		// Returns true to keep ticking, false when done.
		bool OnTick()
		{
			if (FPlatformTime::Seconds() - StartTime > 10.0)
			{
				Result->SetError(FString::Printf(TEXT("Timed out loading asset: %s"), *AssetPath));
				return false;
			}

			// Check to see if asset is loaded.
			TObjectPtr<UObject> Asset = FSoftObjectPath(AssetPath).ResolveObject();
			if (!Asset)
			{
				return true;
			}

			// Poll until asset-level and shader compilation are both complete.
			// This matches what the editor thumbnail system does before rendering.
			const IInterface_AsyncCompilation* AsyncComp =
				Cast<IInterface_AsyncCompilation>(Asset);
			if (AsyncComp && AsyncComp->IsCompiling())
			{
				return true;
			}

			// UMaterialInstance::IsCompiling() only checks the instance's own static
			// permutation resources; check the base material separately.
			if (UMaterialInterface* MatInterface = Cast<UMaterialInterface>(Asset))
			{
				if (MatInterface->IsCompiling())
				{
					return true;
				}
				if (UMaterial* Base = MatInterface->GetMaterial(); Base && Base->IsCompiling())
				{
					return true;
				}
			}
			// Poll for texture async build and mip streaming completion.
			if (UTexture* Texture = Cast<UTexture>(Asset))
			{
				if (!Texture->IsAsyncCacheComplete() || Texture->HasPendingInitOrStreaming())
				{
					return true;
				}
			}

			// All compilation and streaming done. Release the streamable handle and render.
			StreamableHandle.Reset();
			TickerHandle.Reset();
			FlushRenderingCommands();

			FObjectThumbnail NewThumbnail;
			ThumbnailTools::RenderThumbnail(
				Asset,
				ThumbnailTools::DefaultThumbnailSize,
				ThumbnailTools::DefaultThumbnailSize,
				ThumbnailTools::EThumbnailTextureFlushMode::NeverFlush,
				nullptr,
				&NewThumbnail);

			const int32 Width = NewThumbnail.GetImageWidth();
			const int32 Height = NewThumbnail.GetImageHeight();
			const TArray<uint8>& ImageBytes = NewThumbnail.GetUncompressedImageData();
			const int32 ExpectedBytes = Width * Height * 4; // BGRA8, 4 bytes per pixel

			if (Width == 0 || Height == 0 || ImageBytes.Num() != ExpectedBytes)
			{
				Result->SetError(FString::Printf(
					TEXT("Failed to render thumbnail for: %s"), *Asset->GetPathName()));
				return false;
			}

			// The thumbnail data is raw BGRA8. Copy into FColor and swap R and B so the
			// memory layout is RGBA, then encode with ERGBFormat::RGBA (no libpng channel
			// transform needed). This avoids relying on PNG_TRANSFORM_BGR being compiled in.
			// Force alpha to 255 since some thumbnail renderers do not write the alpha channel.
			TArray<FColor> Colors;
			Colors.SetNumUninitialized(Width * Height);
			FMemory::Memcpy(Colors.GetData(), ImageBytes.GetData(), ImageBytes.Num());
			for (FColor& Color : Colors)
			{
				Swap(Color.R, Color.B);
				Color.A = 255;
			}

			FToolsetImage Image;
			if (Image.SetFromBitmap(Colors, FIntPoint(Width, Height), ERGBFormat::RGBA))
			{
				Result->SetValue(Image);
			}
			else
			{
				Result->SetError(FString::Printf(
					TEXT("Failed to encode thumbnail for: %s"), *Asset->GetPathName()));
			}
			return false;
		}

		FString AssetPath;
		TStrongObjectPtr<UToolCallAsyncResultImage> Result;
		TSharedPtr<FStreamableHandle> StreamableHandle;
		FTSTicker::FDelegateHandle TickerHandle;
		double StartTime;
	};
}

FString UEditorAppToolset::SearchCVars(const FString& Name)
{
	TSharedPtr<FJsonObject> Results = MakeShared<FJsonObject>();
	const auto OnConsoleVariable = [&Results](const TCHAR* Name, IConsoleObject* CVar)
	{
		if (TSharedPtr<FJsonObject> CVarJson = CVarToJson(CVar->AsVariable()))
		{
			Results->SetObjectField(Name, CVarJson);
		}
	};
	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	ConsoleManager.ForEachConsoleObjectThatContains(FConsoleObjectVisitor::CreateLambda(OnConsoleVariable), *Name);
	return UE::ToolsetRegistry::Internal::JsonToString(Results.ToSharedRef());
}

TSharedPtr<FJsonObject> UEditorAppToolset::CVarToJson(IConsoleObject* CVar)
{
	if (!CVar || !CVar->IsEnabled())
	{
		return nullptr;
	}

	TSharedPtr<FJsonObject> CVarData = MakeShared<FJsonObject>();
	CVarData->SetStringField(FString(TEXT("help")), CVar->GetHelp());
	if (IConsoleVariable* Variable = CVar->AsVariable())
	{
		if (Variable->IsVariableBool())
		{
			CVarData->SetBoolField(
				FString(TEXT("value")), Variable->GetBool());
		}
		else if (Variable->IsVariableInt())
		{
			CVarData->SetNumberField(
				FString(TEXT("value")), Variable->GetInt());
		}
		else if (Variable->IsVariableFloat())
		{
			CVarData->SetNumberField(
				FString(TEXT("value")), Variable->GetFloat());
		}
		else if (Variable->IsVariableString())
		{
			CVarData->SetStringField(
				FString(TEXT("value")), Variable->GetString());
		}
		else
		{
			CVarData->SetStringField(TEXT("value"), Variable->GetDefaultValue());
		}
	}
	return CVarData;
}

UToolCallAsyncResultImage* UEditorAppToolset::CaptureAssetImage(const FString& AssetPath)
{
	// An empty path or the currently loaded level to viewport screenshot.
	UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	FString CurrentLevelPackage = EditorWorld
		? EditorWorld->GetOutermost()->GetName()
		: TEXT("");
	if (AssetPath.IsEmpty() ||
		CurrentLevelPackage == FPackageName::ObjectPathToPackageName(AssetPath))
	{
		return FViewportScreenshotCapture::Start().Get();
	}

	// Thumbnail rendering path
	TObjectPtr<UToolCallAsyncResultImage> Result = NewObject<UToolCallAsyncResultImage>();
	// Normalize a bare package path to a full object path so the registry lookup
	// and async load both work. e.g. /Game/Foo/Bar  ->  /Game/Foo/Bar.Bar
	FString ObjectPath = AssetPath;
	if (!ObjectPath.Contains(TEXT(".")))
	{
		int32 LastSlash;
		if (ObjectPath.FindLastChar(TEXT('/'), LastSlash))
		{
			ObjectPath += TEXT(".") + ObjectPath.RightChop(LastSlash + 1);
		}
	}
	const FAssetData AssetData =
		IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
	if (!AssetData.IsValid())
	{
		Result->SetError(FString::Printf(TEXT("Asset not found: %s"), *ObjectPath));
		return Result.Get();
	}
	else if (AssetData.IsInstanceOf<UWorld>())
	{
		Result->SetError(FString::Printf(
			TEXT("Cannot capture a level that is not currently loaded: %s"), *ObjectPath));
	}
	else if (!AssetData.IsInstanceOf<UAnimationAsset>() &&
		!AssetData.IsInstanceOf<USkeleton>() &&
		!AssetData.IsInstanceOf<UStaticMesh>() &&
		!AssetData.IsInstanceOf<USkeletalMesh>() &&
		!AssetData.IsInstanceOf<UTexture>() &&
		!AssetData.IsInstanceOf<UMaterialInterface>())
	{
		Result->SetError(FString::Printf(
			TEXT("Asset type does not support image capture: %s"), *ObjectPath));
	}
	else
	{
		Result = FAssetThumbnailCapture::Start(ObjectPath).Get();
	}
	return Result.Get();
}
