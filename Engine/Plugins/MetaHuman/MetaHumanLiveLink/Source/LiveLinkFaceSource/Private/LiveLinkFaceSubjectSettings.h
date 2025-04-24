// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLiveLinkSubjectSettings.h"

#include "LiveLinkFaceSubjectSettings.generated.h"

UCLASS()
class ULiveLinkFaceSubjectSettings : public UMetaHumanLiveLinkSubjectSettings
{
public:

	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Controls")
	bool bHeadOrientation = true;

	UPROPERTY(EditAnywhere, Category = "Controls")
	bool bHeadTranslation = true;
	
};
