// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkSubjectSettings.h"

#include "MetaHumanNetworkLiveLinkSubjectSettings.generated.h"

UCLASS()
class UMetaHumanNetworkLiveLinkSubjectSettings : public ULiveLinkSubjectSettings
{
public:

	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Params")
	bool bHeadPose = true;
	
};
