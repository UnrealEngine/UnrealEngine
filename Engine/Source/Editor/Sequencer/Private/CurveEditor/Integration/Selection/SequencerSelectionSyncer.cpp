// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerSelectionSyncer.h"

#include "CurveEditor.h"
#include "Sequencer.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/Views/CurveEditor/SelectionSyncUtils.h"
#include "Misc/ScopeExit.h"
#include "MVVM/Views/SOutlinerView.h"

namespace UE::Sequencer
{
FSequencerSelectionSyncer::FSequencerSelectionSyncer(
	const FCurveModelSyncer& InCurveModelSyncer,
	const TSharedRef<FCurveEditor>& InCurveEditor,
	TWeakPtr<FSequencer> InWeakSequencer
	)
	: CurveModelSyncer(InCurveModelSyncer)
	, CurveEditor(InCurveEditor)
	, WeakSequencer(MoveTemp(InWeakSequencer))
{
	if (FCurveEditorTree* Tree = CurveEditor->GetTree(); ensure(Tree))
	{
		Tree->Events.OnSelectionChanged.AddRaw(this, &FSequencerSelectionSyncer::OnCurveEditorSelectionChanged);
	}
}

FSequencerSelectionSyncer::~FSequencerSelectionSyncer()
{
	if (FCurveEditorTree* Tree = CurveEditor->GetTree())
	{
		Tree->Events.OnSelectionChanged.RemoveAll(this);
	}
}

void FSequencerSelectionSyncer::OnCurveEditorSelectionChanged()
{
	const TSharedPtr<FSequencer> Sequencer = WeakSequencer.Pin();
	FCurveEditorTree* Tree = CurveEditor->GetTree();
	
	USequencerSettings* Settings = Sequencer ? Sequencer->GetSequencerSettings() : nullptr;
	const bool bIsEnabled = Settings && Settings->ShouldSyncOutlinerSelectionToCurveEditor();
	
	if (SyncSuspension.IsSuspended() || !bIsEnabled || !ensure(Tree) || !ensure(Sequencer))
	{
		return;
	}
	
	OnStartSyncDelegate.Broadcast();
	ON_SCOPE_EXIT{ OnEndSyncDelegate.Broadcast(); };
	
	FSequencerSelection& TargetSelection = Sequencer->GetSelection();
	ApplyCurveEditorToSequencer(TargetSelection, *Tree, CurveModelSyncer);
	ExpandSelectedSequencerItems(TargetSelection);
	
	// This is needed to apply the expansion state by causing SOutlinerView::Refresh.
	Sequencer->RefreshTree();
	
	// If the user clicked a single item, show it in the UI
	const TSet<TWeakViewModelPtr<IOutlinerExtension>>& Selected = TargetSelection.Outliner.GetSelected();
	if (Selected.Num() == 1)
	{
		const TWeakViewModelPtr<IOutlinerExtension> FirstSelected = *Selected.CreateConstIterator();
		Sequencer->GetOutlinerViewWidget()->RequestScrollIntoView(FirstSelected);
	}
}
} // namespace UE::Sequencer
