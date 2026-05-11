// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigSelectionFilterExtension.h"

#include "Filters/Filters/SequencerTrackFilter_Selected.h"
#include "Sequencer/ControlRigSelectionUtils.h"

void UControlRigSelectionFilterExtension::EnumerateViewModelsConsideredAsSelected(
	const ISequencer& InSequencer,
	TFunctionRef<EBreakBehavior(const UE::Sequencer::FViewModelPtr&)> InCallback
)
{
	// Preserve the original selected-filter behavior for existing Sequencer filter paths
	UE::ControlRig::EnumerateParentControlChildren(InSequencer
		, [&InCallback](const UE::Sequencer::FViewModelPtr& ViewModel)
		{
			return InCallback(ViewModel) == EBreakBehavior::Continue;
		});
}
