// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeUXBinding.h"
#include "Containers/Map.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"

#include "AnimNextStateTree.h"
#include "Editor.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "StateTree.h"
#include "StateTreeEditingSubsystem.h"
#include "StateTreeState.h"
#include "StateTreeUXSelection.h"
#include "StateTreeViewModel.h"

namespace UE::UAF::StateTreeUX
{
FStateTreeUXBinding::~FStateTreeUXBinding()
{
	UnbindViewModel();
	if (const TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = WeakWorkspaceEditor.Pin())
	{
		WorkspaceEditor->OnFocusedDocumentChanged().RemoveAll(this);
	}
}

void FStateTreeUXBinding::Initialize(const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditor, FCallbacks InCallbacks)
{
	Callbacks = MoveTemp(InCallbacks);
	WeakWorkspaceEditor = InWorkspaceEditor;
	if (InWorkspaceEditor.IsValid())
	{
		InWorkspaceEditor->OnFocusedDocumentChanged().AddSP(this, &FStateTreeUXBinding::HandleFocusedDocumentChanged);
		HandleFocusedDocumentChanged(InWorkspaceEditor->GetFocusedWorkspaceDocument());
	}
}

namespace Private
{
	TMap<TWeakObjectPtr<const UStateTree>, TWeakPtr<UE::Workspace::IWorkspaceEditor>>& GetWorkspaceByTree()
	{
		static TMap<TWeakObjectPtr<const UStateTree>, TWeakPtr<UE::Workspace::IWorkspaceEditor>> WorkspaceByTree;
		return WorkspaceByTree;
	}
}

TSharedPtr<UE::Workspace::IWorkspaceEditor> FStateTreeUXBinding::FindWorkspaceEditor(const UStateTree* StateTree)
{
	const TWeakPtr<UE::Workspace::IWorkspaceEditor>* WeakEditor = Private::GetWorkspaceByTree().Find(StateTree);
	return WeakEditor ? WeakEditor->Pin() : nullptr;
}

bool FStateTreeUXBinding::InvokeWorkspaceTab(const UStateTree* StateTree, FName TabName)
{
	const TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = FindWorkspaceEditor(StateTree);
	if (!WorkspaceEditor.IsValid() || !WorkspaceEditor->GetTabManager().IsValid())
	{
		return false;
	}
	return WorkspaceEditor->GetTabManager()->TryInvokeTab(FTabId(TabName)).IsValid();
}

void FStateTreeUXBinding::ShowStateTree(UStateTree* InStateTree)
{
	if (InStateTree && WeakWorkspaceEditor.IsValid())
	{
		Private::GetWorkspaceByTree().Add(InStateTree, WeakWorkspaceEditor);
	}

	if (InStateTree == WeakStateTree.Get() && WeakViewModel.IsValid())
	{
		return;
	}

	UnbindViewModel();
	WeakStateTree = InStateTree;
	WeakViewModel.Reset();
	if (InStateTree && GEditor)
	{
		if (UStateTreeEditingSubsystem* EditingSubsystem = GEditor->GetEditorSubsystem<UStateTreeEditingSubsystem>())
		{
			WeakViewModel = EditingSubsystem->FindOrAddViewModel(InStateTree);
			BindViewModel();
		}
	}
	Callbacks.OnStateTreeChanged.ExecuteIfBound();
}

UStateTree* FStateTreeUXBinding::GetStateTree() const
{
	return WeakStateTree.Get();
}

TSharedPtr<FStateTreeViewModel> FStateTreeUXBinding::GetViewModel() const
{
	return WeakViewModel.Pin();
}

TWeakPtr<UE::Workspace::IWorkspaceEditor> FStateTreeUXBinding::GetWorkspaceEditor() const
{
	return WeakWorkspaceEditor;
}

void FStateTreeUXBinding::HandleFocusedDocumentChanged(const UE::Workspace::FWorkspaceDocument& InDocument)
{
	const TSharedPtr<UE::Workspace::IWorkspaceEditor> WorkspaceEditor = WeakWorkspaceEditor.Pin();
	if (!WorkspaceEditor.IsValid())
	{
		return;
	}

	// Keep showing the last State Tree while another kind of document (a variables asset, a graph) has focus
	const UE::Workspace::FWorkspaceDocument& StateTreeDocument = WorkspaceEditor->GetFocusedDocumentOfClass(UAnimNextStateTree::StaticClass());
	if (const UAnimNextStateTree* AnimNextStateTree = StateTreeDocument.GetTypedObject<UAnimNextStateTree>())
	{
		ShowStateTree(AnimNextStateTree->StateTree);
	}
	else if (!WeakStateTree.IsValid())
	{
		ShowStateTree(nullptr);
	}
}

void FStateTreeUXBinding::BindViewModel()
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin();
	if (!ViewModel.IsValid())
	{
		return;
	}

