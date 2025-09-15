// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAudioBaseLiveLinkSubjectSettings.h"

#include "MetaHumanAudioBaseLiveLinkSubject.h"



#if WITH_EDITOR
void UMetaHumanAudioBaseLiveLinkSubjectSettings::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	if (FProperty* Property = InPropertyChangedEvent.Property)
	{
		const FName PropertyName = *Property->GetName();

		const bool bMoodChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Mood);
		const bool bMoodIntensityChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, MoodIntensity);
		const bool bLookaheadChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Lookahead);

		FMetaHumanAudioBaseLiveLinkSubject* AudioSubject = (FMetaHumanAudioBaseLiveLinkSubject*) Subject;

		if (bMoodChanged || bMoodIntensityChanged)
		{
			AudioSubject->SetMood(Mood, MoodIntensity);
		}
		else if (bLookaheadChanged)
		{
			AudioSubject->SetLookahead(Lookahead);
		}
	}
}
#endif

void UMetaHumanAudioBaseLiveLinkSubjectSettings::Setup()
{
	Super::Setup();

	// No calibration, smoothing or head translation required.
	// Calibration and head translations are no-ops unless configured,
	// but we do need to explicitly set smoothing parameters to null.
	Parameters = nullptr;
}