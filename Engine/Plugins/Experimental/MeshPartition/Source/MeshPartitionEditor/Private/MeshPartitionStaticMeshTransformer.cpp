// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionStaticMeshTransformer.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshPartitionDependencyInterface.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionEditorUtils.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionMeshData.h"
#include "MeshPartitionMeshSkirt.h"
#include "MeshPartitionPreviewSection.h"
#include "MeshPartitionStaticMeshDescriptor.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMesh/MeshTangents.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "MeshSimplification.h"
#include "MeshSimplificationQuadrics.h"
#include "MeshConstraintsUtil.h"
#include "ProjectionTargets.h"
#include "DynamicMeshToMeshDescription.h"

namespace UE::MeshPartition
{

namespace MeshPartitionStaticMeshTransformerLocals
{

using FAttributeAwareSimplification = Geometry::TMeshSimplification<Geometry::FAttrBasedQuadricErrorV2d>;

// struct to organize additional QEM simplifier configuration that is not currently exposed to the user
struct FQEMSimplifyMeshOptions
{
	const bool bAllowSeamCollapse = true;
	const bool bAllowSeamSmoothing = true;
	const bool bAllowSeamSplits = true;
	const bool bPreserveVertexPositions = false;
	const bool bRetainQuadricMemory = false;
	const bool bAutoCompact = true;
	const bool bUseTriangleQuadric = false;
};

void SimplifyDynamicMesh(UE::Geometry::FDynamicMesh3& EditMesh, const bool bShouldRecomputeNormals, const bool bShouldRecomputeTangents, const FMeshPartitionTransformerSimplificationSettings& SimplifySettings)
{
	using namespace UE::Geometry;

	if (SimplifySettings.EdgeLength <= 0.f && SimplifySettings.ErrorTolerance <= 0.f)
	{
		// no simplification requested
		UE_LOGF(LogMegaMeshEditor, Warning, "Static mesh transformer: not applying mesh reduction. Either edge-length or error-tolerance must be positive." );
		return;
	}

	FQEMSimplifyMeshOptions QEMOptions;

	// undo splitting done by uv layout
	FMergeCoincidentMeshEdges Welder(&EditMesh);
	Welder.Apply();

	// Refresh the per-corner normal overlay when the caller asked for fresh normals - this is what
	// the FAttrBasedQuadricErrorV2d quadric reads, and what flows out to the MeshDescription.
	// No-op when the mesh has no normal overlay.
	if (bShouldRecomputeNormals)
	{
		FMeshNormals::QuickRecomputeOverlayNormals(EditMesh);
	}

	if (bShouldRecomputeTangents)
	{
		FMeshTangentsf::ComputeDefaultOverlayTangents(EditMesh);
	}
	
	using SimplificationType = FAttributeAwareSimplification;

	// Standard simplifier setup
	FAttributeAwareSimplification Simplifier(&EditMesh);

	// PlaneQuadric corresponds to what classic QEM does
	Simplifier.QuadricOptions.QuadricVariant = 
		QEMOptions.bUseTriangleQuadric ? 
		Geometry::FAttrBasedQuadricErrorV2d::EQuadricVariant::TriangleQuadric :
		Geometry::FAttrBasedQuadricErrorV2d::EQuadricVariant::PlaneQuadric;
	
	// this defaults to 0, this enables weight layers
	Simplifier.QuadricOptions.WeightLayerWeight = 0.2;

	// setting this to X will make the simplifier aware that the scale of the object is X times larger
	// than that for which the attribute weights were chosen.
	//
	Simplifier.QuadricOptions.ScaleCorrection = SimplifySettings.ScaleCorrection;
	
	if (QEMOptions.bUseTriangleQuadric)
	{
		// on triangle quadrics, the sigma has a different meaning and scaling (vertex variance).
		Simplifier.RegularizeWeight = SimplifySettings.MeshRegularization;
	}
	else
	{
		Simplifier.QuadricOptions.SigmaN = SimplifySettings.MeshRegularization;
	}

	// projection mesh only used to calculate distances for termination 
	Simplifier.ProjectionMode = FAttributeAwareSimplification::ETargetProjectionMode::NoProjection;

	const bool bUsingGeometricTolerance = SimplifySettings.ErrorTolerance > 0.f;

	TUniquePtr<FDynamicMesh3> ProjectionMesh;
	TUniquePtr<FDynamicMeshAABBTree3> Spatial;
	FMeshProjectionTarget ProjectionTarget;
	if (bUsingGeometricTolerance)
	{
		ProjectionMesh = MakeUnique<FDynamicMesh3>(EditMesh);
		Spatial = MakeUnique<FDynamicMeshAABBTree3>(ProjectionMesh.Get(), true);
		ProjectionTarget.Mesh = ProjectionMesh.Get();
		ProjectionTarget.Spatial = Spatial.Get();
		Simplifier.SetProjectionTarget(&ProjectionTarget);
	}
	
	Simplifier.DEBUG_CHECK_LEVEL = 0;
	Simplifier.bRetainQuadricMemory = QEMOptions.bRetainQuadricMemory;
	Simplifier.bAllowSeamCollapse = QEMOptions.bAllowSeamCollapse;
	
	if (QEMOptions.bAllowSeamCollapse)
	{
		Simplifier.SetEdgeFlipTolerance(1.e-5);
		if (EditMesh.HasAttributes())
		{
			EditMesh.Attributes()->SplitAllBowties();	// eliminate any bowties that might have formed on attribute seams.
		}
	}

	EEdgeRefineFlags MeshBoundaryConstraints   = (EEdgeRefineFlags)((int)EEdgeRefineFlags::CollapseOnly | (int)EEdgeRefineFlags::NoTopologyMerge);
	EEdgeRefineFlags GroupBorderConstraints    = EEdgeRefineFlags::NoConstraint;
	EEdgeRefineFlags MaterialBorderConstraints = (EEdgeRefineFlags)((int)EEdgeRefineFlags::CollapseOnly | (int)EEdgeRefineFlags::NoTopologyMerge);

	FMeshConstraints Constraints;
	FMeshConstraintsUtil::ConstrainAllBoundariesAndSeams(Constraints, EditMesh,
		MeshBoundaryConstraints, GroupBorderConstraints, MaterialBorderConstraints,
		QEMOptions.bAllowSeamSplits, QEMOptions.bAllowSeamSmoothing, QEMOptions.bAllowSeamCollapse);

	constexpr double MeshBoundaryCornerAngleThresholdDegrees = 45.;
	FMeshConstraintsUtil::SetBoundaryConstraintsWithProjection(Constraints, FMeshConstraintsUtil::EBoundaryType::Mesh, EditMesh, MeshBoundaryCornerAngleThresholdDegrees);
	Simplifier.SetExternalConstraints(MoveTemp(Constraints));

	if (QEMOptions.bPreserveVertexPositions)
	{
		Simplifier.CollapseMode = SimplificationType::ESimplificationCollapseModes::MinimalExistingVertexError;
	}

	const float MinTrianglesFraction = FMath::Clamp(SimplifySettings.MinTrianglesFraction, 0.f, 1.f);
	float MaxTrianglesFraction = FMath::Clamp(SimplifySettings.MaxTrianglesFraction, 0.f, 1.f);
	if (MaxTrianglesFraction < MinTrianglesFraction)
	{
		UE_LOGF(LogMegaMeshEditor, Warning, "Simplification MaxTrianglesFraction (%.3f) is less than MinTrianglesFraction (%.3f); using MinTrianglesFraction as the upper bound.", MaxTrianglesFraction, MinTrianglesFraction);
		MaxTrianglesFraction = MinTrianglesFraction;
	}

	if (bUsingGeometricTolerance)
	{
		Simplifier.GeometricErrorConstraint = SimplificationType::EGeometricErrorCriteria::PredictedPointToProjectionTarget;
		Simplifier.GeometricErrorTolerance = SimplifySettings.ErrorTolerance;

		// MaxTrianglesFraction enforces an upper bound on the result triangle count regardless of
		// error tolerance: while the mesh is still above this count, collapses are allowed even
		// when they would normally exceed the tolerance.
		if (MaxTrianglesFraction < 1.f)
		{
			Simplifier.MaxResultTriangleCount = FMath::CeilToInt(EditMesh.TriangleCount() * MaxTrianglesFraction);
		}
	}

	if (SimplifySettings.EdgeLength > 0)
	{
		Simplifier.SimplifyToEdgeLength(SimplifySettings.EdgeLength);
	}
	else
	{
		const int TargetTri = EditMesh.TriangleCount() * MinTrianglesFraction;
		Simplifier.SimplifyToTriangleCount(TargetTri);
	}
}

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
			InDependencies.AddUStructDependencyViaReflection(LOD.SimplifierSettings);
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

