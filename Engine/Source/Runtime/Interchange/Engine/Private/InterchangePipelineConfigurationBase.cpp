// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangePipelineConfigurationBase.h"

#include "InterchangeImportPresetAsset.h"
#include "InterchangeImportPresetUtilities.h"
#include "InterchangeManager.h"
#include "InterchangePipelineUtilities.h"
#include "InterchangeProjectSettings.h"

#include "AssetRegistry/AssetData.h"

EInterchangePipelineConfigurationDialogResult UInterchangePipelineConfigurationBase::ShowPipelineConfigurationDialog(TSharedPtr<UE::Interchange::FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper)
{
	if (AsyncHelper.IsValid() && AsyncHelper->HasValidSourceState())
	{
		UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();

		if (!InterchangeManager.TranslateSourceData(AsyncHelper))
		{
			return EInterchangePipelineConfigurationDialogResult::Cancel;
		}

		EInterchangePipelineConfigurationDialogResult Result;
		TArray<UInterchangePipelineBase*> OutPipelines;
		TArray<FInterchangeStackInfo> PipelineStacks = InterchangeManager.BuildPipelineStack(*AsyncHelper);

		if (AsyncHelper->TaskData.bIsReimport)
		{
			Result = ScriptedShowReimportPipelineConfigurationDialog(PipelineStacks,
				OutPipelines,
				AsyncHelper->SourceDatas[0],
				AsyncHelper->Translators[0],
				AsyncHelper->BaseNodeContainers[0].Get(),
				AsyncHelper->TaskData.ReimportObject,
				AsyncHelper->TaskData.ImportType == UE::Interchange::EImportType::ImportType_Scene
			);
		}
		else if (AsyncHelper->TaskData.ImportType == UE::Interchange::EImportType::ImportType_Scene)
		{
			Result = ScriptedShowScenePipelineConfigurationDialog(PipelineStacks,
				OutPipelines,
				AsyncHelper->SourceDatas[0],
				AsyncHelper->Translators[0],
				AsyncHelper->BaseNodeContainers[0].Get()
			);
		}
		else
		{
			Result = ScriptedShowPipelineConfigurationDialog(PipelineStacks,
				OutPipelines,
				AsyncHelper->SourceDatas[0],
				AsyncHelper->Translators[0],
				AsyncHelper->BaseNodeContainers[0].Get()
			);
		}

		if (Result != EInterchangePipelineConfigurationDialogResult::Cancel)
		{
			AsyncHelper->SetPipelines(OutPipelines, /*bDuplicate=*/false);
		}

		return Result;
	}

	return EInterchangePipelineConfigurationDialogResult::Cancel;
}

EInterchangePipelineConfigurationDialogResult UInterchangePipelineConfigurationBase::ShowTestPlanConfigurationDialog(TSharedPtr<UE::Interchange::FImportAsyncHelper, ESPMode::ThreadSafe> AsyncHelper)
{
	if (AsyncHelper.IsValid() && AsyncHelper->HasValidSourceState())
	{
		UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();

		if (!InterchangeManager.TranslateSourceData(AsyncHelper))
		{
			return EInterchangePipelineConfigurationDialogResult::Cancel;
		}

		TArray<FInterchangeStackInfo> PipelineStacks = InterchangeManager.BuildPipelineStack(*AsyncHelper);

		EInterchangePipelineConfigurationDialogResult Result;
		TArray<UInterchangePipelineBase*> OutPipelines;
		Result = ScriptedShowTestPlanConfigurationDialog(PipelineStacks,
			OutPipelines,
			AsyncHelper->SourceDatas[0],
			AsyncHelper->Translators[0],
			AsyncHelper->BaseNodeContainers[0].Get(),
			AsyncHelper->TaskData.ReimportObject,
			AsyncHelper->TaskData.ImportType == UE::Interchange::EImportType::ImportType_Scene,
			AsyncHelper->TaskData.bIsReimport
		);

		if (Result != EInterchangePipelineConfigurationDialogResult::Cancel)
		{
			AsyncHelper->SetPipelines(OutPipelines, /*bDuplicate=*/false);
		}

		return Result;
	}

	return EInterchangePipelineConfigurationDialogResult::Cancel;
}
