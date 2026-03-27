// Copyright Epic Games, Inc. All Rights Reserved.

#include "LinkedFilteringViewUtils.h"

#include "Filters/Linking/Mode/ILinkedFilterViewModel.h"
#include "Misc/ConsoleVariables.h"
#include "Templates/SharedPointer.h"

namespace UE::Sequencer
{
void ToggleLinkedFiltering(TWeakPtr<ILinkedFilterViewModel> InWeakViewModel)
{
	const TSharedPtr<ILinkedFilterViewModel> ViewModelPin = InWeakViewModel.Pin();
	if (!ViewModelPin)
	{
		return;
	}
	
	static_assert(static_cast<int32>(ELinkedFilterMode::Count) == 2, "Update this switch");
	switch (ViewModelPin->GetFilterMode())
	{
	case ELinkedFilterMode::Linked: ViewModelPin->SetFilterMode(ELinkedFilterMode::Instanced); break;
	case ELinkedFilterMode::Instanced: ViewModelPin->SetFilterMode(ELinkedFilterMode::Linked); break;
	default: checkNoEntry(); break;
	}
}

bool IsLinkedFilteringActionChecked(TWeakPtr<ILinkedFilterViewModel> InWeakViewModel)
{
	const TSharedPtr<ILinkedFilterViewModel> ViewModelPin = InWeakViewModel.Pin();
	return ViewModelPin && ViewModelPin->GetFilterMode() == ELinkedFilterMode::Linked;
}

// TODO UE-371833: Remove CVar in 5.9 assuming the system is stable.
TAutoConsoleVariable<bool> CVarSequencerUseLinkedFiltering(
	TEXT("Sequencer.UseLinkedFiltering"), true, TEXT("Whether to use the new linked filtering system")
	);

bool IsLinkedFilteringFeatureEnabled()
{
	return CVarSequencerUseLinkedFiltering.GetValueOnAnyThread();
}
} // namespace UE::Sequencer
