// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SequencerCoreFwd.h"
#include "Templates/FunctionFwd.h"
#include "SequencerTrackFilterSelectedExtension.generated.h"

class FSequencerTrackFilter_Selected;
class ISequencerTrackFilters;

/** Derive from this class to customize FSequencerTrackFilter_Selected. */
UCLASS(MinimalAPI, Abstract)
class USequencerTrackFilterSelectedExtension : public UObject
{
	GENERATED_BODY()
public:
	
	enum class EBreakBehavior : uint8 { Break, Continue };
	
	/** Enumerates all view models that the FSequencerTrackFilter_Selected should treat as selected on top of what is selected in Sequencer. */
	virtual void EnumerateViewModelsConsideredAsSelected(
		const FSequencerTrackFilter_Selected& InFilter, TFunctionRef<EBreakBehavior(const UE::Sequencer::FViewModelPtr&)> InCallback
		)
	{}
};
