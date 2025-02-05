// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample5Source.h"
#include "VideoExample5Subject.h"

#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "VideoExample5"



FVideoExample5Source::FVideoExample5Source(const FString& InImagePathFormat)
{
	ImagePathFormat = InImagePathFormat;
}

FText FVideoExample5Source::GetSourceType() const
{
	return LOCTEXT("SourceType", "Video Example 5");
}

void FVideoExample5Source::OnSourceCreated(bool bIsPreset)
{
	if (!bIsPreset)
	{
		// Note the use of the UMetaHumanLocalLiveLinkSubjectSettings class here since the FVideoExample5Subject
		// inherits from a class below UMetaHumanVideoBaseLiveLinkSubjectSettings
		UMetaHumanLocalLiveLinkSubjectSettings* SubjectSettings = CreateSubjectSettings<UMetaHumanLocalLiveLinkSubjectSettings>();

		RequestSubjectCreation("Video Example 5", SubjectSettings);
	}
}

TSharedPtr<FMetaHumanLocalLiveLinkSubject> FVideoExample5Source::CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	return MakeShared<FVideoExample5Subject>(LiveLinkClient, SourceGuid, InSubjectName, InSettings, ImagePathFormat);
}

#undef LOCTEXT_NAMESPACE
