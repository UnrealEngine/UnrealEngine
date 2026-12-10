// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNA3AssetFactory.h"
#include "DNA3LegacyDNAConverter.h"
#include "DNA.h"

#include "AssetRegistry/AssetData.h"
#include "ContentBrowserMenuContexts.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/Commands/UIAction.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Textures/SlateIcon.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "DNA3Converter"

// The legacy DNA's conversion is offered where this module is loaded alone: the editor's import of .dna3 files does not
// depend on it.
class FDNA3Converter final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FDNA3Converter::RegisterMenus));
	}

	virtual void ShutdownModule() override
	{
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
	}

private:
	// "Convert to DNA3" in the Content Browser's context menu of a legacy DNA asset, and in the DNA3 submenu of a
	// skeletal mesh: whether a mesh carries a legacy DNA is known only of a loaded mesh, so the entry stands for every
	// mesh and the mesh loads when the entry runs.
	void RegisterMenus()
	{
		const FToolMenuOwnerScoped OwnerScoped(this);
		// The entry attaches the conversion to the selected mesh alone, a selected legacy DNA asset's to no mesh: a click
		// changes what was selected. True attaches it to every mesh naming the legacy asset, as the commandlet does.
		constexpr bool bAttachEveryMesh = false;
		const auto AddConversion = [](FToolMenuSection& Section, const TArray<FAssetData>& LegacyObjects)
		{
			Section.AddMenuEntry(
				TEXT("DNA3_ConvertLegacyDNA"),
				LOCTEXT("ConvertLegacyDNA", "Convert to DNA3"),
				bAttachEveryMesh ?
					LOCTEXT("ConvertLegacyDNATooltip", "Convert the legacy DNA of this asset to a DNA3 asset beside the legacy DNA asset, save it, and attach it to every mesh naming that asset in place of its legacy DNA data") :
					LOCTEXT("ConvertLegacyDNASelectedTooltip", "Convert the legacy DNA of this asset to a DNA3 asset beside the legacy DNA asset and save it; a selected skeletal mesh gets it in place of its legacy DNA data, no other mesh is changed"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([LegacyObjects]()
				{
					const TStrongObjectPtr<UDNA3AssetFactory> Factory(NewObject<UDNA3AssetFactory>(GetTransientPackage()));
					FDNA3LegacyDNAConverter Converter;
					Converter.ConversionConfig.bAttachEveryMesh = bAttachEveryMesh;
					bool bCancelled = false;
					for (int32 Index = 0; Index < LegacyObjects.Num() && !bCancelled; ++Index)
					{
						bCancelled = Converter.ConvertAndAttach(Converter.Preflight(LegacyObjects[Index].GetAsset()), *Factory).Imported.bOperationCanceled;
					}
				})));
		};
		UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UDNA::StaticClass())->AddDynamicSection(NAME_None, FNewToolMenuDelegate::CreateLambda([AddConversion](UToolMenu* InMenu)
		{
			const UContentBrowserAssetContextMenuContext* Context = InMenu->FindContext<UContentBrowserAssetContextMenuContext>();
			if (Context != nullptr && Context->SelectedAssets.Num() > 0)
			{
				AddConversion(InMenu->FindOrAddSection(TEXT("GetAssetActions")), Context->SelectedAssets);
			}
		}));
		UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(USkeletalMesh::StaticClass())->AddDynamicSection(NAME_None, FNewToolMenuDelegate::CreateLambda([AddConversion](UToolMenu* InMenu)
		{
			const UContentBrowserAssetContextMenuContext* Context = InMenu->FindContext<UContentBrowserAssetContextMenuContext>();
			if (Context == nullptr || Context->SelectedAssets.Num() == 0)
			{
				return;
			}
			const TArray<FAssetData> Meshes = Context->SelectedAssets;
			InMenu->FindOrAddSection(TEXT("GetAssetActions")).AddSubMenu(
				TEXT("DNA3_SkeletalMeshSubmenu"),
				LOCTEXT("SkeletalMeshSubmenu", "DNA3"),
				LOCTEXT("SkeletalMeshSubmenuTooltip", "DNA3 actions"),
				FNewToolMenuDelegate::CreateLambda([AddConversion, Meshes](UToolMenu* InSubMenu)
				{
					AddConversion(InSubMenu->AddSection(TEXT("DNA3_SkeletalMeshActions"), LOCTEXT("SkeletalMeshActions", "DNA3")), Meshes);
				}));
		}));
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FDNA3Converter, DNA3Converter)
