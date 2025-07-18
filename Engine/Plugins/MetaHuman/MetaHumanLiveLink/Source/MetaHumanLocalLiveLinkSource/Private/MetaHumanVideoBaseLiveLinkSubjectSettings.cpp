// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"

#include "MetaHumanVideoBaseLiveLinkSubject.h"
#include "MetaHumanVideoLiveLinkSettings.h"



UMetaHumanVideoBaseLiveLinkSubjectSettings::UMetaHumanVideoBaseLiveLinkSubjectSettings()
{
	const UMetaHumanVideoLiveLinkSettings* DefaultSettings = GetDefault<UMetaHumanVideoLiveLinkSettings>();

	bHeadOrientation = DefaultSettings->bHeadOrientation;
	bHeadTranslation = DefaultSettings->bHeadTranslation;
	MonitorImage = DefaultSettings->MonitorImage;

	// Width of the image monitor widget is somewhat arbitrary since it is always
	// placed in a layout which fills the horizontal space available to it.
	// That "fill to width" layout takes precedence over the desired width of the
	// widget we are setting here. If the image monitor widget were to be placed 
	// in a horizontally scrolling layout this would no longer work.
	MonitorImageSize = FVector2D(1, DefaultSettings->MonitorImageHeight); 
}

#if WITH_EDITOR
void UMetaHumanVideoBaseLiveLinkSubjectSettings::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	if (FProperty* Property = InPropertyChangedEvent.Property)
	{
		const FName PropertyName = *Property->GetName();

		const bool bHeadOrientationChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bHeadOrientation);
		const bool bHeadTranslationChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bHeadTranslation);
		const bool bHeadStabilizationChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bHeadStabilization);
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
		else if (bHeadStabilizationChanged)
		{
			VideoSubject->SetHeadStabilization(bHeadStabilization);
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

void UMetaHumanVideoBaseLiveLinkSubjectSettings::CaptureNeutralHeadPose()
{
	FMetaHumanVideoBaseLiveLinkSubject* VideoSubject = (FMetaHumanVideoBaseLiveLinkSubject*) Subject;
	VideoSubject->MarkNeutralFrame();

	Super::CaptureNeutralHeadPose();
}
