// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "ISequencerSection.h"
#include "Input/Reply.h"

class FName;
class FSequencerSectionPainter;
class ISequencer;
class UMovieSceneSection;
struct FKeyHandle;

/**
 * A movie scene section for generic parameters.
 */
class FParameterSection
	: public FSequencerSection
{
public:

	FParameterSection(UMovieSceneSection& InSectionObject, TWeakPtr<ISequencer> InSequencer)
		: FSequencerSection(InSectionObject)
		, WeakSequencer(InSequencer)
	{ }

public:

	//~ ISequencerSection interface
	MOVIESCENETOOLS_API virtual FReply OnKeyDoubleClicked(const TArray<FKeyHandle>& KeyHandles) override;
	MOVIESCENETOOLS_API virtual bool RequestDeleteCategory(const TArray<FName>& CategoryNamePath) override;
	MOVIESCENETOOLS_API virtual bool RequestDeleteKeyArea(const TArray<FName>& KeyAreaNamePath) override;

	MOVIESCENETOOLS_API virtual TSharedPtr<UE::Sequencer::FCategoryModel> ConstructCategoryModel(FName InCategoryName, const FText& InDisplayText, TArrayView<const FChannelData> Channels) const override;

private:

	/** Weak pointer to the sequencer this section is for */
	TWeakPtr<ISequencer> WeakSequencer;
};