		// normals already computed before applying the skirt
		MeshPartition::EditorUtils::BuildSourceModel(SourceModel, *MeshDataToConvert, false, TransformerUnit.bShouldRecomputeTangents);
		return;
	}

	const int32 LODCount = LODs.Num();
	check(LODCount > 0);

	StaticMesh->SetNumSourceModels(LODCount);

	// Fill out all of the LOD source models with mesh descriptions and disable engine-side reduction
	// (each LOD already has a fully-baked MeshDescription, either copied from MeshData or simplified).
	for (int32 LODIndex = 0; LODIndex < LODCount; ++LODIndex)
	{
		const MeshPartition::FLODSettings& LODSettings = LODs[LODIndex];
		FStaticMeshSourceModel& LODSourceModel = StaticMesh->GetSourceModel(LODIndex);
		LODSourceModel.ReductionSettings = {};

		// bReduceMesh requested + non-empty input is the condition that actually drives the simplifier.
		// Tie BuildSettings to the same predicate so an empty-input reduce request doesn't desync
		// the build flags from the geometry path taken below.
		const bool bWillSimplify = LODSettings.bReduceMesh && MeshDataToConvert->TriangleCount() > 0;

		FMeshBuildSettings& BuildSettings = LODSourceModel.BuildSettings;
		// We provide pre-simplified geometry for reduced LODs, so trust the simplifier's
		// normals/tangents instead of asking the build pipeline to recompute them.

		BuildSettings.bRecomputeNormals  = false; // already applied before the skirt
		BuildSettings.bRecomputeTangents = !bWillSimplify && TransformerUnit.bShouldRecomputeTangents;
		BuildSettings.bGenerateLightmapUVs = false;
		BuildSettings.DistanceFieldResolutionScale = 0.0f;
		BuildSettings.MaxLumenMeshCards = 4;

		// Allocate a fresh empty MeshDescription on the source model - the static mesh has no
		// pre-existing cache or bulk data on creation, so GetOrCacheMeshDescription() would return null.
		FMeshDescription* LODMeshDescription = LODSourceModel.CreateMeshDescription();

		if (!ensure(LODMeshDescription != nullptr))
		{
			continue;
		}

		if (bWillSimplify)
		{
			FDynamicMesh3 DynamicMesh;
			MeshDataToConvert->ConvertToDynamicMesh(DynamicMesh);

			// Normals were already recomputed before the skirt was added (see ModifiedMeshData above),
			// so don't let the simplifier overwrite them post-weld.
			MeshPartitionStaticMeshTransformerLocals::SimplifyDynamicMesh(DynamicMesh, /*bShouldRecomputeNormals*/ false, TransformerUnit.bShouldRecomputeTangents, LODSettings.SimplifierSettings);

			FDynamicMeshToMeshDescription Converter;
			Converter.Convert(&DynamicMesh, *LODMeshDescription, true);
		}
		else
		{
			MeshDataToConvert->ConvertToMeshDescription(*LODMeshDescription);
		}

		// Force the mesh description to precalculate indexing data structures in this async task
		// so that when this function is eventually called on the GT it will not require any significant computation.
		LODMeshDescription->BuildIndexers();

		// Use the hash as the guid to ensure that given the same input mesh data, we always hit the cache for the static mesh/nanite build.
		LODSourceModel.CommitMeshDescription(/* bUseHashAsGuid */ true);
	}

	StaticMesh->SetLODStreaming(LODStreaming);
	StaticMesh->GetNumStreamedLODs() = NumStreamedLODs;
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
