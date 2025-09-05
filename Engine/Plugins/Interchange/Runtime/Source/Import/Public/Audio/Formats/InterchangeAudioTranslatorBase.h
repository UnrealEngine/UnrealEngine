// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "InterchangeTranslatorBase.h"
#include "Audio/InterchangeAudioPayloadInterface.h"

#include "InterchangeAudioTranslatorBase.generated.h"

#define UE_API INTERCHANGEIMPORT_API

class UInterchangeAudioSoundWaveNode;

UCLASS(BlueprintType, Abstract)
class UE_API UInterchangeAudioTranslatorBase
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
protected:
	virtual UInterchangeAudioSoundWaveNode* Translate_Internal(UInterchangeBaseNodeContainer& BaseNodeContainer) const;

protected:
	void LogError(FText&& ErrorText)  const;
	void LogWarning(FText&& WarningText) const;
};

#undef UE_API