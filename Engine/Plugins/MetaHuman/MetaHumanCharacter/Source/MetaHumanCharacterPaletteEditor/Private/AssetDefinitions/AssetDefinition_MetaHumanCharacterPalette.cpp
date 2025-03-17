// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinitions/AssetDefinition_MetaHumanCharacterPalette.h"

#include "AssetToolsModule.h"
#include "PaletteEditor/MetaHumanCharacterPaletteAssetEditor.h"
#include "ContentBrowserModule.h"
#include "ContentBrowserMenuContexts.h"
#include "IContentBrowserSingleton.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterPalette.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterPalette"

FText UAssetDefinition_MetaHumanCharacterPalette::GetAssetDisplayName() const
{
	return LOCTEXT("MetaHumanCharacterPaletteDisplayName", "MetaHuman Character Palette");
}

FLinearColor UAssetDefinition_MetaHumanCharacterPalette::GetAssetColor() const
{
	return FColor::Orange;
}

TSoftClassPtr<UObject> UAssetDefinition_MetaHumanCharacterPalette::GetAssetClass() const
{
	return UMetaHumanCharacterPalette::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MetaHumanCharacterPalette::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { FAssetCategoryPath{ LOCTEXT("MetaHumanAssetCategoryPath", "MetaHuman") } };
	return Categories;
}

EAssetCommandResult UAssetDefinition_MetaHumanCharacterPalette::OpenAssets(const FAssetOpenArgs& InOpenArgs) const
{
	if (UMetaHumanCharacterPalette* Palette = InOpenArgs.LoadFirstValid<UMetaHumanCharacterPalette>())
	{
		UMetaHumanCharacterPaletteAssetEditor* PaletteEditor = NewObject<UMetaHumanCharacterPaletteAssetEditor>(GetTransientPackage(), NAME_None, RF_Transient);
		PaletteEditor->SetObjectToEdit(Palette);
		PaletteEditor->Initialize();

		return EAssetCommandResult::Handled;
	}

	return EAssetCommandResult::Unhandled;
}

static void ExecuteNewInstance(const FToolMenuContext& InContext)
{
	const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
	check(Context);

	const FString DefaultSuffix = TEXT("_Instance");
	TArray<UObject*> ObjectsToSync;

	for (UMetaHumanCharacterPalette* Character : Context->LoadSelectedObjects<UMetaHumanCharacterPalette>())
	{
		// Determine an appropriate name
		FString Name;
		FString PackageName;
		// Create Unique asset name
		{
			FAssetToolsModule& AssetToolsModule = FModuleManager::Get().LoadModuleChecked<FAssetToolsModule>("AssetTools");
			AssetToolsModule.Get().CreateUniqueAssetName(Character->GetOutermost()->GetName(), DefaultSuffix, PackageName, Name);
		}
				
		UPackage* Pkg = CreatePackage(*PackageName);
		if (Pkg)
		{
			UMetaHumanCharacterInstance* Instance = NewObject<UMetaHumanCharacterInstance>(Pkg, FName(*Name), RF_Public | RF_Standalone);
			
			if (Instance)
			{
				Pkg->MarkPackageDirty();

				Instance->SetCharacterPalette(Character);

				ObjectsToSync.Add(Instance);
			}
		}
	}

	if (ObjectsToSync.Num() > 0)
	{
		FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
		ContentBrowserModule.Get().SyncBrowserToAssets(ObjectsToSync, /*bAllowLockedBrowsers=*/true);

		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(ObjectsToSync[0]);
	}
}

static void ExecuteUnpackAssets(const FToolMenuContext& InContext)
{
	const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
	check(Context);

	for (UMetaHumanCharacterPalette* Palette : Context->LoadSelectedObjects<UMetaHumanCharacterPalette>())
	{
		Palette->UnpackAssets(FOnMetaHumanCharacterAssetsUnpacked());
	}
}

static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit,
	[]
	{
		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda(
			[]()
			{
				FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
				UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UMetaHumanCharacterPalette::StaticClass());

				FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
				Section.AddDynamicEntry(NAME_None, FNewToolMenuSectionDelegate::CreateLambda(
					[](FToolMenuSection& InSection)
					{
						// New instance
						{
							const TAttribute<FText> Label = LOCTEXT("ContextMenu_NewInstance", "Create New Instance");
							const TAttribute<FText> ToolTip = LOCTEXT("ContextMenu_NewInstanceTooltip", "Creates a new instance of this Character Palette");
							const FSlateIcon Icon = FSlateIcon();

							FToolUIAction UIAction;
							UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteNewInstance);
							InSection.AddMenuEntry("MetaHumanCharacterPalette_ExecuteNewInstance", Label, ToolTip, Icon, UIAction);
						}

						// Unpack assets
						{
							const TAttribute<FText> Label = LOCTEXT("ContextMenu_UnpackAssets", "Unpack Assets");
							const TAttribute<FText> ToolTip = LOCTEXT("ContextMenu_UnpackAssetsTooltip", "Unpack the internal assets from this Character Palette");
							const FSlateIcon Icon = FSlateIcon();

							FToolUIAction UIAction;
							UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteUnpackAssets);
							InSection.AddMenuEntry("MetaHumanCharacterPalette_UnpackAssets", Label, ToolTip, Icon, UIAction);
						}
					}));
			}));
	});

#undef LOCTEXT_NAMESPACE