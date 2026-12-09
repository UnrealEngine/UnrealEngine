// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationRewindToolbar.h"

#include "Framework/Commands/UIAction.h"
#include "NavigationEventReadModel.h"
#include "NavigationMeshActivity.h"
#include "NavigationRewindSettings.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "NavigationRewindToolbar"

namespace UE::Navigation::Rewind
{
	static const FName RewindToolBarName("RewindDebugger.ToolBar");
	static const FName NavigationSectionName("NavigationControls");
}

FNavigationRewindToolbar::FNavigationRewindToolbar(TSharedRef<FNavigationEventReadModel> InModel)
	: Model(InModel)
{
	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FNavigationRewindToolbar::AddToToolBar));
}

FNavigationRewindToolbar::~FNavigationRewindToolbar()
{
	UToolMenus::UnRegisterStartupCallback(this);
	if (UToolMenus* const Menus = UToolMenus::TryGet())
	{
		if (UToolMenu* const ToolBar = Menus->FindMenu(UE::Navigation::Rewind::RewindToolBarName))
		{
			ToolBar->RemoveSection(UE::Navigation::Rewind::NavigationSectionName);
		}
	}
}

FText FNavigationRewindToolbar::GetLabel()
{
	return LOCTEXT("Label", "Navigation");
}

bool FNavigationRewindToolbar::IsEntryVisible()
{
	const UNavigationRewindSettings* const Settings = GetDefault<UNavigationRewindSettings>();
	return Settings && Settings->bShowToolbarEntry;
}

FText FNavigationRewindToolbar::GetToolTip() const
{
	return HasData() ? LOCTEXT("ToolTip", "Choose the navmesh Navigation Insights draws and inspects")
		: LOCTEXT("NoDataToolTip", "No navigation data in use yet");
}

bool FNavigationRewindToolbar::HasData() const
{
	// Enabled exactly when the menu would list a navmesh, so the button and both dropdowns agree.
	if (!Model->HasUsedMesh())
	{
		return false;
	}

	TArray<FNavigationMeshEntry> Entries;
	UE::Navigation::Rewind::GatherNavmeshChoices(*Model, Model->MeshSync.LastSyncedId, Entries);
	return !Entries.IsEmpty();
}

void FNavigationRewindToolbar::AddToToolBar()
{
	UToolMenu* const ToolBar = UToolMenus::Get()->ExtendMenu(UE::Navigation::Rewind::RewindToolBarName);
	FToolMenuSection& Section = ToolBar->AddSection(UE::Navigation::Rewind::NavigationSectionName, FText::GetEmpty(),
		FToolMenuInsert("CameraControls", EToolMenuInsertType::After));
	FToolMenuEntry Entry = FToolMenuEntry::InitComboButton("NavigationMesh",
		FUIAction(FExecuteAction(), FCanExecuteAction::CreateRaw(this, &FNavigationRewindToolbar::HasData)),
		FNewToolMenuDelegate::CreateRaw(this, &FNavigationRewindToolbar::MakeMenu),
		TAttribute<FText>::CreateStatic(&FNavigationRewindToolbar::GetLabel),
		TAttribute<FText>::CreateRaw(this, &FNavigationRewindToolbar::GetToolTip));
	Entry.Visibility = FToolMenuVisibilityChoice(TAttribute<bool>::CreateStatic(&FNavigationRewindToolbar::IsEntryVisible));
	Section.AddEntry(Entry);
}

void FNavigationRewindToolbar::MakeMenu(UToolMenu* Menu)
{
	TArray<FNavigationMeshEntry> Entries;
	UE::Navigation::Rewind::GatherNavmeshChoices(*Model, Model->MeshSync.LastSyncedId, Entries);
	const TSharedRef<FNavigationEventReadModel> ReadModel = Model;
	FToolMenuSection& Section = Menu->AddSection("Navmeshes", LOCTEXT("NavmeshesSection", "Navmeshes"));
	for (const FNavigationMeshEntry& Entry : Entries)
	{
		const RewindDebugger::FObjectId ObjectId = Entry.ObjectId;
		Section.AddMenuEntry(NAME_None, FText::FromString(Entry.GetLabel()), FText::GetEmpty(), FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([ReadModel, ObjectId]()
				{
					UE::Navigation::Rewind::PickMesh(*ReadModel, ObjectId);
				}), FCanExecuteAction(), FIsActionChecked::CreateLambda([ReadModel, ObjectId]()
				{
					return ReadModel->MeshSync.LastSyncedId == ObjectId.GetMainId();
				})),
			EUserInterfaceActionType::RadioButton);
	}
}

#undef LOCTEXT_NAMESPACE
