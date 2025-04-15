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

	UMetaHumanVideoBaseLiveLinkSubjectSettings();

	//~Begin UObject interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif
	//~End UObject interface

	UPROPERTY(EditAnywhere, Category = "Controls", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	bool bHeadOrientation = true;

	UPROPERTY(EditAnywhere, Category = "Controls", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	bool bHeadTranslation = true;

	UPROPERTY(EditAnywhere, Category = "Controls", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	bool bHeadStabilization = true;

	UPROPERTY(EditAnywhere, Category = "Image", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	EHyprsenseRealtimeNodeDebugImage MonitorImage = EHyprsenseRealtimeNodeDebugImage::None;

	UPROPERTY(EditAnywhere, Category = "Controls", DisplayName = "Image Rotation", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	EMetaHumanVideoRotation Rotation = EMetaHumanVideoRotation::Zero;

	UPROPERTY(VisibleAnywhere, Category = "Controls", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides))
	double FocalLength = -1;

	virtual void CaptureNeutralHeadTranslation() override;

	UPROPERTY(Transient, VisibleAnywhere, Category = "Information", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides, DisplayPriority = "50"))
	FString Confidence;

	UPROPERTY(Transient, VisibleAnywhere, Category = "Information", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides, DisplayPriority = "60"))
	FString Resolution;

	UPROPERTY(Transient, VisibleAnywhere, Category = "Information", meta = (EditCondition = "bHasSubject", HideEditConditionToggle, EditConditionHides, DisplayPriority = "70"))
	FString Dropping;
};