// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Commandlets/GatherTextCommandletBase.h"
#include "LocalizationStepPortableObject.h"
#include "InternationalizationExportCommandlet.generated.h"

/**
 *	UInternationalizationExportCommandlet: Commandlet used to export internationalization data to various standard formats. 
 */
UCLASS()
class UInternationalizationExportCommandlet : public UGatherTextCommandletBase
{
    GENERATED_BODY()

public:
	UInternationalizationExportCommandlet(const FObjectInitializer& ObjectInitializer)
		: Super(ObjectInitializer)
	{}

	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface

	//~ Begin UGatherTextCommandletBase Interface, forwarded to the step that does the work
	virtual bool ConfigurePhase(const FString& Params) override;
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
	UE::Localization::Pipeline::FPortableObjectStep Step;
};
