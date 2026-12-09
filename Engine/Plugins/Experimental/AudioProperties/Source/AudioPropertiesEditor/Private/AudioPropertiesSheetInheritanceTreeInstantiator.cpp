// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioPropertiesSheetInheritanceTreeInstantiator.h"

#include "AssetDefinitionRegistry.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetTypeActions/AssetDefinition_SoundBase.h"
#include "AudioPropertiesEditorLogCategory.h"
#include "AudioPropertiesEditorMenus.h"
#include "AudioPropertiesSheet.h"
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Misc/MessageDialog.h"
#include "RevisionControlStyle/RevisionControlStyle.h"
#include "ContentBrowserMenuContexts.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "SAudioPropertiesSheetInheritanceTreeWidget.h"
#include "Sound/SoundBase.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "AudioPropertiesSheetInheritanceTree"

const FName FAudioPropertiesSheetInheritanceTreeInstantiator::TabId = "AudioPropertiesSheetInheritanceTree";

namespace AudioPropertiesSheetInheritanceTreePrivate
{
	//Same tree icon as the "Diff Against" asset menu entry
	FSlateIcon GetTreeIcon()
	{
		return FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.Actions.Diff");
	}

	FAssetData GetSheetAssetDataFromSound(const USoundBase& InSound)
	{
		const UAudioPropertiesSheetAsset* Sheet = Cast<UAudioPropertiesSheetAsset>(InSound.AudioPropertiesSheet);

		if (!Sheet)
		{
			return FAssetData();
		}

		const FAssetData SheetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(Sheet));
		return SheetData.IsValid() ? SheetData : FAssetData(Sheet);
	}

	struct FSoundSheetLookup
	{
		FAssetData Sheet;

		//True when the sheet is known only after the sound loads
		bool bNeedsLoad = false;
	};

	//Finds the sheet assigned to a sound without loading the sound
	FSoundSheetLookup FindSheetForSound(const FAssetData& InSoundData)
	{
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

		//A loaded sound can hold unsaved changes, so its in-memory sheet pointer wins over the saved references
		if (const USoundBase* LoadedSound = Cast<USoundBase>(InSoundData.FastGetAsset(false)))
		{
			return { GetSheetAssetDataFromSound(*LoadedSound), false };
		}

		//If the sound is not loaded yet, we look at package dependencies to see if it references a property sheet
		FARFilter Filter;
		AssetRegistry.GetDependencies(InSoundData.PackageName, Filter.PackageNames);

		//A filter with only a class path returns every asset of that class
		if (Filter.PackageNames.IsEmpty())
		{
			return {};
		}

		Filter.ClassPaths.Add(UAudioPropertiesSheetAsset::StaticClass()->GetClassPathName());
		Filter.bRecursiveClasses = true;

		TArray<FAssetData> Sheets;
		AssetRegistry.GetAssets(Filter, Sheets);

		return { FAssetData(), !Sheets.IsEmpty() };
	}
}

void FAudioPropertiesSheetInheritanceTreeInstantiator::RegisterTabSpawner()
{
	const IWorkspaceMenuStructure& MenuStructure = WorkspaceMenu::GetMenuStructure();

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabId, FOnSpawnTab::CreateSP(this, &FAudioPropertiesSheetInheritanceTreeInstantiator::SpawnTab))
		.SetDisplayName(LOCTEXT("InheritanceTree_TabDisplayName", "Property Sheet Inheritance Tree"))
		.SetTooltipText(LOCTEXT("InheritanceTree_TabTooltip", "Shows the parents and descendants of an audio property sheet, and the sounds that reference them."))
		.SetGroup(MenuStructure.GetToolsCategory())
		.SetIcon(AudioPropertiesSheetInheritanceTreePrivate::GetTreeIcon());

	ShowInheritanceTreeCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("AudioProperties.ShowInheritanceTree"),
		TEXT("Opens the property sheet inheritance tree on a sheet. Usage: AudioProperties.ShowInheritanceTree <ObjectPath>"),
		FConsoleCommandWithArgsDelegate::CreateSP(this, &FAudioPropertiesSheetInheritanceTreeInstantiator::HandleShowInheritanceTreeCommand));
}

void FAudioPropertiesSheetInheritanceTreeInstantiator::UnregisterTabSpawner()
{
	if (ShowInheritanceTreeCommand)
	{
		IConsoleManager::Get().UnregisterConsoleObject(ShowInheritanceTreeCommand);
		ShowInheritanceTreeCommand = nullptr;
	}

	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabId);
	}
}

void FAudioPropertiesSheetInheritanceTreeInstantiator::HandleShowInheritanceTreeCommand(const TArray<FString>& Args)
{
	if (Args.IsEmpty())
	{
		UE_LOGF(LogAudioPropertiesEditor, Warning, "Usage: AudioProperties.ShowInheritanceTree <ObjectPath>");
		return;
	}

	//Load the sheet directly, so the command works while the asset registry still scans
	const FSoftObjectPath SheetPath(Args[0]);
	const UAudioPropertiesSheetAsset* Sheet = Cast<UAudioPropertiesSheetAsset>(SheetPath.TryLoad());

	if (!Sheet)
	{
		UE_LOGF(LogAudioPropertiesEditor, Warning, "AudioProperties.ShowInheritanceTree: %ls is not a property sheet", *Args[0]);
		return;
	}

	const FAssetData SheetData(Sheet);
	OpenSheetEditors(MakeArrayView(&SheetData, 1));
}

