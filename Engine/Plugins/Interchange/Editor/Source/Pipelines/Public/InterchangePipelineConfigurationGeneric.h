// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangePipelineConfigurationBase.h"

#include "InterchangePipelineConfigurationGeneric.generated.h"

#define UE_API INTERCHANGEEDITORPIPELINES_API

class UInterchangeBaseNodeContainer;
class UInterchangeSourceData;

UCLASS(MinimalAPI, BlueprintType, editinlinenew)
class UInterchangePipelineConfigurationGeneric : public UInterchangePipelineConfigurationBase
{
	GENERATED_BODY()

public:

protected:

	UE_API virtual EInterchangePipelineConfigurationDialogResult ShowPipelineConfigurationDialog(TArray<FInterchangeStackInfo>& PipelineStacks
		, TArray<UInterchangePipelineBase*>& OutPipelines
		, TWeakObjectPtr<UInterchangeSourceData> SourceData
		, TWeakObjectPtr <UInterchangeTranslatorBase> Translator
		, TWeakObjectPtr<UInterchangeBaseNodeContainer> BaseNodeContainer) override;
	UE_API virtual EInterchangePipelineConfigurationDialogResult ShowScenePipelineConfigurationDialog(TArray<FInterchangeStackInfo>& PipelineStacks
		, TArray<UInterchangePipelineBase*>& OutPipelines
		, TWeakObjectPtr<UInterchangeSourceData> SourceData
		, TWeakObjectPtr <UInterchangeTranslatorBase> Translator
		, TWeakObjectPtr<UInterchangeBaseNodeContainer> BaseNodeContainer) override;
	UE_API virtual EInterchangePipelineConfigurationDialogResult ShowReimportPipelineConfigurationDialog(TArray<FInterchangeStackInfo>& PipelineStacks
		, TArray<UInterchangePipelineBase*>& OutPipelines
		, TWeakObjectPtr<UInterchangeSourceData> SourceData
		, TWeakObjectPtr <UInterchangeTranslatorBase> Translator
		, TWeakObjectPtr<UInterchangeBaseNodeContainer> BaseNodeContainer
		, TWeakObjectPtr <UObject> ReimportAsset
		, bool bSceneImport) override;
	UE_API virtual EInterchangePipelineConfigurationDialogResult ShowTestPlanConfigurationDialog(TArray<FInterchangeStackInfo>& PipelineStacks
		, TArray<UInterchangePipelineBase*>& OutPipelines
		, TWeakObjectPtr<UInterchangeSourceData> SourceData
		, TWeakObjectPtr <UInterchangeTranslatorBase> Translator
		, TWeakObjectPtr<UInterchangeBaseNodeContainer> BaseNodeContainer
		, TWeakObjectPtr <UObject> ReimportAsset
		, bool bSceneImport
		, bool bReimport) override;
};

#undef UE_API
