// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample2Source.h"
#include "VideoExample2Subject.h"

#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "VideoExample2"



FVideoExample2Source::FVideoExample2Source(const FString& InImageSequencePathFormat)
{
	ImageSequencePathFormat = InImageSequencePathFormat;
}

FText FVideoExample2Source::GetSourceType() const
{
	return LOCTEXT("SourceType", "Video Example 2");
}

void FVideoExample2Source::OnSourceCreated(bool bIsPreset)
{
	if (!bIsPreset)
	{
		UMetaHumanVideoBaseLiveLinkSubjectSettings* SubjectSettings = CreateSubjectSettings<UMetaHumanVideoBaseLiveLinkSubjectSettings>();

		RequestSubjectCreation("Video Example 2", SubjectSettings);
	}
}

TSharedPtr<FMetaHumanLocalLiveLinkSubject> FVideoExample2Source::CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	return MakeShared<FVideoExample2Subject>(LiveLinkClient, SourceGuid, InSubjectName, Cast<UMetaHumanVideoBaseLiveLinkSubjectSettings>(InSettings), ImageSequencePathFormat);
}

#undef LOCTEXT_NAMESPACE
