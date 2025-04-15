// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSubjectSettings.h"

#include "MetaHumanAudioBaseLiveLinkSubjectSettings.generated.h"



UCLASS()
class METAHUMANLOCALLIVELINKSOURCE_API UMetaHumanAudioBaseLiveLinkSubjectSettings : public UMetaHumanLocalLiveLinkSubjectSettings
{
public:

	GENERATED_BODY()

	virtual void Setup() override;

	UPROPERTY(Transient, VisibleAnywhere, Category = "Audio")
	float Level = 0;
};
