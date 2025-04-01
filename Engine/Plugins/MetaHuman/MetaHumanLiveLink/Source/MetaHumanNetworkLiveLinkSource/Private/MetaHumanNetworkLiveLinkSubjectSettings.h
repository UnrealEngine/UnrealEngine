// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkSubjectSettings.h"

#include "MetaHumanNetworkLiveLinkSubjectSettings.generated.h"

UCLASS()
class UMetaHumanNetworkLiveLinkSubjectSettings : public ULiveLinkSubjectSettings
{
public:

	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Control")
	bool bHeadOrientation = true;

	UPROPERTY(EditAnywhere, Category = "Control")
	bool bHeadTranslation = true;
	
};
