// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Audio/Formats/InterchangeAudioTranslatorBase.h"

#include "InterchangeAudioTranslator_OPUS.generated.h"

#define UE_API INTERCHANGEIMPORT_API

UCLASS(BlueprintType)
class UE_API UInterchangeAudioTranslator_OPUS : public UInterchangeAudioTranslatorBase
{
	GENERATED_BODY()
	
public:
	virtual TArray<FString> GetSupportedFormats() const override;
};

#undef UE_API