// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorkflowOrientedApp/WorkflowTabFactory.h"

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::Editor
{
	struct FUAFViewportSceneDescriptionTabSummoner : public FWorkflowTabFactory
	{
		FUAFViewportSceneDescriptionTabSummoner(TSharedPtr<UE::Workspace::IWorkspaceEditor> InHostingApp);

	private:
		// FWorkflowTabFactory interface
		virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override;
		virtual FText GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const override;

		// The widget this tab spawner wraps
		TSharedPtr<class SCompoundWidget> Widget;
	};
}