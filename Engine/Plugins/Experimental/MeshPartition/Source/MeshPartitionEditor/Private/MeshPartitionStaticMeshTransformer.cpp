// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionStaticMeshTransformer.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshPartitionDependencyInterface.h"
#include "MeshPartitionEditorComponent.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionEditorUtils.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionMeshBuilder.h"
#include "MeshPartitionMeshData.h"
#include "MeshPartitionMeshSkirt.h"
#include "MeshPartitionPreviewSection.h"
#include "MeshPartitionStaticMeshDescriptor.h"

namespace UE::MeshPartition
{

namespace MeshPartitionStaticMeshTransformerLocals
{

} // namespace MeshPartitionStaticMeshTransformerLocals

bool FStaticMeshTransformer::Execute(MeshPartition::FTransformerContext& InTransformerContext) const
{
	UE::Tasks::TTask<TArray<UStaticMesh*>> CreateStaticMeshesTask = UE::Tasks::Launch(TEXT("FStaticMeshTransformer::CreateStaticMeshes"), [this,
		&InTransformerContext]() mutable
		{
			return CreateStaticMeshes(InTransformerContext);
		},
		UE::Tasks::ETaskPriority::Normal,
		UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri
	);

	TArray<UE::Tasks::FTask> BuildStaticMeshTasks;

	BuildStaticMeshTasks.SetNum(InTransformerContext.TransformerUnits.Num());

	for (int32 Index = 0; Index < InTransformerContext.TransformerUnits.Num(); ++Index)
	{
		BuildStaticMeshTasks[Index] = UE::Tasks::Launch(TEXT("FStaticMeshTransformer::BuildMesh"), [this,
			&InTransformerContext,
			&CreateStaticMeshesTask,
			Index]() mutable
			{
				BuildStaticMesh(InTransformerContext, CreateStaticMeshesTask, Index);
			}, UE::Tasks::Prerequisites(CreateStaticMeshesTask));
	}

	UE::Tasks::FTask FinalizeStaticMeshesTask = UE::Tasks::Launch(TEXT("FStaticMeshTransformer::FinalizeStaticMeshes"), [this,
		&CreateStaticMeshesTask,
		&InTransformerContext]() mutable
		{
			FinalizeStaticMeshes(InTransformerContext, CreateStaticMeshesTask);
		},
		UE::Tasks::Prerequisites(BuildStaticMeshTasks),
		UE::Tasks::ETaskPriority::Normal,
		UE::Tasks::EExtendedTaskPriority::GameThreadNormalPri
	);

	FinalizeStaticMeshesTask.Wait();

	return true;
}

void FStaticMeshTransformer::GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const
{
	InDependencies += CollisionProfile.Name;
	
	for (const MeshPartition::FLODSettings& LOD : LODs)
	{
		InDependencies += LOD.bReduceMesh;
		
		if (LOD.bReduceMesh)
		{
			InDependencies.AddUStructDependencyViaReflection(LOD.ReductionSettings);
		}
	}

	InDependencies += LODStreaming;
	InDependencies += NumStreamedLODs;
	InDependencies += bCanEverAffectNavigation;
	InDependencies += bApplyMeshSkirt;
	if (bApplyMeshSkirt)
	{
		InDependencies += MeshSkirtSettings.Width;
		InDependencies += MeshSkirtSettings.PushDown;
		InDependencies += MeshSkirtSettings.PushMethod;
		InDependencies += MeshSkirtSettings.PushDirection;
		InDependencies += MeshSkirtSettings.VertexSnapTolerance;
		InDependencies += MeshSkirtSettings.BoundaryMinPerimeter;
	}
	InDependencies += bUseNanite;
	InDependencies += NaniteFallbackMode;
	InDependencies += NaniteFallbackTarget;
	InDependencies += NaniteFallbackPercentTriangles;
	InDependencies += NaniteFallbackRelativeError;
}

TArray<UStaticMesh*> FStaticMeshTransformer::CreateStaticMeshes(MeshPartition::FTransformerContext& InTransformerContext) const
{
	check(IsInGameThread());
		   	
	TArray<UStaticMesh*> Results;
		   	
	if (InTransformerContext.bWasCancelled)
	{
		return Results;
	}
		   	
	for (const MeshPartition::FTransformerUnit& TransformerUnit : InTransformerContext.TransformerUnits)
	{
		if (!ensure(TransformerUnit.MeshData.IsValid()) || !ensure(TransformerUnit.MeshData->VertexCount() != 0) || !ensure(TransformerUnit.Section != nullptr))
		{
			// Still add nullptr to preserve 1-1 num between TransformerUnits and StaticMeshes
			Results.Add(nullptr);
			continue;
		}

		UStaticMesh* StaticMesh = MeshPartition::EditorUtils::CreateStaticMesh(TransformerUnit.Section, TEXT("MeshPartitionStaticMesh"));
		StaticMesh->SetInternalFlags(EInternalObjectFlags::Async);
		   	
		if (!bCanEverAffectNavigation)
		{
			StaticMesh->MarkAsNotHavingNavigationData();
		}

		Results.Add(StaticMesh);
	}
		   	
	return Results;
}

void FStaticMeshTransformer::BuildStaticMesh(MeshPartition::FTransformerContext& InTransformerContext, UE::Tasks::TTask<TArray<UStaticMesh*>>& InCreateStaticMeshesTask, const int32 InTransformerUnitIndex) const
{
	if ((InTransformerContext.bWasCancelled) || (InTransformerContext.TransformerUnits.Num() <= InTransformerUnitIndex))
	{
		return;
	}
			
	UStaticMesh* StaticMesh = nullptr;
	const MeshPartition::FTransformerUnit& TransformerUnit = InTransformerContext.TransformerUnits[InTransformerUnitIndex];
	
	{
		TArray<UStaticMesh*>& StaticMeshes = InCreateStaticMeshesTask.GetResult();
					
		if (InTransformerUnitIndex >= StaticMeshes.Num())
		{
			return;
		}
					
		StaticMesh = StaticMeshes[InTransformerUnitIndex];
	}

	// static mesh can be null if the built section had no data, we would not have created the static mesh for it.
	if (StaticMesh == nullptr)
	{
		return;
	}

	if (!ensure(TransformerUnit.MeshData != nullptr))
	{
		UE_LOGF(LogMegaMeshEditor, Error, "Cannot build static mesh for nullptr MeshData.");
		return;
	}
			
	if (!ensure(IsValid(StaticMesh)))
	{
		UE_LOGF(LogMegaMeshEditor, Error, "Cannot get StaticMesh.");
		return;
	}

	const FMeshData* MeshDataToConvert = TransformerUnit.MeshData.Get();

	// if a destructive mutation to the transformer mesh data must be performed,
	// we must create a local stack-copy of the mesh for that operation.
	FMeshData ModifiedMeshData;
	const bool bMustModifyTransformerMesh = TransformerUnit.bShouldRecomputeNormals || bApplyMeshSkirt;
	if (bMustModifyTransformerMesh)
	{
		ModifiedMeshData.Copy(*TransformerUnit.MeshData);
		
		if (TransformerUnit.bShouldRecomputeNormals)
		{
			ModifiedMeshData.RecomputeNormals();
		}

		if (bApplyMeshSkirt)
		{
			MeshPartition::AddMeshSkirt(ModifiedMeshData, MeshSkirtSettings);
		}
		
		MeshDataToConvert = &ModifiedMeshData;
	}

	if (LODs.Num() == 0)
	{
		StaticMesh->SetNumSourceModels(1);
		StaticMesh->CreateMeshDescription(0);
		FStaticMeshSourceModel& SourceModel = StaticMesh->GetSourceModel(0);

		MeshPartition::EditorUtils::BuildSourceModel(SourceModel, *MeshDataToConvert, /*bRecomputeNormals =*/ false, TransformerUnit.bShouldRecomputeTangents);
		return;
	}

	int32 LODCount = (LODs.Num() > 0) ? LODs.Num() : 1;
	check(LODCount > 0);
	
	StaticMesh->SetNumSourceModels(LODCount);

	for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
	{
		StaticMesh->CreateMeshDescription(LODIndex);
	}

	// Any full resolution LOD _should_ be the first LOD index, but, just in case we can search for it.
	int32 BaseLODIndex = -1;
	for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
	{
		if (!LODs[LODIndex].bReduceMesh)
		{
			BaseLODIndex = LODIndex;
		}
	}
	
	// Pick which LOD will store our Mesh description (the other LODs will just refer to it)
	// if there is a full resolution base LOD then we use that, otherwise just pick the first one
	int32 MeshDescriptionLODIndex = BaseLODIndex < 0 ? 0 : BaseLODIndex;
	check(MeshDescriptionLODIndex >= 0);

	// build the full resolution mesh description, into MeshDescriptionLODIndex LOD
	FMeshDescription* FullResMeshDescription = nullptr;
	FStaticMeshSourceModel& FullResMeshDescriptionSourceModel = StaticMesh->GetSourceModel(MeshDescriptionLODIndex);
	FullResMeshDescription = FullResMeshDescriptionSourceModel.GetCachedMeshDescription();

	if ((FullResMeshDescription != nullptr))
	{
		MeshDataToConvert->ConvertToMeshDescription(*FullResMeshDescription);
	}

	check(FullResMeshDescription != nullptr);

	// fill out all of the LOD source models with mesh descriptions and LOD reduction settings
	for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
	{
		const MeshPartition::FLODSettings& LODSettings = LODs[LODIndex];
		FStaticMeshSourceModel& LODSourceModel = StaticMesh->GetSourceModel(LODIndex);

		FMeshBuildSettings& BuildSettings = LODSourceModel.BuildSettings;
		BuildSettings.bRecomputeNormals = false;
		BuildSettings.bRecomputeTangents = true;
		BuildSettings.bGenerateLightmapUVs = false;
		BuildSettings.DistanceFieldResolutionScale = 0.0f;
		BuildSettings.MaxLumenMeshCards = 4;

		if (LODIndex == MeshDescriptionLODIndex)
		{
			// this LOD has already been populated in the initial ConvertToMeshDescription
			FMeshDescription* LODMeshDescription = LODSourceModel.GetCachedMeshDescription();
			check(LODMeshDescription == FullResMeshDescription);
		}

		// if we're reducing the mesh, set up the settings
		if (LODSettings.bReduceMesh)
		{
			LODSourceModel.ReductionSettings = LODSettings.ReductionSettings;
		}
		
		// set up the reference to the full rez mesh description
		LODSourceModel.ReductionSettings.BaseLODModel = MeshDescriptionLODIndex;
	}

	// Apply the LOD streaming settings to the static mesh
	StaticMesh->SetLODStreaming(LODStreaming);
	StaticMesh->GetNumStreamedLODs() = NumStreamedLODs;

	// Force the mesh description to precalculate indexing data structures in this async task
	// so that when this function is eventually called on the GT it will not require any significant computation.
	FullResMeshDescription->BuildIndexers();

	// Use the hash as the guid to ensure that given the same input mesh data, we always hit the cache for the static mesh/nanite build.
	FullResMeshDescriptionSourceModel.CommitMeshDescription(/* bUseHashAsGuid */ true);
}

void FStaticMeshTransformer::FinalizeStaticMeshes(MeshPartition::FTransformerContext& InTransformerContext, UE::Tasks::TTask<TArray<UStaticMesh*>>& InCreateStaticMeshesTask) const
{
	check(IsInGameThread());
		   
	TArray<UStaticMesh*>& StaticMeshes = InCreateStaticMeshesTask.GetResult();

	for (int32 Index = 0; Index < InTransformerContext.TransformerUnits.Num(); ++Index)
	{
		const MeshPartition::FTransformerUnit& TransformerUnit = InTransformerContext.TransformerUnits[Index];

		if (!ensure(TransformerUnit.Section != nullptr) || !ensure(Index < StaticMeshes.Num()))
		{
			continue;
		}

		UStaticMesh* StaticMesh = StaticMeshes[Index];

		if (StaticMesh != nullptr)
		{
			StaticMesh->ClearInternalFlags(EInternalObjectFlags::Async);
			ForEachObjectWithOuter(StaticMesh, [](UObject* Object)
			{
			   Object->ClearInternalFlags(EInternalObjectFlags::Async);
			});
		}
				
		FMeshDescription* MeshDescription = (StaticMesh != nullptr) ? StaticMesh->GetMeshDescription(0) : nullptr;
				
		if (!InTransformerContext.bWasCancelled && (MeshDescription != nullptr) && (MeshDescription->Vertices().Num() != 0))
		{
			MeshPartition::EditorUtils::FFinalizeStaticMeshParams Params;

			Params.StaticMesh = StaticMesh;
			Params.CollisionProfile = CollisionProfile;
			Params.NumLODs = LODs.Num();
			Params.bCanEverAffectNavigation = bCanEverAffectNavigation;
			Params.bSetupSections = true;
			Params.bUseNanite = bUseNanite;
			Params.NaniteFallbackMode = NaniteFallbackMode;
			Params.NaniteFallbackTarget = NaniteFallbackTarget;
			Params.NaniteFallbackPercentTriangles = NaniteFallbackPercentTriangles;
			Params.NaniteFallbackRelativeError = NaniteFallbackRelativeError;
			
			FStaticMeshDescriptor Descriptor;
			Descriptor.CollisionProfileName = CollisionProfile.Name;
			Descriptor.bCanEverAffectNavigation = bCanEverAffectNavigation;
			Descriptor.UVRegion = TransformerUnit.MeshData->GetUVRegion();

			if (MeshPartition::APreviewSection* PreviewSection = Cast<MeshPartition::APreviewSection>(TransformerUnit.Section))
			{
				Params.Material = PreviewSection->GetMaterialInstance();
				MeshPartition::EditorUtils::FinalizeStaticMesh(Params);

				PreviewSection->AddMesh(StaticMesh, Descriptor);
			}
			else if (MeshPartition::ACompiledSection* CompiledSection = Cast<MeshPartition::ACompiledSection>(TransformerUnit.Section))
			{
				Params.Material = CompiledSection->GetMaterialInstance();
				MeshPartition::EditorUtils::FinalizeStaticMesh(Params);

				CompiledSection->AddStaticMesh(StaticMesh, Descriptor);
			}
		}
	}
}

} // namespace UE::MeshPartition
