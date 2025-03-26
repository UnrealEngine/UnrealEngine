// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkFramePreProcessor.h"

#include "MetaHumanHeadTranslationPreProcessor.generated.h"



DECLARE_DELEGATE(FOnCaptureNeutralHeadTranslation)
DECLARE_DELEGATE_OneParam(FOnNeutralHeadTranslationCaptured, const FVector& InNeutralHeadTranslation)

UCLASS(meta=(DisplayName="MetaHuman Head Translation"))
class METAHUMANLIVELINKSOURCE_API UMetaHumanHeadTranslationPreProcessor : public ULiveLinkFramePreProcessor
{
	GENERATED_BODY()

public:

	class FMetaHumanHeadTranslationPreProcessorWorker : public ILiveLinkFramePreProcessorWorker
	{
	public:
		FMetaHumanHeadTranslationPreProcessorWorker(const FVector& InNeutralHeadTranslation, const FOnNeutralHeadTranslationCaptured InOnNeutralHeadTranslationCaptured);

		// ~Begin ILiveLinkFramePreProcessorWorker

		virtual TSubclassOf<ULiveLinkRole> GetRole() const override;
		virtual bool PreProcessFrame(const FLiveLinkStaticDataStruct& InStaticData, FLiveLinkFrameDataStruct& InOutFrame) override;

		// ~End ILiveLinkFramePreProcessorWorker

		void CaptureNeutralHeadTranslation();

		void SetNeutralHeadTranslation(const FVector& InNeutralHeadTranslation);

	private:
		
		FVector NeutralHeadTranslation = FVector::ZeroVector;

		bool bCaptureNeutralHeadTranslation = false;
		const FOnNeutralHeadTranslationCaptured OnNeutralHeadTranslationCaptured;

		int32 CaptureNeutralHeadTranslationCountdown = 0;
	};

	UMetaHumanHeadTranslationPreProcessor();

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& InPropertyChangedEvent) override;
#endif // WITH_EDITOR

	//~ ULiveLinkFramePreProcessor interface
	
	virtual TSubclassOf<ULiveLinkRole> GetRole() const override;
	virtual FWorkerSharedPtr FetchWorker() override;

	//~ End ULiveLinkFramePreProcessor interface
	
	UPROPERTY(EditAnywhere, Category = "Data")
	bool bCaptureNeutralHeadTranslation = false;

	UPROPERTY(EditAnywhere, Category = "Data")
	FVector NeutralHeadTranslation = FVector::ZeroVector;

	FOnCaptureNeutralHeadTranslation OnCaptureNeutralHeadTranslation;
	void CaptureNeutralHeadTranslation();

private:

	/** The worker object instance */
	TSharedPtr<FMetaHumanHeadTranslationPreProcessorWorker, ESPMode::ThreadSafe> Worker;
};
