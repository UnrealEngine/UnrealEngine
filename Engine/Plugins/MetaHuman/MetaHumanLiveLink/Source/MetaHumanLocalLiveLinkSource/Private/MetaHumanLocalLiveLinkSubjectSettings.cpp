// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLocalLiveLinkSubjectSettings.h"
#include "MetaHumanLiveLinkSourceTypes.h"

#include "InterpolationProcessor/LiveLinkBasicFrameInterpolateProcessor.h"



void UMetaHumanLocalLiveLinkSubjectSettings::Setup()
{
	Role = UMetaHumanLiveLinkSourceRole::StaticClass();
	InterpolationProcessor = NewObject<ULiveLinkBasicFrameInterpolationProcessor>(this);
}

void UMetaHumanLocalLiveLinkSubjectSettings::SetSubject(FMetaHumanLocalLiveLinkSubject* InSubject)
{
	Subject = InSubject;
	bIsLiveProcessing = true;
}