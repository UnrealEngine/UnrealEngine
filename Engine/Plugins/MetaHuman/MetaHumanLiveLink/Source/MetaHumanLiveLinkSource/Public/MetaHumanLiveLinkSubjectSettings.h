// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkSubjectSettings.h"

#include "MetaHumanLiveLinkSourceTypes.h"
#include "MetaHumanRealtimeCalibration.h"
#include "MetaHumanRealtimeSmoothing.h"

#include "MetaHumanLiveLinkSubjectSettings.generated.h"



UCLASS()
class METAHUMANLIVELINKSOURCE_API UMetaHumanLiveLinkSubjectSettings : public ULiveLinkSubjectSettings
{
public:

	GENERATED_BODY()

	UMetaHumanLiveLinkSubjectSettings();

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif //WITH_EDITOR

	UPROPERTY(EditAnywhere, Category = "Controls")
	int32 CaptureNeutralsProperty = 0; // A dummy property thats customized to a button

	// Calibration
	UPROPERTY(EditAnywhere, Category = "Controls|Calibration", meta = (ToolTip = "The properties to calibrate."))
	TArray<FName> Properties;

	UPROPERTY(EditAnywhere, Category = "Controls|Calibration", meta = (ClampMin = 0, ClampMax = 1))
	float Alpha = 1.0;

	UPROPERTY(EditAnywhere, Category = "Controls|Calibration")
	TArray<float> NeutralFrame;

	UPROPERTY(EditAnywhere, Category = "Controls|Calibration")
	int32 CaptureNeutralFrameCountdown = -1;

	// Smoothing
	UPROPERTY(EditAnywhere, Category = "Controls|Smoothing")
	TObjectPtr<UMetaHumanRealtimeSmoothingParams> Parameters;

	// Head translation
	UPROPERTY(EditAnywhere, Category = "Controls|Head Translation")
	FVector NeutralHeadTranslation = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Controls|Head Translation")
	int32 CaptureNeutralHeadTranslationCountdown = -1;

	virtual void CaptureNeutrals();
	virtual void CaptureNeutralFrame();
	virtual void CaptureNeutralHeadTranslation();

	bool PreProcess(const FMetaHumanLiveLinkSourceStaticData& InStaticData, FMetaHumanLiveLinkSourceFrameData& InOutFrameData);

private:

	TSharedPtr<FMetaHumanRealtimeCalibration> Calibration;

	TSharedPtr<FMetaHumanRealtimeSmoothing> Smoothing;
	double LastTime = 0;
};
