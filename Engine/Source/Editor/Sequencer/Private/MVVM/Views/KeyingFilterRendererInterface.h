// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/Views/KeyRenderer.h"

struct FSequencerFilterData;

namespace UE::Sequencer
{

/** Key renderer interface base that answers what the key cache skips from the keying filter data rather than the row's view flag */
struct FKeyingFilterRendererInterface : IKeyRendererInterface
{
	FKeyingFilterRendererInterface(const FSequencerFilterData& InKeyingFilterData);

	//~ Begin IKeyRendererInterface
	virtual bool IsOutlinerItemFilteredOut(const TViewModelPtr<IOutlinerExtension>& InOutlinerItem) const override;
	//~ End IKeyRendererInterface

private:
	const FSequencerFilterData& KeyingFilterData;
};

} // namespace UE::Sequencer
