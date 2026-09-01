// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVM/Views/KeyingFilterRendererInterface.h"
#include "Filters/SequencerFilterData.h"

namespace UE::Sequencer
{

FKeyingFilterRendererInterface::FKeyingFilterRendererInterface(const FSequencerFilterData& InKeyingFilterData)
	: KeyingFilterData(InKeyingFilterData)
{
}

bool FKeyingFilterRendererInterface::IsOutlinerItemFilteredOut(const TViewModelPtr<IOutlinerExtension>& InOutlinerItem) const
{
	// Isolation is view only, so isolated away rows still key and must still draw their keys
	return KeyingFilterData.IsFilteredOut(InOutlinerItem);
}

} // namespace UE::Sequencer
