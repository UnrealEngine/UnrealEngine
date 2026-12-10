// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintVertexColorImportDialog.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DesktopPlatformModule.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "ImportVertexColorOptions.h"
#include "Interfaces/IMainFrameModule.h"
#include "MeshPaintVertexColorImport.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"
#include "Utils.h"
#include "Widgets/SWindow.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::MeshPaintEditorMode
{
	UE::MeshPaintingCore::FMeshPaintVertexColorImportParams MakeVertexColorImportParams(UImportVertexColorOptions const& InOptions)
	{
		UE::MeshPaintingCore::FMeshPaintVertexColorImportParams Params;
		Params.UVIndex = InOptions.UVIndex;
		Params.LODIndex = InOptions.LODIndex;
		Params.bRed = InOptions.bRed;
		Params.bGreen = InOptions.bGreen;
		Params.bBlue = InOptions.bBlue;
		Params.bAlpha = InOptions.bAlpha;
		return Params;
	}

	void ImportVertexColorsFromTextureWithDialog(UMeshComponent* MeshComponent)
	{
		checkf(MeshComponent != nullptr, TEXT("Invalid mesh component ptr"));

		// Get TGA texture filepath
		FString ExtensionStr;
		ExtensionStr += TEXT("TGA Files|*.tga|");

		FString PromptTitle("Pick TGA Texture File");

		// First, display the file open dialog for selecting the file.
		TArray<FString> Filenames;
		IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
		bool bOpen = false;
		if (DesktopPlatform)
		{
			bOpen = DesktopPlatform->OpenFileDialog(
				FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
				PromptTitle,
				TEXT(""),
				TEXT(""),
				*ExtensionStr,
				EFileDialogFlags::None,
				Filenames
			);
		}

		if (bOpen && Filenames.Num() == 1)
		{
			// Valid file name picked
			const FString FileName = Filenames[0];
			UTexture2D* ColorTexture = ImportObject<UTexture2D>(GEngine, NAME_None, RF_Public, *FileName, nullptr, nullptr, TEXT("NOMIPMAPS=1 NOCOMPRESSION=1"));

			if (ColorTexture && ColorTexture->GetPartial<FTextureBuildData>().Source.GetFormat() == TSF_BGRA8)
			{
				// Have a valid texture, now need user to specify options for importing
				TSharedRef<SWindow> Window = SNew(SWindow)
					.Title(FText::FromString(TEXT("Vertex Color Import Options")))
					.SizingRule(ESizingRule::Autosized);

				TSharedPtr<SImportVertexColorOptionsWindow> OptionsWindow = SNew(SImportVertexColorOptionsWindow).WidgetWindow(Window)
					.WidgetWindow(Window)
					.Component(MeshComponent)
					.FullPath(FText::FromString(FileName));

				Window->SetContent
				(
					OptionsWindow->AsShared()
				);

				TSharedPtr<SWindow> ParentWindow;
				if (FModuleManager::Get().IsModuleLoaded("MainFrame"))
				{
					IMainFrameModule& MainFrame = FModuleManager::LoadModuleChecked<IMainFrameModule>("MainFrame");
					ParentWindow = MainFrame.GetParentWindow();
				}
				FSlateApplication::Get().AddModalWindow(Window, ParentWindow, false);

				if (OptionsWindow->ShouldImport())
				{
					// Options specified and start importing
					const UE::MeshPaintingCore::FMeshPaintVertexColorImportParams Params = MakeVertexColorImportParams(*OptionsWindow->GetOptions());
				const bool bImportToInstance = OptionsWindow->GetOptions()->bImportToInstance;

					if (MeshComponent->IsA<UStaticMeshComponent>())
					{
						UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(MeshComponent);
						if (StaticMeshComponent)
						{
							if (bImportToInstance)
							{
								// Import colors to static mesh / component
								UE::MeshPaintingCore::ImportVertexColorsToStaticMeshComponent(*StaticMeshComponent, Params, *ColorTexture);
							}
							else
							{
								if (StaticMeshComponent->GetStaticMesh())
								{
									UE::MeshPaintingCore::ImportVertexColorsToStaticMesh(*StaticMeshComponent->GetStaticMesh(), Params, *ColorTexture);
								}
							}
						}
					}
					else if (MeshComponent->IsA<USkeletalMeshComponent>())
					{
						USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(MeshComponent);

						if (SkeletalMeshComponent->GetSkeletalMeshAsset())
						{
							// Import colors to skeletal mesh
							UE::MeshPaintingCore::ImportVertexColorsToSkeletalMesh(*SkeletalMeshComponent->GetSkeletalMeshAsset(), Params, *ColorTexture);
						}
					}
				}
			}
			else if (!ColorTexture)
			{
				// Unable to import file
			}
			else if (ColorTexture && ColorTexture->GetPartial<FTextureBuildData>().Source.GetFormat() != TSF_BGRA8)
			{
				// Able to import file but incorrect format
			}
		}
	}
}
