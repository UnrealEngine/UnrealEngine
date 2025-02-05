// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioExample2Source.h"
#include "AudioExample2Subject.h"

#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "AudioExample2"



FAudioExample2Source::FAudioExample2Source(const FString& InWAVFilename)
{
	WAVFilename = InWAVFilename;
}

FText FAudioExample2Source::GetSourceType() const
{
	return LOCTEXT("SourceType", "Audio Example 2");
}

void FAudioExample2Source::OnSourceCreated(bool bIsPreset)
{
	if (!bIsPreset)
	{
		UMetaHumanAudioBaseLiveLinkSubjectSettings* SubjectSettings = CreateSubjectSettings<UMetaHumanAudioBaseLiveLinkSubjectSettings>();

		RequestSubjectCreation("Audio Example 2", SubjectSettings);
	}
}

TSharedPtr<FMetaHumanLocalLiveLinkSubject> FAudioExample2Source::CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	return MakeShared<FAudioExample2Subject>(LiveLinkClient, SourceGuid, InSubjectName, Cast<UMetaHumanAudioBaseLiveLinkSubjectSettings>(InSettings), WAVFilename);
}

#undef LOCTEXT_NAMESPACE
