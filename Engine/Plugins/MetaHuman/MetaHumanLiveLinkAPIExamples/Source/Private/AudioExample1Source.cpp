// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioExample1Source.h"
#include "AudioExample1Subject.h"

#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "AudioExample1"



FText FAudioExample1Source::GetSourceType() const
{
	return LOCTEXT("SourceType", "Audio Example 1");
}

void FAudioExample1Source::OnSourceCreated(bool bIsPreset)
{
	// This function is called when the Live Link source is fully setup.
	// In this example we want to immediately create a Live Link subject
	// for this source.
	//
	// Live Link sources can be created in two ways - either through the
	// UE GUI or through applying a Live Link preset. For the preset case
	// any subjects that were present in the Live Link source when the preset
	// was created are automatically restored, hence we only want to create
	// a subject here if we are not restoring from preset.

	if (!bIsPreset)
	{
		// The settings for the subject we are about to create.
		// The subject inherits from FMetaHumanAudioBaseLiveLinkSubject but doesn't
		// require any additions to its settings so can use UMetaHumanAudioBaseLiveLinkSubjectSettings.
		UMetaHumanAudioBaseLiveLinkSubjectSettings* SubjectSettings = CreateSubjectSettings<UMetaHumanAudioBaseLiveLinkSubjectSettings>();

		// Request that a subject be created. As part of this process the CreateSubject
		// function below is called to create a subject of the required type.
		RequestSubjectCreation("Audio Example 1", SubjectSettings);
	}
}

TSharedPtr<FMetaHumanLocalLiveLinkSubject> FAudioExample1Source::CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	// Create the subject of the required type.
	return MakeShared<FAudioExample1Subject>(LiveLinkClient, SourceGuid, InSubjectName, Cast<UMetaHumanAudioBaseLiveLinkSubjectSettings>(InSettings));
}

#undef LOCTEXT_NAMESPACE
