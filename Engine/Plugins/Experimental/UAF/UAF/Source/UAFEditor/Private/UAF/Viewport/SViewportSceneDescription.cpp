// Copyright Epic Games, Inc. All Rights Reserved.

#include "SViewportSceneDescription.h"

#include "IWorkspaceEditor.h"
#include "UAF/Viewport/ViewportSceneDescription.h"
#include "PropertyEditorModule.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"

namespace UE::UAF::Editor
{
	void SViewportSceneDescription::Construct(const FArguments& InArgs, TSharedPtr<FAssetEditorToolkit> InAssetEditorToolkit)
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.bAllowFavoriteSystem = false;
		DetailsViewArgs.bShowOptions = false;
		DetailsViewArgs.bShowObjectLabel = false;
		DetailsViewArgs.bHideSelectionTip = true;
		
		TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
		
		ChildSlot
		[
			DetailsView
		];

		const TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = StaticCastSharedPtr<UE::Workspace::IWorkspaceEditor>(InAssetEditorToolkit);

		UUAFViewportSceneDescription* SceneDescription = Cast<UUAFViewportSceneDescription>(WorkspaceEditor->GetSceneDescription());
		if (!SceneDescription)
		{
			SceneDescription = NewObject<UUAFViewportSceneDescription>(GetTransientPackage());
			WorkspaceEditor->SetSceneDescription(SceneDescription);
		}
		
		DetailsView->SetObject(SceneDescription);
	}
}
