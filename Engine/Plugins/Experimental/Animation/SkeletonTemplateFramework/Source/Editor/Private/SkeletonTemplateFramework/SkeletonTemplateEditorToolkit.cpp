// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonTemplateFramework/SkeletonTemplateEditorToolkit.h"

#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SkeletonTemplateFramework/SkeletonTemplate.h"
#include "SkeletonTemplateFramework/SkeletonTemplateNamedAttributesEditor.h"
#include "SkeletonTemplateFramework/SkeletonTemplateNamedAttributeSetsEditor.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "SkeletonTemplateEditorToolkit"

namespace UE::Anim::STF
{
	struct FEditorTabs
	{
		static const FName AttributesId;
		static const FName AttributeSetsId;
		static const FName TableViewId;
		static const FName DetailsId;
	};
}

const FName UE::Anim::STF::FEditorTabs::AttributesId(TEXT("Attributes"));
const FName UE::Anim::STF::FEditorTabs::AttributeSetsId(TEXT("AttributeSets"));
const FName UE::Anim::STF::FEditorTabs::TableViewId(TEXT("TableView"));
const FName UE::Anim::STF::FEditorTabs::DetailsId(TEXT("Details"));

void FSkeletonTemplateEditorToolkit::InitEditor(const TArray<UObject*>& InObjects)
{
	using namespace UE::Anim::STF;

	check(!InObjects.IsEmpty())
	SkeletonTemplate = CastChecked<USkeletonTemplate>(InObjects[0]);

	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("SkeletonTemplateEditorLayout")
		->AddArea
		(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Vertical)
				->SetSizeCoefficient(0.25f)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(FEditorTabs::AttributesId, ETabState::OpenedTab)
				)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.5f)
					->AddTab(FEditorTabs::AttributeSetsId, ETabState::OpenedTab)
				)
			)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.5f)
				->AddTab(FEditorTabs::TableViewId, ETabState::OpenedTab)
			)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.25f)
				->AddTab(FEditorTabs::DetailsId, ETabState::OpenedTab)
			)
		);

	FAssetEditorToolkit::InitAssetEditor(EToolkitMode::Standalone, {}, "SkeletonTemplateEditor", Layout, true, true, InObjects);
}

void FSkeletonTemplateEditorToolkit::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	using namespace UE::Anim::STF;

	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenuCategory", "Skeleton Template Editor"));
	TSharedRef<FWorkspaceItem> WorkspaceMenuCategoryRef = WorkspaceMenuCategory.ToSharedRef();

	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);
	
	InTabManager->RegisterTabSpawner(FEditorTabs::AttributesId, FOnSpawnTab::CreateSP(this, &FSkeletonTemplateEditorToolkit::SpawnTabAttributes))
		.SetDisplayName(LOCTEXT("AttributesTabMenu_Description", "Attributes"))
		.SetTooltipText(LOCTEXT("AttributesTabMenu_ToolTip", "Shows the attributes panel"))
		.SetGroup(WorkspaceMenuCategoryRef)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Outliner"));

	InTabManager->RegisterTabSpawner(FEditorTabs::AttributeSetsId, FOnSpawnTab::CreateSP(this, &FSkeletonTemplateEditorToolkit::SpawnTabAttributeSets))
		.SetDisplayName(LOCTEXT("AttributeSetsTabMenu_Description", "Attribute Sets"))
		.SetTooltipText(LOCTEXT("AttributeSetsTabMenu_ToolTip", "Shows the attribute sets panel"))
		.SetGroup(WorkspaceMenuCategoryRef)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Outliner"));
	
	InTabManager->RegisterTabSpawner(FEditorTabs::TableViewId, FOnSpawnTab::CreateSP(this, &FSkeletonTemplateEditorToolkit::SpawnTabTableView))
		.SetDisplayName(LOCTEXT("TableViewTabMenu_Description", "Table View"))
		.SetTooltipText(LOCTEXT("TableViewTabMenu_ToolTip", "Shows the table view panel"))
		.SetGroup(WorkspaceMenuCategoryRef);

	InTabManager->RegisterTabSpawner(FEditorTabs::DetailsId, FOnSpawnTab::CreateSP(this, &FSkeletonTemplateEditorToolkit::SpawnTabDetails))
		.SetDisplayName(LOCTEXT("DetailsTabMenu_Description", "Details"))
		.SetTooltipText(LOCTEXT("DetailsTabMenu_Tooltip", "Shows the details panel"))
		.SetGroup(WorkspaceMenuCategoryRef)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));
}

void FSkeletonTemplateEditorToolkit::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	using namespace UE::Anim::STF;

	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);

	InTabManager->UnregisterTabSpawner(FEditorTabs::AttributesId);
	InTabManager->UnregisterTabSpawner(FEditorTabs::TableViewId);
	InTabManager->UnregisterTabSpawner(FEditorTabs::DetailsId);
}

FName FSkeletonTemplateEditorToolkit::GetToolkitFName() const
{
	return "SkeletonTemplateEditor";
}

FText FSkeletonTemplateEditorToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("ToolkitName", "Skeleton Template Editor");
}

FString FSkeletonTemplateEditorToolkit::GetWorldCentricTabPrefix() const
{
	return "SkeletonTemplateEditor";
}

FLinearColor FSkeletonTemplateEditorToolkit::GetWorldCentricTabColorScale() const
{
	return FLinearColor::White;
}

TSharedRef<SDockTab> FSkeletonTemplateEditorToolkit::SpawnTabAttributes(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		[
			SAssignNew(AttributesTreeView, UE::Anim::STF::SAttributesTreeView, SkeletonTemplate)
		];
}

TSharedRef<SDockTab> FSkeletonTemplateEditorToolkit::SpawnTabAttributeSets(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		[
			SAssignNew(AttributeSetsTreeView, UE::Anim::STF::SAttributeSetsTreeView, SkeletonTemplate)
		];
}

TSharedRef<SDockTab> FSkeletonTemplateEditorToolkit::SpawnTabTableView(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab);
}

TSharedRef<SDockTab> FSkeletonTemplateEditorToolkit::SpawnTabDetails(const FSpawnTabArgs& Args)
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	
	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObjects(TArray<UObject*>{ SkeletonTemplate });
	
	return SNew(SDockTab)
		[
			DetailsView.ToSharedRef()
		];
}

#undef LOCTEXT_NAMESPACE