void FAudioPropertiesSheetInheritanceTreeInstantiator::ExtendContentBrowserSelectionMenu()
{
	if (!UToolMenus::IsToolMenuUIEnabled())
	{
		return;
	}

	FToolMenuOwnerScoped OwnerScoped(AudioPropertiesEditorMenus::MenuOwnerName);

	UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(UAudioPropertiesSheetAsset::StaticClass());
	check(Menu);

	Menu->FindOrAddSection("GetAssetActions").Visibility = FToolMenuVisibilityChoice(TAttribute<bool>(false));

	//Sound assets: open the tree on the sheet assigned to the selected sound
	const UAssetDefinitionRegistry* DefRegistry = UAssetDefinitionRegistry::Get();
	check(DefRegistry);

	for (const TObjectPtr<UAssetDefinition>& AssetDef : DefRegistry->GetAllAssetDefinitions())
	{
		const UAssetDefinition_SoundBase* SoundAssetDef = Cast<UAssetDefinition_SoundBase>(AssetDef.Get());

		if (!SoundAssetDef)
		{
			continue;
		}

		FToolMenuSection& SoundSection = AudioPropertiesEditorMenus::FindOrAddSoundToolsSection(*SoundAssetDef);

		SoundSection.AddDynamicEntry("AudioPropertiesSheet_OpenInheritanceTreeForSound", FNewToolMenuSectionDelegate::CreateLambda([this](FToolMenuSection& InSection)
		{
			const UContentBrowserAssetContextMenuContext* Context = InSection.FindContext<UContentBrowserAssetContextMenuContext>();

			if (!Context)
			{
				return;
			}

			const FAssetData* SoundData = Context->SelectedAssets.FindByPredicate([](const FAssetData& AssetData) { return AssetData.IsInstanceOf<USoundBase>(); });

			if (!SoundData)
			{
				return;
			}

			//Found when the menu opens, without loading the sound, so a sound without a sheet shows a disabled entry
			const AudioPropertiesSheetInheritanceTreePrivate::FSoundSheetLookup Lookup = AudioPropertiesSheetInheritanceTreePrivate::FindSheetForSound(*SoundData);
			const bool bCanExecute = Lookup.Sheet.IsValid() || Lookup.bNeedsLoad;

			const TAttribute<FText> Label = LOCTEXT("SoundInheritanceTreeMenu_Label", "Show Inheritance Tree");
			TAttribute<FText> ToolTip = LOCTEXT("SoundInheritanceTreeMenu_NoSheetTooltip", "This sound has no property sheet assigned.");

			if (Lookup.Sheet.IsValid())
			{
				ToolTip = FText::Format(LOCTEXT("SoundInheritanceTreeMenu_Tooltip", "Shows the inheritance tree of {0}, the property sheet assigned to this sound."), FText::FromName(Lookup.Sheet.AssetName));
			}
			else if (Lookup.bNeedsLoad)
			{
				ToolTip = LOCTEXT("SoundInheritanceTreeMenu_NeedsLoadTooltip", "Shows the inheritance tree of the property sheet assigned to this sound. The sound loads when you click, to read its sheet.");
			}

			const FAssetData SelectedSound = *SoundData;

			const FUIAction UIAction(
				FExecuteAction::CreateSPLambda(this, [this, Lookup, SelectedSound]()
				{
					FAssetData SheetData = Lookup.Sheet;

					if (Lookup.bNeedsLoad)
					{
						if (const USoundBase* Sound = Cast<USoundBase>(SelectedSound.GetAsset()))
						{
							SheetData = AudioPropertiesSheetInheritanceTreePrivate::GetSheetAssetDataFromSound(*Sound);
						}
					}

					if (!SheetData.IsValid())
					{
						FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("SoundInheritanceTreeNoSheetDialog", "This sound has no property sheet assigned."));
						return;
					}

					OpenSheetEditors(MakeArrayView(&SheetData, 1));
				}),
				FCanExecuteAction::CreateLambda([bCanExecute]()
				{
					return bCanExecute;
				}));

			InSection.AddMenuEntry("AudioPropertiesSheet_OpenInheritanceTreeForSound", Label, ToolTip, AudioPropertiesSheetInheritanceTreePrivate::GetTreeIcon(), UIAction);
		}));
	}
}

TSharedRef<SDockTab> FAudioPropertiesSheetInheritanceTreeInstantiator::SpawnTab(const FSpawnTabArgs& Args)
{
	//A browse-only tab that is not tied to an asset: pick any sheet with the dropdown or CB Auto-Select
	TSharedRef<SDockTab> NomadTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		.Label(LOCTEXT("InheritanceTree_TabLabel", "Property Sheet Inheritance Tree"));

	//The widget needs its owner tab to host the dockable tree, properties, and details panels
	NomadTab->SetContent(SNew(SAudioPropertiesSheetInheritanceTreeWidget)
		.OwnerTab(NomadTab)
		.OwnerWindow(Args.GetOwnerWindow()));

	return NomadTab;
}

void FAudioPropertiesSheetInheritanceTreeInstantiator::OpenSheetEditors(TConstArrayView<FAssetData> InSheets)
{
	TArray<FSoftObjectPath> SheetPaths;

	for (const FAssetData& Sheet : InSheets)
	{
		SheetPaths.Add(Sheet.ToSoftObjectPath());
	}

	//The subsystem brings up the open editor of a sheet, and opens one new property sheet editor per other sheet
	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorsForAssets(SheetPaths);
}

#undef LOCTEXT_NAMESPACE
