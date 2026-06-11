// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISequencerSection.h"
#include "ISequencer.h"

class FSequencerSectionPainter;

/**
 * Sequencer section interface for a Verse event section.
 */
class FVerseEventSection : public FSequencerSection
{
public:

	FVerseEventSection(UMovieSceneSection& InSectionObject, TWeakPtr<ISequencer> InSequencer);

	// ISequencerSection interface
	virtual int32 OnPaintSection(FSequencerSectionPainter& Painter) const override;

protected:

	TWeakPtr<ISequencer> Sequencer;
};

