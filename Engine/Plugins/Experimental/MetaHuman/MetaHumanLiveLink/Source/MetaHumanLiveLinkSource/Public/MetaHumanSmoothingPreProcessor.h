// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkFramePreProcessor.h"
#include "MetaHumanLiveLinkSourceTypes.h"
#include "Engine/DataTable.h"
#include "MetaHumanRealtimeSmoothing.h"

#include "MetaHumanSmoothingPreProcessor.generated.h"

UCLASS(meta=(DisplayName="MetaHuman Smoothing"))
class METAHUMANLIVELINKSOURCE_API UMetaHumanSmoothingPreProcessor : public ULiveLinkFramePreProcessor
{
	GENERATED_BODY()

public:

	class FMetaHumanSmoothingPreProcessorWorker : public ILiveLinkFramePreProcessorWorker, public FMetaHumanRealtimeSmoothing
	{
	public:
		FMetaHumanSmoothingPreProcessorWorker(const TMap<FName, uint8>& InPropertyFrames);

		// ~Begin ILiveLinkFramePreProcessorWorker
		
		virtual TSubclassOf<ULiveLinkRole> GetRole() const override;
		virtual bool PreProcessFrame(const FLiveLinkStaticDataStruct& InStaticData, FLiveLinkFrameDataStruct& InOutFrame) override;
		
		// ~End ILiveLinkFramePreProcessorWorker
	};

	UMetaHumanSmoothingPreProcessor();
	
	//~ UObject interface
	
    #if WITH_EDITOR
    	virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent) override;
    #endif //WITH_EDITOR
    
	//~ End UObject interface

	// ~Begin ULiveLinkFramePreProcessor
	
	virtual TSubclassOf<ULiveLinkRole> GetRole() const override;
	virtual FWorkerSharedPtr FetchWorker() override;

	// ~End ULiveLinkFramePreProcessor

	/** Map of property names to the number of previous frames to use when calculating the final property values **/
	UPROPERTY(EditAnywhere, Category="Smoothing", meta=(ClampMin=1, Tooltip="The number of frames to use when pre-processing each property value."))
	TMap<FName, uint8> PropertyFrames;

private:

	/** The worker object instance */
	TSharedPtr<FMetaHumanSmoothingPreProcessorWorker, ESPMode::ThreadSafe> Worker;
};
