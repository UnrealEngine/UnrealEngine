// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSubjectSettings.h"

#include "Nodes/HyprsenseRealtimeNode.h"

#include "MetaHumanVideoBaseLiveLinkSubjectSettings.generated.h"



UENUM()
enum class EMetaHumanVideoRotation : uint8
{
	Zero = 0,
	Ninety,
	OneEighty,
	TwoSeventy,
};

UCLASS()
class METAHUMANLOCALLIVELINKSOURCE_API UMetaHumanVideoBaseLiveLinkSubjectSettings : public UMetaHumanLocalLiveLinkSubjectSettings
{
public:

	GENERATED_BODY()

	//~Begin UObject interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif
	//~End UObject interface

	virtual void Setup() override;

	UPROPERTY(EditAnywhere, Category = "Params", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	bool bHeadPose = true;

	UPROPERTY(EditAnywhere, Category = "Monitor", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	EHyprsenseRealtimeNodeDebugImage MonitorImage = EHyprsenseRealtimeNodeDebugImage::None;

	UPROPERTY(EditAnywhere, Category = "Params", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	EMetaHumanVideoRotation Rotation = EMetaHumanVideoRotation::Zero;
};