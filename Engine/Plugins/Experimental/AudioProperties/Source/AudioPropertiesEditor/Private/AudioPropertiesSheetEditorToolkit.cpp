// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioPropertiesSheetEditorToolkit.h"

#include "AssetRegistry/AssetData.h"
#include "AudioPropertiesEditorModule.h"
#include "AudioPropertiesSheet.h"
#include "SAudioPropertiesSheetInheritanceTreeWidget.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "AudioPropertiesSheetEditorToolkit"

namespace AudioPropertiesSheetEditorToolkit
{
	static const FName AppIdentifier = "AudioPropertiesSheetEditorApp";
	static const FName TreeTabId = "AudioPropertiesSheetEditor_Tree";
	static const FName PropertiesTabId = "AudioPropertiesSheetEditor_Properties";
	static const FName DetailsTabId = "AudioPropertiesSheetEditor_Details";

	//Change the version when the default layout changes, so users get the new default
	static const FName LayoutName = "Standalone_AudioPropertiesSheetEditor_Layout_v2";
}

void FAudioPropertiesSheetEditorToolkit::InitEditor(const EToolkitMode::Type InMode, const TSharedPtr<IToolkitHost>& InToolkitHost, UAudioPropertiesSheetAsset* InSheet)
{
	using namespace AudioPropertiesSheetEditorToolkit;

	check(InSheet);

	TreeWidget = SNew(SAudioPropertiesSheetInheritanceTreeWidget)
		.SelectedSheet(FAssetData(InSheet))
		.OnSelectedSheetChanged(this, &FAudioPropertiesSheetEditorToolkit::OnSelectedSheetChanged);

	//The tree takes the left half, and the right half has the details panel on top and the properties panel below
	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout(LayoutName)
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.5f)
				->AddTab(TreeTabId, ETabState::OpenedTab)
			)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.5f)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(DetailsTabId, ETabState::OpenedTab)
				)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(PropertiesTabId, ETabState::OpenedTab)
				)
			)
		);

	InitAssetEditor(InMode, InToolkitHost, AppIdentifier, Layout, true, true, InSheet);
}

void FAudioPropertiesSheetEditorToolkit::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace AudioPropertiesSheetEditorToolkit;

	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenuCategory", "Property Sheet Editor"));

	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(TreeTabId, FOnSpawnTab::CreateSP(this, &FAudioPropertiesSheetEditorToolkit::SpawnTreeTab))
		.SetDisplayName(LOCTEXT("TreeTabLabel", "Inheritance Tree"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(PropertiesTabId, FOnSpawnTab::CreateSP(this, &FAudioPropertiesSheetEditorToolkit::SpawnPropertiesTab))
		.SetDisplayName(LOCTEXT("PropertiesTabLabel", "Properties"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(DetailsTabId, FOnSpawnTab::CreateSP(this, &FAudioPropertiesSheetEditorToolkit::SpawnDetailsTab))
		.SetDisplayName(LOCTEXT("DetailsTabLabel", "Details"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());
}

void FAudioPropertiesSheetEditorToolkit::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace AudioPropertiesSheetEditorToolkit;

	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

	InTabManager->UnregisterTabSpawner(TreeTabId);
	InTabManager->UnregisterTabSpawner(PropertiesTabId);
	InTabManager->UnregisterTabSpawner(DetailsTabId);
}

FName FAudioPropertiesSheetEditorToolkit::GetToolkitFName() const
{
	return "AudioPropertiesSheetEditor";
}

FText FAudioPropertiesSheetEditorToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("BaseToolkitName", "Property Sheet Editor");
}

FString FAudioPropertiesSheetEditorToolkit::GetWorldCentricTabPrefix() const
{
	return LOCTEXT("WorldCentricTabPrefix", "Property Sheet ").ToString();
}

FLinearColor FAudioPropertiesSheetEditorToolkit::GetWorldCentricTabColorScale() const
{
	return FLinearColor(AudioPropertiesEditorModule::AssetColor);
}

TSharedRef<SDockTab> FAudioPropertiesSheetEditorToolkit::SpawnTreeTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("TreeTabLabel", "Inheritance Tree"))
		[
			TreeWidget.ToSharedRef()
		];
}

TSharedRef<SDockTab> FAudioPropertiesSheetEditorToolkit::SpawnPropertiesTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("PropertiesTabLabel", "Properties"))
		[
			TreeWidget->GetPropertiesPanel()
		];
}

TSharedRef<SDockTab> FAudioPropertiesSheetEditorToolkit::SpawnDetailsTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		.Label(LOCTEXT("DetailsTabLabel", "Details"))
		[
			TreeWidget->GetDetailsPanel()
		];
}

void FAudioPropertiesSheetEditorToolkit::OnSelectedSheetChanged(const FAssetData& InNewSheet)
{
	UAudioPropertiesSheetAsset* NewSheet = Cast<UAudioPropertiesSheetAsset>(InNewSheet.GetAsset());

	if (!NewSheet || GetEditingObjects().Contains(NewSheet))
	{
		return;
	}

	//Add the new sheet before removing the old ones, so the editor never has zero edited objects
	const TArray<UObject*> PreviousObjects = GetEditingObjects();
	AddEditingObject(NewSheet);

	for (UObject* PreviousObject : PreviousObjects)
	{
		RemoveEditingObject(PreviousObject);
	}
}

#undef LOCTEXT_NAMESPACE
