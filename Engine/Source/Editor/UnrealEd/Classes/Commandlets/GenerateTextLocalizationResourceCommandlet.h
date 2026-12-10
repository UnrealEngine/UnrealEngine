// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Commandlets/GatherTextCommandletBase.h"
#include "LocalizationStepTextLocalizationResource.h"
#include "GenerateTextLocalizationResourceCommandlet.generated.h"

/**
 *	UGenerateTextLocalizationResourceCommandlet: Localization commandlet that generates a table of FText keys to localized string values.
 */

UCLASS()
class UGenerateTextLocalizationResourceCommandlet : public UGatherTextCommandletBase
{
	GENERATED_UCLASS_BODY()

public:
	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface

	//~ Begin UGatherTextCommandletBase Interface, forwarded to the step that does the work
	virtual EGatherTextCommandletPhase GetPhase() const override
	{
		return Step.GetPhase();
	}
	virtual bool CanParallelize() const override
	{
		return Step.CanParallelize();
	}
	virtual bool ShouldRunInDryRun(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const override
	{
		return Step.ShouldRunInDryRun();
	}
	//~ End UGatherTextCommandletBase Interface

private:
	/** Where the work is, so it can also run without an editor. */
	UE::Localization::Pipeline::FTextLocalizationResourceStep Step;
};
