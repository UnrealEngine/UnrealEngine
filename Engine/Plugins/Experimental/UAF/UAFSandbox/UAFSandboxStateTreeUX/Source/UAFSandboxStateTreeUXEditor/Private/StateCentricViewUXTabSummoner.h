// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WorkflowOrientedApp/WorkflowTabFactory.h"

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::StateTreeUX
{
	/** Shared shape of the prototype tabs: a singleton whose body follows the workspace's focused State Tree. */
	struct FStateTreeUXTabSummoner : public FWorkflowTabFactory
	{
		FStateTreeUXTabSummoner(FName InTabId, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp);

	protected:
		virtual TSharedRef<SWidget> MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const = 0;

	private:
		//~ FWorkflowTabFactory
		virtual TSharedRef<SWidget> CreateTabBody(const FWorkflowTabSpawnInfo& Info) const override;
		virtual FText GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const override;

		TWeakPtr<UE::Workspace::IWorkspaceEditor> WeakWorkspaceEditor;
	};

	/** Spawns the "State Centric View (UX)" tab in a UAF workspace. */
	struct FStateCentricViewUXTabSummoner : public FStateTreeUXTabSummoner
	{
		static const FLazyName TabId;

		explicit FStateCentricViewUXTabSummoner(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp);

	private:
		virtual TSharedRef<SWidget> MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const override;
	};

	/** Spawns the "State Graph (UX)" tab in a UAF workspace. */
	struct FStateGraphUXTabSummoner : public FStateTreeUXTabSummoner
	{
		static const FLazyName TabId;

		explicit FStateGraphUXTabSummoner(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp);

	private:
		virtual TSharedRef<SWidget> MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const override;
	};

	/** Spawns the greyed "AnimOps (UX)" placeholder tab, listed in the Window menu but not opened by default. */
	struct FAnimOpsUXTabSummoner : public FStateTreeUXTabSummoner
	{
		static const FLazyName TabId;

		explicit FAnimOpsUXTabSummoner(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp);

	private:
		virtual TSharedRef<SWidget> MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const override;
	};

	/** Spawns the "State Tree Outliner (UX)" tab in a UAF workspace. */
	struct FStateTreeOutlinerUXTabSummoner : public FStateTreeUXTabSummoner
	{
		static const FLazyName TabId;

		explicit FStateTreeOutlinerUXTabSummoner(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InHostingApp);

	private:
		virtual TSharedRef<SWidget> MakeBody(const TSharedRef<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor) const override;
	};
}
