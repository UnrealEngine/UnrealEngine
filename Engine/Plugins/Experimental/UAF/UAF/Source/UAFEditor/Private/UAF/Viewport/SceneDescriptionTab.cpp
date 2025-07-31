// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneDescriptionTab.h"

#include "SViewportSceneDescription.h"
#include "IWorkspaceEditor.h"

#define LOCTEXT_NAMESPACE "FUAFViewportSceneDescriptionTabSummoner"

const FLazyName ViewportSceneDescriptionTabName("ViewportSceneDescriptionTab");

namespace UE::UAF::Editor
{
	FUAFViewportSceneDescriptionTabSummoner::FUAFViewportSceneDescriptionTabSummoner(TSharedPtr<UE::Workspace::IWorkspaceEditor> InHostingApp)
	: FWorkflowTabFactory(ViewportSceneDescriptionTabName, StaticCastSharedPtr<FAssetEditorToolkit>(InHostingApp))
	{	
		TabLabel = LOCTEXT("TabLabel", "Viewport Scene");
		TabIcon = FSlateIcon("EditorStyle", "LevelEditor.Tabs.Outliner");
		ViewMenuDescription = LOCTEXT("TabMenuDescription", "Viewport Scene");
		ViewMenuTooltip = LOCTEXT("TabToolTip", "Shows the Viewport Scene configuration tab.");
		bIsSingleton = true;

		Widget = SNew(SViewportSceneDescription, InHostingApp);
	}

	TSharedRef<SWidget> FUAFViewportSceneDescriptionTabSummoner::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
	{
		return Widget.ToSharedRef();
	}

	FText FUAFViewportSceneDescriptionTabSummoner::GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const
	{
		return LOCTEXT("TabToolTipText", "Viewport Scene");
	}
}

#undef LOCTEXT_NAMESPACE