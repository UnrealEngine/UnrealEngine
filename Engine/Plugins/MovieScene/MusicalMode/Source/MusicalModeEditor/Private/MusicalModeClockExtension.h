// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/ViewModelTypeID.h"
#include "MVVM/ICastable.h"
#include "MVVM/Extensions/IClockExtension.h"
#include "MVVM/Extensions/DynamicExtensionContainer.h"
#include "MVVM/ViewModelPtr.h"
#include "EventHandlers/ISequenceDataEventHandler.h"

namespace UE::Sequencer
{

class FSequenceModel;
struct FBarsBeatsSequencerNumericTypeInterface;

class FMusicalModeClockFactoryExtension
	: public IDynamicExtension
	, private UE::MovieScene::TIntrusiveEventHandler<UE::MovieScene::ISequenceDataEventHandler>
{
public:
	UE_SEQUENCER_DECLARE_VIEW_MODEL_TYPE_ID(FMusicalModeClockFactoryExtension)

	void OnCreated(TSharedRef<FViewModel> InWeakOwner) override;
	void OnPostInitialize() override;
	void OnClockChanged(EUpdateClockSource NewClock, UMovieSceneClock* NewCustomClock) override;

	void ToggleClockExtension();
private:
	TWeakViewModelPtr<FSequenceModel> WeakSequence;
};

class FMusicalModeClockExtension
	: public IDynamicExtension
	, public IClockExtension
{
public:
	UE_SEQUENCER_DECLARE_VIEW_MODEL_TYPE_ID(FMusicalModeClockExtension)

	using Implements = TImplements<IClockExtension>;

	~FMusicalModeClockExtension();

	void OnCreated(TSharedRef<FViewModel> InWeakOwner) override;

	double GetDesiredTimeSliderHeight(TSharedPtr<ISequencer> Sequencer) const override;
	bool DrawTicks(TSharedPtr<ISequencer> Sequencer, FSlateWindowElementList& OutDrawElements, const TRange<double>& ViewRange, const FSequencerTimeSliderController::FScrubRangeToScreen& RangeToScreen, FSequencerTimeSliderController::FDrawTickArgs& InArgs) const override;

	bool ShouldShowPlayRateCombo(TSharedPtr<const ISequencer> Sequencer) const override;

private:
	TWeakViewModelPtr<FSequenceModel> WeakSequence;
	TSharedPtr<FBarsBeatsSequencerNumericTypeInterface> PositionNumericTimeInterface;
	TSharedPtr<FBarsBeatsSequencerNumericTypeInterface> DurationNumericTimeInterface;
};

} // namespace UE::Sequencer

