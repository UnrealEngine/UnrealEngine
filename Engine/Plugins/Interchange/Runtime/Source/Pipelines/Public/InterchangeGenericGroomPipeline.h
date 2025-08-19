// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangePipelineBase.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "UObject/ObjectMacros.h"

#include "InterchangeGenericGroomPipeline.generated.h"

#define UE_API INTERCHANGEPIPELINES_API

UCLASS(MinimalAPI, BlueprintType, editinlinenew)
class UInterchangeGenericGroomPipeline : public UInterchangePipelineBase
{
	GENERATED_BODY()

public:
	static UE_API FString GetPipelineCategory(UClass* AssetClass);

	/** The name of the pipeline that will be displayed in the import dialog. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Grooms", meta = (StandAlonePipelineProperty = "True", PipelineInternalEditionData = "True"))
	FString PipelineDisplayName;

	/** If enabled, allow the import of groom-type assets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Grooms")
	bool bEnableGroomTypesImport = false;

	/** If enabled, import all groom assets found in the source. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Grooms")
	bool bImportGrooms = true;

protected:

	UE_API virtual void ExecutePipeline(UInterchangeBaseNodeContainer* BaseNodeContainer, const TArray<UInterchangeSourceData*>& SourceDatas, const FString& ContentBasePath) override;

public:
#if WITH_EDITOR
	UE_API virtual void GetSupportAssetClasses(TArray<UClass*>& PipelineSupportAssetClasses) const override;
#endif
};

#undef UE_API