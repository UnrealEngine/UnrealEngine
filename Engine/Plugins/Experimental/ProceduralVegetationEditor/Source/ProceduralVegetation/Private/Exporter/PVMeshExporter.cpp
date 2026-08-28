// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Exporter/PVMeshExporter.h"

#include "DynamicWindImportData.h"
#include "DynamicWindSkeletalData.h"
#include "EngineAnalytics.h"
#include "Facades/PVAttributesNames.h"
#include "MaterialDomain.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "ProceduralVegetation.h"
#include "ProceduralVegetationLink.h"
#include "ProceduralVegetationModule.h"
#include "Helpers/PVMeshBuffer.h"
#include "PVWindSettings.h"
#include "RenderUtils.h"
#include "StaticMeshResources.h"

#include "Animation/Skeleton.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

#include "Exporter/PVAssetHelpers.h"
#include "Exporter/PVExportEntry.h"
#include "Exporter/PVExportHelper.h"
#include "Exporter/PVNaniteAssemblyBuilder.h"

#include "Facades/PVBoneFacade.h"

#include "Generators/MeshShapeGenerator.h"

#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/Facades/CollectionConstraintOverrideFacade.h"

#include "HAL/FileManager.h"

#include "Helpers/PVAnalyticsHelper.h"

#include "Params/PVExportParams.h"

#include "PhysicsEngine/PhysicsAsset.h"

#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "PVExportHelper"

namespace PV::Export
{
	struct FPVExportOptions
	{
		bool bShouldExportFoliage = true;

		struct
		{
			bool bEnable = true;
			ENaniteShapePreservation ShapePreservation = ENaniteShapePreservation::None;
			bool bBuildAssemblies = true;
		} Nanite;

		bool bEnableCollision = true;
		EPVCollisionGeneration CollisionGeneration = EPVCollisionGeneration::AllGenerations;

		TObjectPtr<const UPVWindSettings> WindSettings = nullptr;

		TObjectPtr<UPhysicsAsset> PhysicsAsset = nullptr;
	};

	bool ExportCollectionToStaticMesh(
		TObjectPtr<UStaticMesh> ExportMesh,
		const FManagedArrayCollection& Collection,
		FPVExportOptions ExportOptions,
		TArray<UPackage*>& OutModifiedPackages,
		FExportProgressHandler& ExportProgressHandler
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::Internal::ExportCollectionToStaticMesh);

		FPVMeshBuffer VegetationMesh;
		VegetationMesh.DisableBones();

		TUniquePtr<FGeometryCollection> InGeometryCollection(Collection.NewCopy<FGeometryCollection>());

		TArray<FSoftObjectPath> FoliagePaths;
		TArray<TArray<FTransform>> FoliageInstanceTransforms;
		bool bHasFoliage = Internal::GetFoliageInstances(Collection, FoliagePaths, FoliageInstanceTransforms);
		bHasFoliage &= FoliagePaths.Num() > 0 && FoliageInstanceTransforms.Num() > 0;