	auto ContentChanged = [this]() { Callbacks.OnContentChanged.ExecuteIfBound(); };
	ViewModel->GetOnAssetChanged().AddSPLambda(this, ContentChanged);
	ViewModel->GetOnStatesChanged().AddSPLambda(this, [ContentChanged](const TSet<UStateTreeState*>&, const FPropertyChangedEvent&) { ContentChanged(); });
	ViewModel->GetOnStateAdded().AddSPLambda(this, [ContentChanged](UStateTreeState*, UStateTreeState*) { ContentChanged(); });
	ViewModel->GetOnStatesRemoved().AddSPLambda(this, [ContentChanged](const TSet<UStateTreeState*>&) { ContentChanged(); });
	ViewModel->GetOnStatesMoved().AddSPLambda(this, [ContentChanged](const TSet<UStateTreeState*>&, const TSet<UStateTreeState*>&) { ContentChanged(); });
	ViewModel->GetOnStateNodesChanged().AddSPLambda(this, [ContentChanged](const UStateTreeState*) { ContentChanged(); });

	FStateTreeTransitionViewModel& Transitions = ViewModel->GetTransitionViewModel();
	Transitions.GetOnTransitionsAdded().AddSPLambda(this, [ContentChanged](const UStateTreeState*, const TSet<FGuid>&) { ContentChanged(); });
	Transitions.GetOnTransitionsRemoved().AddSPLambda(this, [ContentChanged](const UStateTreeState*, const TSet<FGuid>&) { ContentChanged(); });
	Transitions.GetOnTransitionsMoved().AddSPLambda(this, [ContentChanged](const UStateTreeState*, const TSet<FGuid>&) { ContentChanged(); });
	Transitions.GetOnTransitionModified().AddSPLambda(this, [ContentChanged](const UStateTreeState*, const FGuid&) { ContentChanged(); });

	ViewModel->GetOnSelectionChanged().AddSPLambda(this, [this](const TArray<TWeakObjectPtr<UStateTreeState>>&)
	{
		const UStateTree* StateTree = WeakStateTree.Get();
		if (StateTree && !TransitionSelection::IsSelecting())
		{
			TransitionSelection::Clear(*StateTree);
		}
		Callbacks.OnSelectionChanged.ExecuteIfBound();
	});
	TransitionSelection::OnChanged().AddSP(this, &FStateTreeUXBinding::HandleTransitionSelectionChanged);
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	ViewModel->GetOnViewStateChanged().AddSPLambda(this, [this](UStateTreeState*) { Callbacks.OnViewStateChanged.ExecuteIfBound(); });
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

void FStateTreeUXBinding::UnbindViewModel()
{
	// Global, so it outlives the view model
	TransitionSelection::OnChanged().RemoveAll(this);
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = WeakViewModel.Pin())
	{
		ViewModel->GetOnAssetChanged().RemoveAll(this);
		ViewModel->GetOnStatesChanged().RemoveAll(this);
		ViewModel->GetOnStateAdded().RemoveAll(this);
		ViewModel->GetOnStatesRemoved().RemoveAll(this);
		ViewModel->GetOnStatesMoved().RemoveAll(this);
		ViewModel->GetOnStateNodesChanged().RemoveAll(this);
		ViewModel->GetOnSelectionChanged().RemoveAll(this);
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		ViewModel->GetOnViewStateChanged().RemoveAll(this);
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		FStateTreeTransitionViewModel& Transitions = ViewModel->GetTransitionViewModel();
		Transitions.GetOnTransitionsAdded().RemoveAll(this);
		Transitions.GetOnTransitionsRemoved().RemoveAll(this);
		Transitions.GetOnTransitionsMoved().RemoveAll(this);
		Transitions.GetOnTransitionModified().RemoveAll(this);
	}
}

void FStateTreeUXBinding::HandleTransitionSelectionChanged()
{
	Callbacks.OnSelectionChanged.ExecuteIfBound();
}
}
