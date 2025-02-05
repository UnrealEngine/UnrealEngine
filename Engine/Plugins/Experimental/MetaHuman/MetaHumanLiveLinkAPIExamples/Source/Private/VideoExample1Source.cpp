// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample1Source.h"
#include "VideoExample1Subject.h"

#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "VideoExample1"



FText FVideoExample1Source::GetSourceType() const
{
	return LOCTEXT("SourceType", "Video Example 1");
}

void FVideoExample1Source::OnSourceCreated(bool bIsPreset)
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
		// The subject inherits from FMetaHumanVideoBaseLiveLinkSubject but doesn't
		// require any additions to its settings, so can use UMetaHumanVideoBaseLiveLinkSubjectSettings.
		UMetaHumanVideoBaseLiveLinkSubjectSettings* SubjectSettings = CreateSubjectSettings<UMetaHumanVideoBaseLiveLinkSubjectSettings>(); 
		
		// Request that a subject be created. As part of this process the CreateSubject
		// function below is called to create a subject of the required type.
		RequestSubjectCreation("Video Example 1", SubjectSettings);
	}
}

TSharedPtr<FMetaHumanLocalLiveLinkSubject> FVideoExample1Source::CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	// Create the subject of the required type.
	return MakeShared<FVideoExample1Subject>(LiveLinkClient, SourceGuid, InSubjectName, Cast<UMetaHumanVideoBaseLiveLinkSubjectSettings>(InSettings));
}

#undef LOCTEXT_NAMESPACE
