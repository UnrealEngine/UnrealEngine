// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlendMaskEditorToolkit_Abstract.h"

#include "HierarchyTableEditorModule.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SAbstractBlendMaskView.h"
#include "ToolMenus.h"
#include "UAF/BlendMask/UAFAbstractBlendMask.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "BlendMaskEditorToolkit_Abstract"

namespace UE::UAF
{

FText FBlendMaskEditorToolkit_Abstract::GetBaseToolkitName() const
{
	return LOCTEXT("ToolkitName", "Blend Mask Editor");
}

void FBlendMaskEditorToolkit_Abstract::InitEditor(const TArray<UObject*>& InObjects)
{
	BlendMask = CastChecked<UUAFAbstractBlendMask>(InObjects[0]);
	
	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("BlendMaskEditorToolkit_Abstract")
		->AddArea
		(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.7f)
				->AddTab("BlendMaskEditorTreeTab", ETabState::OpenedTab)
			)
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(0.3f)
				->AddTab("BlendMaskEditorDetailsTab", ETabState::OpenedTab)
			)
		);

	FAssetEditorToolkit::InitAssetEditor(EToolkitMode::Standalone, {}, "BlendMaskEditor_Abstract", Layout, true, true, InObjects);

	ExtendToolbar();
}

void FBlendMaskEditorToolkit_Abstract::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("BlendMaskEditor_Abstract", "Blend Mask Editor"));

	// Tree view
	InTabManager->RegisterTabSpawner("BlendMaskEditorTreeTab", FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
		{
			return SNew(SDockTab)
				[
					SNew(Editor::SAbstractBlendMaskView)
					.BlendMask(BlendMask)
				];
		}))
		.SetDisplayName(LOCTEXT("BlendMask", "Blend Mask"))
		.SetGroup(WorkspaceMenuCategory.ToSharedRef());

	// Details panel
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		
		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
		DetailsView->SetObjects(TArray<UObject*>{ BlendMask });

		InTabManager->RegisterTabSpawner("BlendMaskEditorDetailsTab", FOnSpawnTab::CreateLambda([=](const FSpawnTabArgs&)
			{
				return SNew(SDockTab)
					[
						DetailsView
					];
			}))
			.SetDisplayName(INVTEXT("Details"))
			.SetGroup(WorkspaceMenuCategory.ToSharedRef());
	}
}

void FBlendMaskEditorToolkit_Abstract::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
{
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
	InTabManager->UnregisterTabSpawner("BlendMaskEditorTreeTab");
	InTabManager->UnregisterTabSpawner("BlendMaskEditorDetailsTab");
}

void FBlendMaskEditorToolkit_Abstract::OnSkeletonHierarchyChanged()
{
}

void FBlendMaskEditorToolkit_Abstract::ExtendToolbar()
{
}

}

#undef LOCTEXT_NAMESPACE