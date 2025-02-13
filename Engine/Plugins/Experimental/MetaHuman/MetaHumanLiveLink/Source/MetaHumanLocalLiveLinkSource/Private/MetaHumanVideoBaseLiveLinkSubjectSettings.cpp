// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"

#include "MetaHumanCalibrationPreProcessor.h"
#include "MetaHumanVideoBaseLiveLinkSubject.h"
#include "MetaHumanSmoothingPreProcessor.h"

#if WITH_EDITOR
void UMetaHumanVideoBaseLiveLinkSubjectSettings::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	if (FProperty* Property = InPropertyChangedEvent.Property)
	{
		const FName PropertyName = *Property->GetName();

		const bool bHeadPoseChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bHeadPose);
		const bool bMonitorImageChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, MonitorImage);
		const bool bRotationChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Rotation);

		FMetaHumanVideoBaseLiveLinkSubject* VideoSubject = (FMetaHumanVideoBaseLiveLinkSubject*) Subject;

		if (bHeadPoseChanged)
		{
			VideoSubject->SetHeadPose(bHeadPose);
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
}
