// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Commandlets/GatherTextCommandletBase.h"
#include "GatherTextFromVerseCommandlet.generated.h"

/**
 * UGatherTextFromVerseCommandlet: Localization commandlet that collects all text to be localized from Verse.
 */
UCLASS()
class UGatherTextFromVerseCommandlet : public UGatherTextCommandletBase
{
	GENERATED_BODY()

public:
	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface
	
	//~ Begin UGatherTextCommandletBase Interface
	virtual EGatherTextCommandletPhase GetPhase() const override { return EGatherTextCommandletPhase::UpdateManifests; }
	virtual bool ShouldRunInPreview(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const override;
	virtual bool CanGatherIncrementally() const override { return true; }
	//~ End UGatherTextCommandletBase Interface
};
