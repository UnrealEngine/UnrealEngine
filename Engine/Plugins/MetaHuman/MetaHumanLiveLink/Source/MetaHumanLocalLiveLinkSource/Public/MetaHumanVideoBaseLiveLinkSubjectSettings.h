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
	virtual void SetSubject(class FMetaHumanLocalLiveLinkSubject* InSubject) override;

	UPROPERTY(EditAnywhere, Category = "Params", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	bool bHeadOrientation = true;

	UPROPERTY(EditAnywhere, Category = "Params", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	bool bHeadTranslation = true;

	UPROPERTY(EditAnywhere, Category = "Monitor", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	EHyprsenseRealtimeNodeDebugImage MonitorImage = EHyprsenseRealtimeNodeDebugImage::None;

	UPROPERTY(EditAnywhere, Category = "Params", DisplayName = "Image Rotation", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	EMetaHumanVideoRotation Rotation = EMetaHumanVideoRotation::Zero;

	UPROPERTY(VisibleAnywhere, Category = "Params", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	double FocalLength = -1;
};