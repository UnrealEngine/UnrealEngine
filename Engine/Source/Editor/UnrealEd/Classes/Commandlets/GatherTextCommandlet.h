// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Commandlets/GatherTextCommandletBase.h"
#include "GatherTextCommandlet.generated.h"

/**
 *	UGatherTextCommandlet: One commandlet to rule them all. This commandlet loads a config file and then calls other localization commandlets. Allows localization system to be easily extendable and flexible.
 *
 *	The steps are scheduled and run by UE::Localization::Pipeline::FLocalizationJob, which this commandlet drives.
 *	That split is what lets a host with no editor run the same steps.
 */
UCLASS(MinimalAPI)
class UGatherTextCommandlet final : public UGatherTextCommandletBase
{
    GENERATED_UCLASS_BODY()
public:
	//~ Begin UCommandlet Interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet Interface

	/** Internal implementation of Main that can be used to provide additional options when running embedded within another process */
	UNREALED_API int32 Execute(const FString& Params, const TSharedPtr<const FGatherTextCommandletEmbeddedContext>& InEmbeddedContext);

	static const FString UsageText;
//~ Begin UGatherTextCommandletBase  Interface
	virtual bool ShouldRunInDryRun(const TArray<FString>& Switches, const TMap<FString, FString>& ParamVals) const override
	{
		// This commandlet is the driver for other commandlet. This should always run, even in a dry run
		return true;
	}
	//~ End UGatherTextCommandletBase  Interface

private:
	/**
	 * For an incremental gather (-IncrementalGather): decide how the target of this gather config is gathered, and log it.
	 * Returns what its steps need to only gather what changed since its gather revision, or null if it's gathered in full.
	 * IncompatibleStepName is the first of its gather steps that can't be gathered incrementally, if any, and NumAssetGatherSteps is its number of
	 * asset gather steps (a target with several is gathered in full).
	 * InSourceControlInfo is the revision control of the gather, used to compare revisions.
	 */
	TSharedPtr<FGatherTextIncrementalGatherContext> DecideIncrementalGather(const FLocalizationSCC& InSourceControlInfo, const FString& GatherTextConfigPath, const FString& LocalizationTargetName, const ELocTextPlatformSplitMode PlatformSplitMode, const FString& IncompatibleStepName, const int32 NumAssetGatherSteps);

	// Helper function to generate a changelist description
	FText GetChangelistDescription(const TArray<FString>& GatherTextConfigPaths) const;

	bool bRunningDryRun = false;

	/** True when running an incremental gather (-IncrementalGather) */
	bool bIncrementalGather = false;

	/** The revision control revision that the workspace is synced to (-WorkspaceRevision), if known */
	FString WorkspaceRevision;
};
