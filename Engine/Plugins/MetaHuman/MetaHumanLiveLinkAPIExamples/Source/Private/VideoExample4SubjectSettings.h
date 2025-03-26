// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanVideoBaseLiveLinkSubjectSettings.h"

#include "VideoExample4SubjectSettings.generated.h"



// A custom subject settings class. This inherits from UMetaHumanVideoBaseLiveLinkSubjectSettings
// which provides parameters common to all video cases, such as image rotation and monitoring options.
// This custom class adds a colour parameter. This parameter is modifiable in the subject's details
// panel and will be serialized in a Live Link preset.

UCLASS()
class UVideoExample4SubjectSettings : public UMetaHumanVideoBaseLiveLinkSubjectSettings
{

public:

	GENERATED_BODY()

	//~Begin UObject interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif
	//~End UObject interface

	UPROPERTY(EditAnywhere, Category = "Params")
	FColor Colour;
};