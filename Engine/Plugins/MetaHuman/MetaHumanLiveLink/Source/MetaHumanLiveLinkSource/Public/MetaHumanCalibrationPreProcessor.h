// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkFramePreProcessor.h"

#include "MetaHumanCalibrationPreProcessor.generated.h"

UCLASS(meta=(DisplayName="MetaHuman Calibration"))
class METAHUMANLIVELINKSOURCE_API UMetaHumanCalibrationPreProcessor : public ULiveLinkFramePreProcessor
{
	GENERATED_BODY()

public:

	UMetaHumanCalibrationPreProcessor();

	//~ UObject interface
	
#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& InPropertyChangedEvent) override;
#endif // WITH_EDITOR
	
	//~ End UObject interface

	//~ ULiveLinkFramePreProcessor interface
	
	virtual TSubclassOf<ULiveLinkRole> GetRole() const override;
	virtual FWorkerSharedPtr FetchWorker() override;

	//~ End ULiveLinkFramePreProcessor interface
	
	UPROPERTY(EditAnywhere, Category="Calibration", meta=(ToolTip="The properties to calibrate."))
	TArray<FName> Properties;

	UPROPERTY(EditAnywhere, Category="Calibration", meta=(ClampMin=0, ClampMax=1))
	float Alpha = 1.0;

	UPROPERTY(EditAnywhere, Category="Calibration")
	bool bCaptureNeutralFrame = false;
	
	UPROPERTY(EditAnywhere, Category="Calibration")
	TArray<float> NeutralFrame;

private:

	TSharedPtr<class FMetaHumanCalibrationPreProcessorWorker> Worker;

};
