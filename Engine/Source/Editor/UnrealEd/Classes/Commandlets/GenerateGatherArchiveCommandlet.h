// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Commandlets/GatherTextCommandletBase.h"
#include "GenerateGatherArchiveCommandlet.generated.h"

/**
 *	UGenerateGatherArchiveCommandlet: Generates a localisation archive; generally used as a gather step.
 */
UCLASS()
class UGenerateGatherArchiveCommandlet : public UGatherTextCommandletBase
{
    GENERATED_UCLASS_BODY()
#if CPP || UE_BUILD_DOCS
public:
	//~ Begin UCommandlet Interface
	virtual int32 Main( const FString& Params ) override;
	//~ End UCommandlet Interface
	virtual EGatherTextCommandletPhase GetPhase() const override { return EGatherTextCommandletPhase::UpdateArchives; }
	virtual bool CanParallelize() const override { return true; }
	/** Writes only through WriteFileIfModified, so a dry run writes its _dryrun files. */
	virtual bool ShouldRunInDryRun(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const override
	{
		return true;
	}
#endif
};
