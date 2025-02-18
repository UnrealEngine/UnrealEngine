// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangePipelineBase.h"
#include "InterchangeSourceData.h"

#include "InterchangeUSDPipeline.generated.h"

class UInterchangeBaseNodeContainer;

UCLASS(BlueprintType)
class INTERCHANGEPIPELINES_API UInterchangeUsdPipeline : public UInterchangePipelineBase
{
	GENERATED_BODY()

	UInterchangeUsdPipeline();

public:
	UPROPERTY(
		EditAnywhere,
		BlueprintReadWrite,
		Category = "Common",
		meta = (StandAlonePipelineProperty = "True", PipelineInternalEditionData = "True")
	)
	FString PipelineDisplayName;

	/** Only import translated nodes from imageable prims (Xforms, Meshes, etc.) with these specific purposes from the USD file */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "USD", meta = (Bitmask, BitmaskEnum = "/Script/UnrealUSDWrapper.EUsdPurpose"))
	int32 GeometryPurpose;

	/**
	 * The translator always emits a scene node for the stage pseudoroot. Setting this option to false means we will remove it from
	 * the factory nodes, making top-level prims lead to top-level actors and components.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "USD")
	bool bImportPseudoRoot;

public:

	virtual void ExecutePostFactoryPipeline(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FString& NodeKey, UObject* CreatedAsset, bool bIsAReimport) override;

protected:
	virtual void ExecutePipeline(
		UInterchangeBaseNodeContainer* BaseNodeContainer,
		const TArray<UInterchangeSourceData*>& SourceDatas,
		const FString& ContentBasePath
	) override;

	virtual bool CanExecuteOnAnyThread(EInterchangePipelineTask PipelineTask) override;
};
