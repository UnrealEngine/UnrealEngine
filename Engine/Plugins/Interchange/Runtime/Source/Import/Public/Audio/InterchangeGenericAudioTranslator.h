// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "InterchangeTranslatorBase.h"
#include "Audio/InterchangeAudioPayloadInterface.h"

#include "InterchangeGenericAudioTranslator.generated.h"

#define UE_API INTERCHANGEIMPORT_API

UCLASS(BlueprintType)
class UE_API UInterchangeGenericAudioTranslator
	: public UInterchangeTranslatorBase
	, public IInterchangeAudioPayloadInterface
{
	GENERATED_BODY()

public:
	/** Begin UInterchangeTranslatorBase API */
	virtual TArray<FString> GetSupportedFormats() const override;
	virtual EInterchangeTranslatorAssetType GetSupportedAssetTypes() const override;
	virtual bool Translate(UInterchangeBaseNodeContainer& BaseNodeContainer) const override;
	/** End UInterchangeTranslatorBase API */

private:
	void LogError(FText&& ErrorText)  const;
	void LogWarning(FText&& WarningText) const;
};

#undef UE_API