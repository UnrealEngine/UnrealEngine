// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample4Source.h"
#include "VideoExample4Subject.h"
#include "VideoExample4SubjectSettings.h"

#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "VideoExample4"



FText FVideoExample4Source::GetSourceType() const
{
	return LOCTEXT("SourceType", "Video Example 4");
}

void FVideoExample4Source::OnSourceCreated(bool bIsPreset)
{
	if (!bIsPreset)
	{
		// First subject - note use of custom subject settings class
		UVideoExample4SubjectSettings* SubjectSettingsA = CreateSubjectSettings<UVideoExample4SubjectSettings>();
		SubjectSettingsA->Colour = FColor(255, 0, 0);

		RequestSubjectCreation("Video Example 4 - A", SubjectSettingsA);

		// Second subject
		UVideoExample4SubjectSettings* SubjectSettingsB = CreateSubjectSettings<UVideoExample4SubjectSettings>();
		SubjectSettingsB->Colour = FColor(0, 255, 0);

		RequestSubjectCreation("Video Example 4 - B", SubjectSettingsB);
	}
}

TSharedPtr<FMetaHumanLocalLiveLinkSubject> FVideoExample4Source::CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	return MakeShared<FVideoExample4Subject>(LiveLinkClient, SourceGuid, InSubjectName, Cast<UVideoExample4SubjectSettings>(InSettings));
}

#undef LOCTEXT_NAMESPACE
