// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Chaos/AssetDefinition_ChaosCacheCollection.h"

#include "Chaos/CacheCollection.h"
#include "Chaos/ChaosCacheToAnimation.h"
#include "ContentBrowserMenuContexts.h"
#include "ContentBrowserModule.h"
#include "Dialog/SCustomDialog.h"
#include "IContentBrowserSingleton.h"
#include "Styling/AppStyle.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_ChaosCacheCollection)

#define LOCTEXT_NAMESPACE "AssetDefinition_ChaosCacheCollection"

FText UAssetDefinition_ChaosCacheCollection::GetAssetDisplayName() const
{
	return LOCTEXT("AssetDefinition_ChaosCacheCollection", "Chaos Cache Collection");
}

FLinearColor UAssetDefinition_ChaosCacheCollection::GetAssetColor() const
{
	return FColor(255, 127, 40);
}

TSoftClassPtr<UObject> UAssetDefinition_ChaosCacheCollection::GetAssetClass() const
{
	return UChaosCacheCollection::StaticClass();
}

FText UAssetDefinition_ChaosCacheCollection::GetAssetDescription(const FAssetData& AssetData) const
{
	return LOCTEXT("AssetDefinition_ChaosCacheCollectionDescription",
	               "A collection of physically active component caches that can be used to record and replay Chaos simulation recordings.");
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_ChaosCacheCollection::GetAssetCategories() const
{
	static const TArray<FAssetCategoryPath> Categories =
		{
			FAssetCategoryPath(EAssetCategoryPaths::Physics,
			                   LOCTEXT("AssetDefinition_ChaosCacheCollectionSubMenu", "Chaos"),
			                   ECategoryMenuType::Section)
		};
	return Categories;
}

namespace MenuExtension_ChaosCacheCollection
{
	// Shows a modal dialog asking for the destination folder and export options
	static bool PromptExportOptions(const FString& InInitialPath, FChaosCacheExportOptions& OutOptions)
	{
		OutOptions.AssetPackagePath = InInitialPath;

		FString SelectedPath = InInitialPath;
		bool bReuseExisting = false;
		bool bComponentSpace = false;

		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");

		FPathPickerConfig PathPickerConfig;
		PathPickerConfig.DefaultPath = InInitialPath;
		PathPickerConfig.bAddDefaultPath = true;
		PathPickerConfig.OnPathSelected = FOnPathSelected::CreateLambda(
			[&SelectedPath](const FString& NewPath)
			{
				SelectedPath = NewPath;
			});

		const TSharedRef<SWidget> PathPicker = ContentBrowserModule.Get().CreatePathPicker(PathPickerConfig);

		const TSharedRef<SCustomDialog> Dialog =
			SNew(SCustomDialog)
			.Title(LOCTEXT("ExportDialogTitle", "Export Chaos Cache Collection To Animation"))
			.UseScrollBox(false) // Remove scrollbox to make sure we always see the option at the bottom of the dialog
			.Content()
			[
				SNew(SBox)
				.MinDesiredWidth(500.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(4.0f)
					[
						SNew(STextBlock).Text(LOCTEXT("DestFolderLabel", "Destination folder for the exported assets:"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(4.0f)
					[
						SNew(SBox)
						.HeightOverride(400.0f)
						[
							SNew(SBorder)
							.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
							[
								PathPicker
							]
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(4.0f)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([&bReuseExisting]()
						{
							return bReuseExisting ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						})
						.OnCheckStateChanged_Lambda([&bReuseExisting](ECheckBoxState NewState)
						{
							bReuseExisting = (NewState == ECheckBoxState::Checked);
						})
						[
							SNew(STextBlock).Text(LOCTEXT("ReuseExistingLabel", "Reuse existing Skeleton / SkeletalMesh if they already exists"))
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(4.0f)
					[
						SNew(SCheckBox)
						.IsChecked_Lambda([&bComponentSpace]()
						{
							return bComponentSpace ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						})
						.OnCheckStateChanged_Lambda([&bComponentSpace](ECheckBoxState NewState)
						{
							bComponentSpace = (NewState == ECheckBoxState::Checked);
						})
						[
							SNew(STextBlock).Text(LOCTEXT("ComponentSpaceLabel", "Export in component space instead of in cache space"))
						]
					]
				]
			]
			.Buttons({
				SCustomDialog::FButton(LOCTEXT("ExportButton", "Export")),
				SCustomDialog::FButton(LOCTEXT("CancelButton", "Cancel"))
			});

		const int32 Result = Dialog->ShowModal();
		if (Result != 0)
		{
			return false;
		}

		OutOptions.AssetPackagePath = SelectedPath;
		OutOptions.bReuseExistingSkeleton = bReuseExisting;
		OutOptions.bExportInComponentSpace = bComponentSpace;
		return true;
	}

	static void ExecuteExportToAnimation(const FToolMenuContext& InContext)
	{
		const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext);
		if (!Context)
		{
			return;
		}

		TArray<UChaosCacheCollection*> CacheCollections = Context->LoadSelectedObjects<UChaosCacheCollection>();
		if (CacheCollections.IsEmpty())
		{
			return;
		}

		// Default the dialog to the folder of the first selected asset so users land somewhere sensible.
		FString InitialPath = TEXT("/Game");
		if (const UPackage* Package = CacheCollections[0]? CacheCollections[0]->GetPackage(): nullptr)
		{
			InitialPath = FPackageName::GetLongPackagePath(Package->GetName());
		}

		FChaosCacheExportOptions Options;
		if (!PromptExportOptions(InitialPath, Options))
		{
			return;
		}

		for (UChaosCacheCollection* Collection : CacheCollections)
		{
			if (Collection)
			{
				UE::ChaosCachingEditor::ExportChaosCacheCollection(*Collection, Options);
			}
		}
	}

	static FDelayedAutoRegisterHelper DelayedAutoRegister(EDelayedRegisterRunPhase::EndOfEngineInit, UE_MODULE_NAME, []()
	{
		UToolMenus::RegisterStartupCallback(
			FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
			{
				FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
				UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UChaosCacheCollection::StaticClass());
				FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");

				const TAttribute<FText> Label = LOCTEXT("ExportToAnimation_Label", "Export To Animation...");
				const TAttribute<FText> ToolTip = LOCTEXT("ExportToAnimation_Tooltip", "Export each Geometry Collection cache to a SkeletalMesh / Skeleton / AnimSequence trio.");
				const TAttribute<FSlateIcon> Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.SkeletalMesh");

				FToolUIAction UIAction;
				UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteExportToAnimation);
				Section.AddMenuEntry("ChaosCacheCollection_ExportToAnimation", Label, ToolTip, Icon, UIAction);
			}));
	});
}

#undef LOCTEXT_NAMESPACE
