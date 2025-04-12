// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLiveLinkSubjectSettings.h"

#include "MetaHumanNetworkLiveLinkSubjectSettings.generated.h"

UCLASS()
class UMetaHumanNetworkLiveLinkSubjectSettings : public UMetaHumanLiveLinkSubjectSettings
{
public:

	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Controls")
	bool bHeadOrientation = true;

	UPROPERTY(EditAnywhere, Category = "Controls")
	bool bHeadTranslation = true;
	
};