		ExportProgressHandler.UpdateStage(EExportMeshStage::InitializingExportMesh);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::InitializingExportMesh);

			FAppendFromMeshOptions Options;
			Options.bCopyBones = false;
			Options.bCreateDefaultBoneHierarchy = false;
			Options.SetMaterials(Internal::GetMaterialsFromCollection(*InGeometryCollection));

			if (!ExportProgressHandler.UpdateStageProgress(0.2f))
			{
				return false;
			}

			VegetationMesh.AppendFromGeometryCollection(*InGeometryCollection, Options);

			if (!ExportProgressHandler.UpdateStageProgress(1.f))
			{
				return false;
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::AddingCollision);
		{
			if (ExportOptions.bEnableCollision)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::AddingCollision);

				// TODO: Can be optimized
				Internal::AddCollisionToStaticMesh(Collection, ExportMesh);
				if (!ExportProgressHandler.UpdateStageProgress(1.f))
				{
					return false;
				}
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::CombiningMeshes);
		{
			if (!ExportOptions.Nanite.bBuildAssemblies && ExportOptions.bShouldExportFoliage)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::CombiningMeshes);

				const int32 NumInstances = Collection.NumElements(GroupNames::FoliageGroup);

				TArray<FTransform> FoliageTransforms;
				FoliageTransforms.Reserve(NumInstances);
				TArray<TSharedPtr<FMeshDescription>> FoliageMeshes;
				FoliageMeshes.Reserve(NumInstances);
				TArray<TArray<FSoftObjectPath>> FoliageMaterials;
				FoliageMaterials.Reserve(NumInstances);

				for (int32 Index = 0; Index < FoliagePaths.Num(); ++Index)
				{
					TObjectPtr<UObject> MeshObject = FoliagePaths[Index].TryLoad(nullptr, static_cast<ELoadFlags>(LOAD_NoWarn | LOAD_Quiet));
					TArray<FSoftObjectPath> CurrentFoliageMaterials;
					if (TSharedPtr<FMeshDescription> FoliageMeshDescription = Internal::GetMeshDescriptionFromMesh(MeshObject, CurrentFoliageMaterials))
					{
						for (int32 FoliageInstanceIndex = 0; FoliageInstanceIndex < FoliageInstanceTransforms[Index].Num(); ++FoliageInstanceIndex)
						{
							FoliageTransforms.Add(FoliageInstanceTransforms[Index][FoliageInstanceIndex]);
							FoliageMeshes.Add(FoliageMeshDescription);
							FoliageMaterials.Add(CurrentFoliageMaterials);
						}
					}
				}

				if (!ExportProgressHandler.UpdateStageProgress(0.5f))
				{
					return false;
				}

				if (bHasFoliage)
				{
					FAppendFromMeshOptions Options;
					Options.bCopyBones = false;
					Options.bCreateDefaultBoneHierarchy = false;
					Options.InstanceTransforms = MoveTemp(FoliageTransforms);
					Options.InstanceMaterials = MoveTemp(FoliageMaterials);
					VegetationMesh.AppendFromMeshDescriptions(FoliageMeshes, Options);
				}

				if (!ExportProgressHandler.UpdateStageProgress(1.f))
				{
					return false;
				}
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::CopyingMeshDataToOutputMesh);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::CopyingMeshDataToOutputMesh);

			VegetationMesh.CopyToStaticMesh(ExportMesh, 0);
			if (!ExportProgressHandler.UpdateStageProgress(1.f))
			{
				return false;
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::BuildingNaniteAssemblies);
		{
			if (ExportOptions.Nanite.bBuildAssemblies && ExportOptions.bShouldExportFoliage)
			{
				if (NaniteAssembliesSupported())
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::BuildingNaniteAssemblies);

					if (bHasFoliage)
					{
						FPVNaniteAssemblyBuilderOptions Options;
						Options.PartInstances = FoliageInstanceTransforms;

						FPVNaniteAssemblyBuilder AssemblyBuilder(ExportMesh, FoliagePaths, Options);
						if (!AssemblyBuilder.Build())
						{
							return false;
						}
						OutModifiedPackages.Append(AssemblyBuilder.GetCreatedPackages());
					}

					if (!ExportProgressHandler.UpdateStageProgress(1.f))
					{
						return false;
					}
				}
				else
				{
					UE_LOGF(LogProceduralVegetation, Warning,
						"Failed to build Nanite Assemblies, because neither Nanite Foliage nor Nanite Assemblies are enabled for the project.");
				}
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::BuildingMesh);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::BuildingMesh);

			for (int32 ModelIndex = 0; ModelIndex < ExportMesh->GetNumSourceModels(); ++ModelIndex)
			{
				FStaticMeshSourceModel& SourceModel = ExportMesh->GetSourceModel(ModelIndex);
				SourceModel.BuildSettings.bRecomputeNormals = false;
				SourceModel.BuildSettings.bRecomputeTangents = false;
			}

			FMeshNaniteSettings& NaniteSettings = ExportMesh->GetNaniteSettings();
			NaniteSettings.bEnabled = ExportOptions.Nanite.bEnable;
			NaniteSettings.ShapePreservation = ExportOptions.Nanite.ShapePreservation;
			ExportMesh->Build(true);

			if (!ExportProgressHandler.UpdateStageProgress(1.f))
			{
				return false;
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::Complete, 1.f);
		return true;
	}


	bool ExportCollectionToSkeletalMesh(
		TObjectPtr<USkeletalMesh> ExportMesh,
		const FManagedArrayCollection& Collection,
		FPVExportOptions ExportOptions,
		TArray<UPackage*>& OutModifiedPackages,
		FExportProgressHandler& ExportProgressHandler
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::Internal::ExportCollectionToSkeletalMesh);

		constexpr float BlendStiffness = 0.2f;

		FPVMeshBuffer VegetationMesh;
		VegetationMesh.DisableBones();

		TUniquePtr<FGeometryCollection> CopyCollection(Collection.NewCopy<FGeometryCollection>());

		Facades::FBoneFacade BoneFacade = Facades::FBoneFacade(*CopyCollection);
		TArray<Facades::FBoneNode> BoneNodes = BoneFacade.GetBoneDataFromCollection();
		if (BoneNodes.IsEmpty())
		{
			BoneFacade.CreateBoneData(BoneNodes, 0);
		}
		if (BoneNodes.IsEmpty())
		{
			// Everything below skins to these bones, and foliage instances resolve their parent against
			// them, so an empty skeleton cannot produce a usable skeletal mesh.
			UE_LOGF(LogProceduralVegetation, Error, "Failed to export skeletal mesh: no bones could be created from the growth data.");
			return false;
		}
		for (int32 BoneIndex = 0; BoneIndex < BoneNodes.Num(); BoneIndex++)
		{
			BoneNodes[BoneIndex].BoneIndex = BoneIndex;
		}

		TArray<FSoftObjectPath> FoliagePaths;
		TArray<TArray<FTransform>> FoliageInstanceTransforms;
		TArray<TArray<int32>> FoliageInstancesParentBones;
		Internal::GetFoliageInstances(Collection, FoliagePaths, FoliageInstanceTransforms, &BoneNodes, &FoliageInstancesParentBones);

		ExportProgressHandler.UpdateStage(EExportMeshStage::InitializingExportMesh);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::InitializingExportMesh);

			FAppendFromMeshOptions Options;
			Options.bCopyBones = false;
			Options.bCreateDefaultBoneHierarchy = false;
			Options.SetMaterials(Internal::GetMaterialsFromCollection(*CopyCollection));

			if (!ExportProgressHandler.UpdateStageProgress(0.2f))
			{
				return false;
			}

			VegetationMesh.AppendFromGeometryCollection(*CopyCollection, Options);

			if (!ExportProgressHandler.UpdateStageProgress(1.f))
			{
				return false;
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::CreatingSkeleton);
		{
			VegetationMesh.SetNumBones(BoneNodes.Num());
			for (const Facades::FBoneNode& BoneNode : BoneNodes)
			{
				VegetationMesh.SetBoneName(BoneNode.BoneIndex, BoneNode.BoneName.ToString());
				VegetationMesh.SetBoneParent(BoneNode.BoneIndex, BoneNode.ParentBoneIndex);
				FTransform BoneTransform = BoneNode.BoneTransform;
				if (BoneNode.ParentBoneIndex != INDEX_NONE)
				{
					BoneTransform = BoneTransform * FTransform(BoneNodes[BoneNode.ParentBoneIndex].AbsolutePosition);
				}
				VegetationMesh.SetBoneTransform(BoneNode.BoneIndex, BoneTransform);
			}

			if (!ExportProgressHandler.UpdateStageProgress(0.2f))
			{
				return false;
			}

			const TArray<UE::AnimationCore::FBoneWeights> VertexWeights = Internal::GetVertexBoneWeights(Collection, BoneNodes, BlendStiffness);
			ParallelFor(
				VegetationMesh.NumVertices(),
				[&](const int32 VertexIndex)
					{
						VegetationMesh.SetVertexBoneWeights(VertexIndex, VertexWeights[VertexIndex].ToArrayView());
					}
			);

			if (!ExportProgressHandler.UpdateStageProgress(0.5f))
			{
				return false;
			}

			if (ExportOptions.PhysicsAsset)
			{
				// TODO: Can be optimized
				Internal::SetupPhysicAsset(Collection, ExportOptions.CollisionGeneration, ExportOptions.PhysicsAsset, BoneNodes);
			}

			if (!ExportProgressHandler.UpdateStageProgress(1.f))
			{
				return false;
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::CombiningMeshes);
		{
			if (!ExportOptions.Nanite.bBuildAssemblies && ExportOptions.bShouldExportFoliage)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::CombiningMeshes);

				const int32 NumInstances = Collection.NumElements(GroupNames::FoliageGroup);

				TArray<FTransform> FoliageTransforms;
				FoliageTransforms.Reserve(NumInstances);
				TArray<int32> FoliageParentBones;
				FoliageParentBones.Reserve(NumInstances);
				TArray<TSharedPtr<FMeshDescription>> FoliageMeshes;
				FoliageMeshes.Reserve(NumInstances);
				TArray<TArray<FSoftObjectPath>> FoliageMaterials;
				FoliageMaterials.Reserve(NumInstances);

				for (int32 Index = 0; Index < FoliagePaths.Num(); ++Index)
				{
					TObjectPtr<UObject> MeshObject = FoliagePaths[Index].TryLoad(nullptr, static_cast<ELoadFlags>(LOAD_NoWarn | LOAD_Quiet));
					TArray<FSoftObjectPath> CurrentFoliageMaterials;
					if (TSharedPtr<FMeshDescription> FoliageMeshDescription = Internal::GetMeshDescriptionFromMesh(MeshObject, CurrentFoliageMaterials))
					{
						if (!FoliageInstancesParentBones.IsValidIndex(Index)
							|| FoliageInstancesParentBones[Index].Num() != FoliageInstanceTransforms[Index].Num())
						{
							ensureMsgf(false, TEXT("Foliage instance transforms and parent bones are out of sync for foliage %d, aborting export."), Index);
							return false;
						}

						for (int32 FoliageInstanceIndex = 0; FoliageInstanceIndex < FoliageInstanceTransforms[Index].Num(); ++FoliageInstanceIndex)
						{
							FoliageTransforms.Add(FoliageInstanceTransforms[Index][FoliageInstanceIndex]);
							FoliageMeshes.Add(FoliageMeshDescription);
							FoliageMaterials.Add(CurrentFoliageMaterials);
							FoliageParentBones.Add(FoliageInstancesParentBones[Index][FoliageInstanceIndex]);
						}
					}
				}

				if (!ExportProgressHandler.UpdateStageProgress(1.f))
				{
					return false;
				}

				FAppendFromMeshOptions Options;
				Options.bCopyBones = false;
				Options.bCreateDefaultBoneHierarchy = true;
				Options.BoneParentCopyBehavior = EBoneParentCopyBehavior::UseBoneParents;
				Options.BoneParents = MoveTemp(FoliageParentBones);
				Options.InstanceTransforms = MoveTemp(FoliageTransforms);
				Options.InstanceMaterials = MoveTemp(FoliageMaterials);
				Options.BoneNamePrefix = "Foliage";
				VegetationMesh.AppendFromMeshDescriptions(FoliageMeshes, Options);

				if (!ExportProgressHandler.UpdateStageProgress(1.f))
				{
					return false;
				}
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::CopyingMeshDataToOutputMesh);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::CopyingMeshDataToOutputMesh);

			VegetationMesh.CopyToSkeletalMesh(ExportMesh, 0);

			if (!ExportProgressHandler.UpdateStageProgress(0.7f))
			{
				return false;
			}

			TObjectPtr<USkeleton> Skeleton = ExportMesh->GetSkeleton();
			Skeleton->RecreateBoneTree(ExportMesh);

			if (!ExportProgressHandler.UpdateStageProgress(1.f))
			{
				return false;
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::BuildingNaniteAssemblies);
		{
			if (ExportOptions.Nanite.bBuildAssemblies && ExportOptions.bShouldExportFoliage)
			{
				if (NaniteAssembliesSupported())
				{
					TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::BuildingNaniteAssemblies);

					FPVNaniteAssemblyBuilderOptions Options;
					Options.PartInstances = MoveTemp(FoliageInstanceTransforms);
					Options.PartBoneParents = MoveTemp(FoliageInstancesParentBones);

					FPVNaniteAssemblyBuilder AssemblyBuilder(ExportMesh, FoliagePaths, Options);
					if (!AssemblyBuilder.Build())
					{
						return false;
					}
					OutModifiedPackages.Append(AssemblyBuilder.GetCreatedPackages());

					if (!ExportProgressHandler.UpdateStageProgress(1.f))
					{
						return false;
					}
				}
				else
				{
					UE_LOGF(LogProceduralVegetation, Warning,
						"Failed to build Nanite Assemblies, because neither Nanite Foliage nor Nanite Assemblies are enabled for the project.");
				}
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::ImportingDynamicWind);
		{
			const bool bWindDataExist = ExportMesh->HasAssetUserDataOfClass(UDynamicWindSkeletalData::StaticClass());
			const bool bOverwriteWindSettings = ExportOptions.WindSettings ? ExportOptions.WindSettings->bOverwriteExisting : false;

			FDynamicWindSkeletalImportData ImportData;
			Internal::BuildWindImportData(ImportData, *CopyCollection, BoneNodes);

			if (ExportOptions.WindSettings)
			{
				ImportData.SimulationGroups = ExportOptions.WindSettings->SimulationGroupData;
			}

			if (bWindDataExist && !bOverwriteWindSettings)
			{
				if (
					UDynamicWindSkeletalData* WindSkeletalData = Cast<UDynamicWindSkeletalData>(
						ExportMesh->GetAssetUserDataOfClass(UDynamicWindSkeletalData::StaticClass())
					)
				)
				{
					ImportData.SimulationGroups = WindSkeletalData->SimulationGroups;
				}
			}

			if (!DynamicWind::ImportSkeletalData(*ExportMesh, ImportData))
			{
				UE_LOGF(LogProceduralVegetation, Warning, "Failed to build wind data");
			}

			if (!ExportProgressHandler.UpdateStageProgress(1.f))
			{
				return false;
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::BuildingMesh);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::EExportMeshStage::BuildingMesh);

			for (int32 ModelIndex = 0; ModelIndex < ExportMesh->GetNumSourceModels(); ++ModelIndex)
			{
				FSkeletalMeshSourceModel& SourceModel = ExportMesh->GetSourceModel(ModelIndex);
				SourceModel.BuildSettings.bRecomputeNormals = false;
				SourceModel.BuildSettings.bRecomputeTangents = false;
				SourceModel.BuildSettings.BoneInfluenceLimit = 2;
				SourceModel.BuildSettings.bOptimizeForInstancing = true;
			}

			FMeshNaniteSettings NaniteSettings = ExportMesh->GetNaniteSettings();
			NaniteSettings.bEnabled = ExportOptions.Nanite.bEnable;
			NaniteSettings.ShapePreservation = ExportOptions.Nanite.ShapePreservation;
			ExportMesh->SetNaniteSettings(NaniteSettings);
			ExportMesh->Build();

			if (!ExportProgressHandler.UpdateStageProgress(1.f))
			{
				return false;
			}
		}

		ExportProgressHandler.UpdateStage(EExportMeshStage::Complete, 1.f);
		return true;
	}

	EExportResult ExportCollectionAsMesh(
		const TObjectPtr<UProceduralVegetation> InProceduralVegetation,
		const FManagedArrayCollection& Collection,
		const TObjectPtr<UPVExportEntry>& ExportEntry,
		TArray<FString>& OutCreatedAssets,
		const FStatusReportCallback& StatusReportCallback
	)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Export::ExportCollectionAsMesh);

		const FPVExportParams& ExportParams = ExportEntry->Settings->ExportSettings;

		TArray<UPackage*> ModifiedPackages;

		const FDateTime ExportStartTime = FDateTime::Now();

		TArray<FAnalyticsEventAttribute> AnalyticsEventAttribute = Analytics::GatherExportCommonAttributes(Collection, ExportParams);
		Analytics::SendExportStartEvent(AnalyticsEventAttribute);

		const auto ExitWithResult = [&](EExportResult InResult) -> EExportResult
			{
				const static auto ExportResultToAnalyticsResult = [](EExportResult InExportResult)-> PV::Analytics::EExportResult
					{
						switch (InExportResult)
						{
						case EExportResult::Success:
							return PV::Analytics::EExportResult::Success;
						case EExportResult::Fail:
							return PV::Analytics::EExportResult::Failed;
						case EExportResult::Cancelled:
							return PV::Analytics::EExportResult::Failed;
						case EExportResult::Skipped:
							return PV::Analytics::EExportResult::Skipped;
						}
						ensure(false);
						return PV::Analytics::EExportResult::Failed;
					};

				if (InResult != EExportResult::Success)
				{
					PV::Utilities::CleanupPackages(ModifiedPackages);
				}

				const double ExportTime = (FDateTime::Now() - ExportStartTime).GetTotalSeconds();
				Analytics::SendExportFinishedEvent(MoveTemp(AnalyticsEventAttribute), ExportTime, ExportResultToAnalyticsResult(InResult));
				return InResult;
			};

		const auto ExitWithAssetPathResult = [&](const PV::Utilities::EGetValidAssetPathResult InAssetPathResult) -> EExportResult
			{
				if (InAssetPathResult == PV::Utilities::EGetValidAssetPathResult::SkipAsset)
				{
					return ExitWithResult(EExportResult::Skipped);
				}

				return ExitWithResult(EExportResult::Fail);
			};

		PV::Utilities::EGetValidAssetPathResult AssetPathResult;

		FString MeshName = ExportParams.MeshName.ToString();
		FString MeshPackageName = ExportParams.GetOutputMeshPackagePath();
		AssetPathResult = PV::Utilities::GetValidAssetPath(ExportParams.ReplacePolicy, ExportParams.GetMeshClass(), MeshPackageName, MeshName);
		if (AssetPathResult != PV::Utilities::EGetValidAssetPathResult::Success)
		{
			return ExitWithAssetPathResult(AssetPathResult);
		}

		const bool bShouldExportFoliage = ExportEntry->bExportFoliage;
		const bool bEnableNanite = ExportParams.bEnableNanite && PV::Utilities::IsNaniteSupported();
		const bool bCreateNaniteFoliage = bEnableNanite && ExportParams.bCreateNaniteFoliage && NaniteAssembliesSupported();

		FExportProgressHandler ExportProgressHandler;
		ExportProgressHandler.OnExportProgressUpdate.BindLambda(StatusReportCallback);
		if (bCreateNaniteFoliage)
		{
			EnumAddFlags(ExportProgressHandler.ExportMeshStageMask, EExportMeshStageMask::BuildNaniteAssemblies);
		}
		if (ExportParams.ExportMeshType == EPVExportMeshType::SkeletalMesh)
		{
			EnumAddFlags(ExportProgressHandler.ExportMeshStageMask, EExportMeshStageMask::ExportSkeletalMesh);
		}
		if (ExportParams.IsCollisionEnable())
		{
			EnumAddFlags(ExportProgressHandler.ExportMeshStageMask, EExportMeshStageMask::AddCollision);
		}

		ExportProgressHandler.Initialize();

		if (ExportParams.ExportMeshType == EPVExportMeshType::StaticMesh)
		{
			const TObjectPtr<UStaticMesh> ExportMesh = NewObject<UStaticMesh>(
				PV::Utilities::CreateAssetPackage(MeshPackageName),
				NAME_None,
				Utilities::NewObjectFlags
			);

			FPVExportOptions Options;
			Options.bShouldExportFoliage = bShouldExportFoliage;
			Options.Nanite.bEnable = bEnableNanite;
			Options.Nanite.bBuildAssemblies = bCreateNaniteFoliage;
			Options.Nanite.ShapePreservation = ExportParams.NaniteShapePreservation;
			Options.bEnableCollision = ExportParams.bCollision;
			if (!PV::Export::ExportCollectionToStaticMesh(ExportMesh, Collection, Options, ModifiedPackages, ExportProgressHandler))
			{
				ExportMesh->MarkAsGarbage();
				return ExitWithResult(EExportResult::Cancelled);
			}

			PV::Utilities::ReplaceAssetInPackage(ExportMesh);

			ModifiedPackages.Add(ExportMesh->GetOutermost());
			OutCreatedAssets.Add(MeshPackageName);

			PV::Utilities::AttachProceduralVegetationLink(ExportMesh, InProceduralVegetation);
		}
		else if (ExportParams.ExportMeshType == EPVExportMeshType::SkeletalMesh)
		{
			FString SkeletonName = ExportParams.GetOutputSkeletonName();
			FString SkeletonPackageName = ExportParams.GetOutputSkeletonPackagePath();
			AssetPathResult = PV::Utilities::GetValidAssetPath(ExportParams.ReplacePolicy, USkeleton::StaticClass(), SkeletonPackageName,
				SkeletonName);
			if (AssetPathResult != PV::Utilities::EGetValidAssetPathResult::Success)
			{
				return ExitWithAssetPathResult(AssetPathResult);
			}

			const TObjectPtr<USkeletalMesh> ExportMesh = NewObject<USkeletalMesh>(
				PV::Utilities::CreateAssetPackage(MeshPackageName),
				NAME_None,
				Utilities::NewObjectFlags
			);
			const TObjectPtr<USkeleton> ExportSkeleton = NewObject<USkeleton>(
				PV::Utilities::CreateAssetPackage(SkeletonPackageName),
				NAME_None,
				Utilities::NewObjectFlags
			);

			ExportMesh->SetSkeleton(ExportSkeleton);

			FString PhysicsAssetName = ExportParams.GetOutputPhysicsAssetName();
			FString PhysicsPackageName = ExportParams.GetOutputPhysicsAssetPackagePath();
			AssetPathResult = PV::Utilities::GetValidAssetPath(
				ExportParams.ReplacePolicy,
				UPhysicsAsset::StaticClass(),
				PhysicsPackageName,
				PhysicsAssetName
			);
			if (AssetPathResult != PV::Utilities::EGetValidAssetPathResult::Success)
			{
				return ExitWithAssetPathResult(AssetPathResult);
			}

			TObjectPtr<UPhysicsAsset> PhysicsAsset = nullptr;
			if (ExportParams.IsCollisionEnable())
			{
				PhysicsAsset = NewObject<UPhysicsAsset>(PV::Utilities::CreateAssetPackage(PhysicsPackageName), NAME_None, Utilities::NewObjectFlags);
				ExportMesh->SetPhysicsAsset(PhysicsAsset);
				PhysicsAsset->SetPreviewMesh(ExportMesh, false);
			}

			FPVExportOptions Options;
			Options.bShouldExportFoliage = bShouldExportFoliage;
			Options.Nanite.bEnable = bEnableNanite;
			Options.Nanite.bBuildAssemblies = bCreateNaniteFoliage;
			Options.Nanite.ShapePreservation = ExportParams.NaniteShapePreservation;
			Options.bEnableCollision = ExportParams.IsCollisionEnable();
			Options.CollisionGeneration = ExportParams.CollisionGeneration;
			Options.WindSettings = ExportParams.WindSettings;
			Options.PhysicsAsset = PhysicsAsset;
			if (!PV::Export::ExportCollectionToSkeletalMesh(ExportMesh, Collection, Options, ModifiedPackages, ExportProgressHandler))
			{
				ExportMesh->SetSkeleton(nullptr);
				if (PhysicsAsset)
				{
					ExportMesh->SetPhysicsAsset(nullptr);
					PhysicsAsset->MarkAsGarbage();
				}

				ExportSkeleton->MarkAsGarbage();
				ExportMesh->MarkAsGarbage();

				return ExitWithResult(EExportResult::Cancelled);
			}

			if (PhysicsAsset)
			{
				PV::Utilities::ReplaceAssetInPackage(PhysicsAsset);
				PV::Utilities::AttachProceduralVegetationLink(PhysicsAsset, InProceduralVegetation);

				ModifiedPackages.Add(PhysicsAsset->GetOutermost());
				OutCreatedAssets.Add(PhysicsPackageName);
			}

			PV::Utilities::ReplaceAssetInPackage(ExportSkeleton);
			PV::Utilities::ReplaceAssetInPackage(ExportMesh);
			PV::Utilities::AttachProceduralVegetationLink(ExportMesh, InProceduralVegetation);
			PV::Utilities::AttachProceduralVegetationLink(ExportSkeleton, InProceduralVegetation);

			ModifiedPackages.Add(ExportMesh->GetOutermost());
			ModifiedPackages.Add(ExportSkeleton->GetOutermost());
			OutCreatedAssets.Add(MeshPackageName);
			OutCreatedAssets.Add(SkeletonPackageName);
		}

		for (UPackage* Package : ModifiedPackages)
		{
			Package->MarkPackageDirty();

			if (Package->HasAnyPackageFlags(PKG_NewlyCreated))
			{
				UObject* Asset = Package->FindAssetInPackage();
				if (Asset)
				{
					IAssetRegistry::Get()->AssetCreated(Asset);
				}
			}
		}

		return ExitWithResult(EExportResult::Success);
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
