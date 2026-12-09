// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "UObject/NameTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class FStateTreeViewModel;
class UStateTree;
class UStateTreeState;

namespace UE::Workspace
{
	class IWorkspaceEditor;
	struct FWorkspaceDocument;
}

namespace UE::UAF::StateTreeUX
{
	/**
	 * What every UX tab shares: which State Tree it shows and that tree's view model. With a workspace it follows the
	 * focused State Tree document; without one (tests) the tree is set directly. Changes to the tree arrive as bursts
	 * of view model notifications, which callers usually coalesce into one rebuild.
	 */
	class FStateTreeUXBinding : public TSharedFromThis<FStateTreeUXBinding>
	{
	public:
		struct FCallbacks
		{
			/** A different tree (or none) is now shown. */
			FSimpleDelegate OnStateTreeChanged;

			/** The tree's states, nodes or transitions changed, or an undo replaced it. */
			FSimpleDelegate OnContentChanged;

			FSimpleDelegate OnSelectionChanged;
			FSimpleDelegate OnViewStateChanged;
		};

		~FStateTreeUXBinding();

		void Initialize(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditor, FCallbacks InCallbacks);
		void ShowStateTree(UStateTree* InStateTree);

		UStateTree* GetStateTree() const;
		TSharedPtr<FStateTreeViewModel> GetViewModel() const;
		TWeakPtr<UE::Workspace::IWorkspaceEditor> GetWorkspaceEditor() const;

		/** The workspace last showing this tree, if it is still open. */
		static TSharedPtr<UE::Workspace::IWorkspaceEditor> FindWorkspaceEditor(const UStateTree* StateTree);

		/** Opens or focuses a tab ("VariablesTab", "FunctionsTab") in the workspace last showing this tree. False when it is in none. */
		static bool InvokeWorkspaceTab(const UStateTree* StateTree, FName TabName);

	private:
		void HandleFocusedDocumentChanged(const UE::Workspace::FWorkspaceDocument& InDocument);
		void BindViewModel();
		void UnbindViewModel();
		void HandleTransitionSelectionChanged();

		TWeakPtr<UE::Workspace::IWorkspaceEditor> WeakWorkspaceEditor;
		TWeakObjectPtr<UStateTree> WeakStateTree;
		TWeakPtr<FStateTreeViewModel> WeakViewModel;
		FCallbacks Callbacks;
	};
}
