// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantImporter.h"

#include "AssetImportTask.h"
#include "IAssetTools.h"
#include "InterchangeGenericAssetsPipeline.h"
#include "InterchangeGenericMaterialPipeline.h"
#include "InterchangeGenericMeshPipeline.h"
#include "InterchangeGenericTexturePipeline.h"
#include "InterchangeProjectSettings.h"
#include "MegaPlantImportPipeline.h"

#include "Async/Async.h"

UObject* FMegaPlantImporter::GetImportOptions(const FString& SourceFile, UObject* const OptionsOuter)
{
	check(OptionsOuter);

	const UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();
	const UInterchangeSourceData* SourceData = UInterchangeManager::CreateSourceData(SourceFile);
	if (InterchangeManager.IsInterchangeImportEnabled() && InterchangeManager.CanTranslateSourceData(SourceData))
	{
		const FName PipelineStackName = FInterchangeProjectSettingsUtils::GetDefaultPipelineStackName(false, *SourceData);
		const FInterchangeImportSettings& InterchangeImportSettings = FInterchangeProjectSettingsUtils::GetDefaultImportSettings(false);
		if (const FInterchangePipelineStack* const PipelineStack = InterchangeImportSettings.PipelineStacks.Find(PipelineStackName))
		{
			const TArray<FSoftObjectPath>* Pipelines = &PipelineStack->Pipelines;
			UE::Interchange::FScopedTranslator ScopedTranslator(SourceData);
			for (const FInterchangeTranslatorPipelines& TranslatorPipelines : PipelineStack->PerTranslatorPipelines)
			{
				const UClass* TranslatorClass = TranslatorPipelines.Translator.LoadSynchronous();
				if (ScopedTranslator.GetTranslator() && ScopedTranslator.GetTranslator()->IsA(TranslatorClass))
				{
					Pipelines = &TranslatorPipelines.Pipelines;
					break;
				}
			}

			UInterchangePipelineStackOverride* StackOverride = NewObject<UInterchangePipelineStackOverride>(OptionsOuter);

			for (const FSoftObjectPath& Pipeline : *Pipelines)
			{
				UInterchangePipelineBase* const DefaultPipeline = Cast<UInterchangePipelineBase>(Pipeline.TryLoad());
				if (!DefaultPipeline)
				{
					continue;
				}
				if (UInterchangePipelineBase* GeneratedPipeline = UE::Interchange::GeneratePipelineInstance(Pipeline))
				{
					GeneratedPipeline->TransferAdjustSettings(DefaultPipeline);
					GeneratedPipeline->AddToRoot();
					if (UInterchangeGenericAssetsPipeline* const GenericAssetsPipeline = Cast<UInterchangeGenericAssetsPipeline>(GeneratedPipeline))
					{
						GenericAssetsPipeline->bSceneNameSubFolder = false;
						GenericAssetsPipeline->bAssetTypeSubFolders = false;
						GenericAssetsPipeline->MeshPipeline->bImportStaticMeshes = true;
						GenericAssetsPipeline->MeshPipeline->bImportSkeletalMeshes = true;
						GenericAssetsPipeline->MeshPipeline->bCombineStaticMeshes = false;
						GenericAssetsPipeline->MeshPipeline->SkeletalMeshImportContentType = EInterchangeSkeletalMeshContentType::All;
						GenericAssetsPipeline->MeshPipeline->bGenerateLightmapUVs = true;
						GenericAssetsPipeline->MeshPipeline->bBuildNanite = true;
						GenericAssetsPipeline->MaterialPipeline->bImportMaterials = true;
						GenericAssetsPipeline->MaterialPipeline->TexturePipeline->bImportTextures = true;

						GenericAssetsPipeline->MaterialPipeline->MaterialImport = EInterchangeMaterialImportOption::ImportAsMaterialInstances;
						GenericAssetsPipeline->CommonMeshesProperties->bRecomputeNormals = false;
						GenericAssetsPipeline->CommonMeshesProperties->bComputeWeightedNormals = false;
						GenericAssetsPipeline->CommonMeshesProperties->VertexColorImportOption = EInterchangeVertexColorImportOption::IVCIO_Replace;
					}
					if (UInterchangeGenericTexturePipeline* const GenericTexturePipeline = Cast<
						UInterchangeGenericTexturePipeline>(GeneratedPipeline))
					{
						GenericTexturePipeline->bAllowNonPowerOfTwo = true;
						GenericTexturePipeline->bDetectNormalMapTexture = true;
					}

					StackOverride->OverridePipelines.Add(GeneratedPipeline);
				}
			}

			UMegaPlantImportPipeline* MegaPlantImportPipeline = NewObject<UMegaPlantImportPipeline>();
			MegaPlantImportPipeline->AddToRoot();
			StackOverride->OverridePipelines.Add(MegaPlantImportPipeline);

			return StackOverride;
		}
		return nullptr;
	}

	return nullptr;
}

void FMegaPlantImporter::CleanImportOptions(UObject* const Options)
{
	if (const UInterchangePipelineStackOverride* const InterchangeOptions = Cast<UInterchangePipelineStackOverride>(Options))
	{
		for (const FSoftObjectPath& OverridePipeline : InterchangeOptions->OverridePipelines)
		{
			if (UObject* const LoadedPipeline = OverridePipeline.TryLoad())
				LoadedPipeline->RemoveFromRoot();
		}
	}
}

void FMegaPlantImporter::ImportFoliage(const FString& Source, const FString& Destination, const TFunction<void(const TArray<UObject*>&)>& Callback)
{
	UAssetImportTask* MeshImportTask = NewObject<UAssetImportTask>();
	MeshImportTask->AddToRoot();

	MeshImportTask->bAutomated = true;
	MeshImportTask->bSave = false;
	MeshImportTask->bAsync = true;
	MeshImportTask->Filename = Source;
	
	MeshImportTask->DestinationPath = Destination;
	MeshImportTask->bReplaceExisting = true;
	MeshImportTask->Options = GetImportOptions(Source, MeshImportTask);

	IAssetTools::Get().ImportAssetTasks({MeshImportTask});

	Async(
		EAsyncExecution::Thread,
		[MeshImportTask, Callback]()
		{
			TArray<UObject*> ImportedObjects;
			if (MeshImportTask->AsyncResults.IsValid())
			{
				FPlatformProcess::ConditionalSleep([=]() { return MeshImportTask->IsAsyncImportComplete(); }, 0.25f);
				ImportedObjects.Append(MeshImportTask->AsyncResults->GetImportedObjects());
			}
			else
			{
				ImportedObjects.Append(MeshImportTask->GetObjects());
			}
			Callback(ImportedObjects);
			CleanImportOptions(MeshImportTask->Options);
			MeshImportTask->RemoveFromRoot();
		}
	);
}
