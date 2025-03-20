// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"

#include "MetaHumanCalibrationPreProcessor.h"
#include "MetaHumanVideoBaseLiveLinkSubject.h"
#include "MetaHumanSmoothingPreProcessor.h"
#include "MetaHumanHeadTranslationPreProcessor.h"

#if WITH_EDITOR
void UMetaHumanVideoBaseLiveLinkSubjectSettings::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	if (FProperty* Property = InPropertyChangedEvent.Property)
	{
		const FName PropertyName = *Property->GetName();

		const bool bHeadOrientationChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bHeadOrientation);
		const bool bHeadTranslationChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bHeadTranslation);
		const bool bMonitorImageChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, MonitorImage);
		const bool bRotationChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Rotation);

		FMetaHumanVideoBaseLiveLinkSubject* VideoSubject = (FMetaHumanVideoBaseLiveLinkSubject*) Subject;

		if (bHeadOrientationChanged)
		{
			VideoSubject->SetHeadOrientation(bHeadOrientation);
		}
		else if (bHeadTranslationChanged)
		{
			VideoSubject->SetHeadTranslation(bHeadTranslation);
		}
		else if (bMonitorImageChanged)
		{
			VideoSubject->SetMonitorImage(MonitorImage);
		}
		else if (bRotationChanged)
		{
			VideoSubject->SetRotation(Rotation);
		}
	}
}
#endif

void UMetaHumanVideoBaseLiveLinkSubjectSettings::Setup()
{
	Super::Setup();

	PreProcessors.Add(NewObject<UMetaHumanCalibrationPreProcessor>(this));
	PreProcessors.Add(NewObject<UMetaHumanSmoothingPreProcessor>(this));
	PreProcessors.Add(NewObject<UMetaHumanHeadTranslationPreProcessor>(this));
}

void UMetaHumanVideoBaseLiveLinkSubjectSettings::SetSubject(FMetaHumanLocalLiveLinkSubject* InSubject)
{
	Super::SetSubject(InSubject);

	for (TObjectPtr<ULiveLinkFramePreProcessor> PreProcessor : PreProcessors)
	{
		if (PreProcessor && PreProcessor->IsA<UMetaHumanHeadTranslationPreProcessor>())
		{
			UMetaHumanHeadTranslationPreProcessor* HeadTranslationPreProcessor = Cast<UMetaHumanHeadTranslationPreProcessor>(PreProcessor);

			HeadTranslationPreProcessor->OnCaptureNeutralHeadTranslation.BindLambda([this]()
			{
				FMetaHumanVideoBaseLiveLinkSubject* VideoSubject = (FMetaHumanVideoBaseLiveLinkSubject*) Subject;

				VideoSubject->MarkNeutralFrame();
			});
		}
	}
}