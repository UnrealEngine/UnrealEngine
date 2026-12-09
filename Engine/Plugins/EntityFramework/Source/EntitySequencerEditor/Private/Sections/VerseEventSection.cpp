// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sections/VerseEventSection.h"

#include "Channels/MovieSceneChannelData.h"
#include "Sections/EventSectionHelper.h"
#include "Sections/MovieSceneVerseEventSection.h"
#include "SequencerSectionPainter.h"
#include "TimeToPixel.h"

#define LOCTEXT_NAMESPACE "VerseEventSection"

FVerseEventSection::FVerseEventSection(UMovieSceneSection& InSectionObject, TWeakPtr<ISequencer> InSequencer)
	: FSequencerSection(InSectionObject)
	, Sequencer(InSequencer)
{
}

int32 FVerseEventSection::OnPaintSection(FSequencerSectionPainter& Painter) const
{
	int32 LayerId = Painter.PaintSectionBackground();

	// Then the section is selected, paint the event names next to each keyframe.
	TSharedPtr<ISequencer> SequencerPtr = Sequencer.Pin();
	UMovieSceneVerseEventSection* EventSection = Cast<UMovieSceneVerseEventSection>(WeakSection.Get());
	if (!SequencerPtr.IsValid() 
			|| !EventSection 
			|| !FEventSectionHelper::IsSectionSelected(SequencerPtr.ToSharedRef(), EventSection))
	{
		return LayerId;
	}

	const FTimeToPixel& TimeToPixelConverter = Painter.GetTimeConverter();

	const FMovieSceneVerseEventChannel& EventChannel = EventSection->GetEventChannel();
	TArrayView<const FFrameNumber> Times = EventChannel.GetData().GetTimes();
	TArrayView<const FMovieSceneVerseEventPayload> Events = EventChannel.GetData().GetValues();

	TRange<FFrameNumber> EventSectionRange = EventSection->GetRange();
	for (int32 KeyIndex = 0; KeyIndex < Times.Num(); ++KeyIndex)
	{
		FFrameNumber EventTime = Times[KeyIndex];
		if (EventSectionRange.Contains(EventTime))
		{
			const float PixelPos = TimeToPixelConverter.FrameToPixel(EventTime);
			const FMovieSceneVerseEventPayload& EventPayload = Events[KeyIndex];
			FEventSectionHelper::PaintEventName(Painter, LayerId, EventPayload.EventDisplayName.ToString(), PixelPos, true);
		}
	}

	return LayerId + 3;
}

#undef LOCTEXT_NAMESPACE

