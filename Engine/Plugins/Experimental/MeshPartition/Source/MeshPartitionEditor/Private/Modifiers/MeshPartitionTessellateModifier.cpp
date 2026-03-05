// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modifiers/MeshPartitionTessellateModifier.h"

#include "MeshPartitionModule.h" // FCustomVersion
#include "Operations/SelectiveTessellate.h"
#include "PrimitiveDrawingUtils.h"
#include "Selections/GeometrySelectionUtil.h"

namespace UE::MeshPartition
{
namespace MegaMeshTessellateModifierLocals
{
	class FTessellateBackgroundOp : public MeshPartition::IModifierBackgroundOp
	{
	public:
		FTessellateBackgroundOp(const FName& InOperationName) : MeshPartition::IModifierBackgroundOp(InOperationName) {}

		FBox LocalBounds;
		FBox GlobalBounds;

		bool bUseTargetEdgeLength;
		int32 TessellationLevel;
		float TargetEdgeLength;
		int32 MaxTessellationLevel;

		MeshPartition::ETessellateModifierMethod TessellationMethod;
		FTransform ModifierTransform;

		// Generate a new random guid before submitting any code changes to the op
		static FGuid GetCodeVersionKey()
		{
			static FGuid VersionKey(TEXT("1812dec5-557f-40df-bce7-4c8596e75b9e"));
			return VersionKey;
		}

	private:

		virtual void GetInstancesInBounds(const FBox& InBounds, TArray<FInstanceInfo>& OutInstanceInfos) const override;
		virtual void ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform, const FInstanceInfo& InInstanceDesc) const override;

		// Set to true whenever iterating on code changes to prevent any builds including this modifier being picked up by ddc
		// and poisoning the cache/generating lots of unused intermediate data.
		virtual bool DisableDDCWrite() const override 
		{ 
			return false; 
		}
	};

}

UTessellateModifier::UTessellateModifier()
{
}

void UTessellateModifier::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	const FName ParentPreviousDefaultType = TEXT("Misc");
	if (Ar.IsLoading()
		&& GetLinkerCustomVersion(UE::MeshPartition::FCustomVersion::GUID) < UE::MeshPartition::FCustomVersion::DefaultPriorityLayerSetToNone
		&& GetType() == ParentPreviousDefaultType) // Super::Serialize would set default to this
	{
		const FName PreviousModifierDefaultType = TEXT("Tessellate");
		SetType(PreviousModifierDefaultType);
	}
}

FBox UTessellateModifier::ComputeLocalBounds() const
{
	return FBox(-0.5* Extents, 0.5*Extents);
}

TArray<FBox> UTessellateModifier::ComputeBounds() const
{	
	return { ComputeLocalBounds().TransformBy(GetComponentToWorld()) };
}

void MegaMeshTessellateModifierLocals::FTessellateBackgroundOp::GetInstancesInBounds(const FBox& InBounds, TArray<FInstanceInfo>& OutInstanceInfos) const
{
	AddDefaultInstanceIfIntersects(GlobalBounds, InBounds, OutInstanceInfos);

	if (!OutInstanceInfos.IsEmpty())
	{
		OutInstanceInfos[0].ReadViewComponents = EMeshViewComponents::DynamicSubmesh;
		OutInstanceInfos[0].WriteViewComponents = EMeshViewComponents::DynamicSubmesh;
	}
}

TSharedPtr<const MeshPartition::IModifierBackgroundOp> UTessellateModifier::CreateBackgroundOp(const MeshPartition::EBuildType InBuildType) const
{
	using namespace MegaMeshTessellateModifierLocals;
	TSharedPtr<FTessellateBackgroundOp> Op = MakeShared<FTessellateBackgroundOp>(GetFName());
	Op->GlobalBounds = ComputeCombinedBounds();
	Op->LocalBounds = ComputeLocalBounds();
	
	Op->bUseTargetEdgeLength = bUseTargetEdgeLength;
	Op->TessellationLevel = Level;
	Op->TargetEdgeLength = TargetEdgeLength;
	Op->MaxTessellationLevel = MaxLevel;

	Op->TessellationMethod = TessellationMethod;
	Op->ModifierTransform = GetComponentToWorld();
	return Op;
}

FGuid UTessellateModifier::GetCodeVersionKey() const
{
	return MegaMeshTessellateModifierLocals::FTessellateBackgroundOp::GetCodeVersionKey();
}

void MegaMeshTessellateModifierLocals::FTessellateBackgroundOp::ApplyModifications(MeshPartition::FMeshView& InMeshView, const FTransform3d& InTransform, const FInstanceInfo& InInstanceDesc) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::UTessellateModifier::ApplyModifications);

	using namespace Geometry;

	FDynamicMesh3& SubMesh = InMeshView.GetSubmeshMutable();

	TSet<int32> InsideTriangles;
	for (int32 VertexID = 0; VertexID < SubMesh.VertexCount(); ++VertexID)
	{
		const FVector3d MeshVertexPosition = SubMesh.GetVertex(VertexID);
		const FVector3d ModifierSpaceVertexPosition = ModifierTransform.InverseTransformPosition(MeshVertexPosition);

		if (LocalBounds.IsInside(ModifierSpaceVertexPosition))
		{
			for (const int32 TriIndex : SubMesh.VtxTrianglesItr(VertexID))
			{
				InsideTriangles.Add(TriIndex);
			}
		}
	}

	FDynamicMesh3 InputMesh;
	InputMesh.Copy(SubMesh);

	double ActualTargetEdgeLength = TargetEdgeLength;
	if (!ensure(TargetEdgeLength > 0.0))		// should be enforced by UPROPERTY meta ClampMin
	{
		ActualTargetEdgeLength = UE_KINDA_SMALL_NUMBER;
	}

	TFunction<int32(int32)> TessellationForTriangleFunc;
	if (bUseTargetEdgeLength)
	{
		TessellationForTriangleFunc = [&InputMesh, ActualTargetEdgeLength, this](int32 TriangleIndex) -> int32
		{
			auto TessellationForEdgeFunc = [&InputMesh, ActualTargetEdgeLength, this](int32 EdgeIndex) -> int32
			{
				if (InputMesh.IsEdge(EdgeIndex))
				{
					FVector3d EdgeEndA, EdgeEndB;
					InputMesh.GetEdgeV(EdgeIndex, EdgeEndA, EdgeEndB);
					const double CurrEdgeLength = FVector3d::Dist(EdgeEndA, EdgeEndB);
					const int32 EdgeLevel = FMath::Clamp(FMath::RoundToInt32(CurrEdgeLength / ActualTargetEdgeLength) - 1, 0, MaxTessellationLevel);
					return EdgeLevel;
				}
				return 0;
			};

			if (InputMesh.IsTriangle(TriangleIndex))
			{
				const FIndex3i Edges = InputMesh.GetTriEdges(TriangleIndex);
				return FMath::Max3(TessellationForEdgeFunc(Edges[0]), TessellationForEdgeFunc(Edges[1]), TessellationForEdgeFunc(Edges[2]));
			}
			return 0;
		};
	}
	else
	{
		TessellationForTriangleFunc = [this](int32)
		{
			return TessellationLevel;
		};
	}


	switch (TessellationMethod)
	{
	case MeshPartition::ETessellateModifierMethod::UniformRings:
	{
		TArray<int> TriTessLevels;
		TriTessLevels.Init(0, InputMesh.MaxTriangleID());
		for (const int32 InsideTriangleIndex : InsideTriangles)
		{
			TriTessLevels[InsideTriangleIndex] = TessellationForTriangleFunc(InsideTriangleIndex);
		}

		TArray<int> EdgeTessLevels;
		EdgeTessLevels.Init(0, InputMesh.MaxEdgeID());
		for (int32 TriID : InputMesh.TriangleIndicesItr())
		{
			const FIndex3i Edges = InputMesh.GetTriEdges(TriID);
			EdgeTessLevels[Edges[0]] = FMath::Min(EdgeTessLevels[Edges[0]], TriTessLevels[TriID]);
			EdgeTessLevels[Edges[1]] = FMath::Min(EdgeTessLevels[Edges[1]], TriTessLevels[TriID]);
			EdgeTessLevels[Edges[2]] = FMath::Min(EdgeTessLevels[Edges[2]], TriTessLevels[TriID]);
		}
		FSelectiveTessellate Tessellate(&InputMesh, &SubMesh);
		TUniquePtr<FTessellationPattern> Pattern = FSelectiveTessellate::CreateConcentricRingsTessellationPattern(&InputMesh, EdgeTessLevels, TriTessLevels);
		Tessellate.Pattern = Pattern.Get();
		Tessellate.Compute();
	}
	break;
	case MeshPartition::ETessellateModifierMethod::AdaptiveRings:
	{
		TArray<int> TriTessLevels;
		TaperPerTriangleValues(InputMesh, InsideTriangles, TessellationForTriangleFunc, TriTessLevels);

		TArray<int> EdgeTessLevels;
		EdgeTessLevels.Init(0, InputMesh.MaxEdgeID());
		for (int32 TriID : InputMesh.TriangleIndicesItr())
		{
			const FIndex3i Edges = InputMesh.GetTriEdges(TriID);
			EdgeTessLevels[Edges[0]] = FMath::Min(EdgeTessLevels[Edges[0]], TriTessLevels[TriID]);
			EdgeTessLevels[Edges[1]] = FMath::Min(EdgeTessLevels[Edges[1]], TriTessLevels[TriID]);
			EdgeTessLevels[Edges[2]] = FMath::Min(EdgeTessLevels[Edges[2]], TriTessLevels[TriID]);
		}

		FSelectiveTessellate Tessellate(&InputMesh, &SubMesh);
		TUniquePtr<FTessellationPattern> Pattern = FSelectiveTessellate::CreateConcentricRingsTessellationPattern(&InputMesh, EdgeTessLevels, TriTessLevels);
		Tessellate.Pattern = Pattern.Get();
		Tessellate.Compute();
	}
	break;
	case MeshPartition::ETessellateModifierMethod::AdaptiveRegular:
	{
		TArray<int> TriTessLevels;
		TaperPerTriangleValues(SubMesh, InsideTriangles, TessellationForTriangleFunc, TriTessLevels);

		FSelectiveTessellate Tessellate(&InputMesh, &SubMesh);
		TUniquePtr<FTessellationPattern> Pattern = FSelectiveTessellate::CreateRedGreenTessellationPattern(&InputMesh, TriTessLevels);
		Tessellate.Pattern = Pattern.Get();
		Tessellate.Compute();
	}
	break;
	};
}

void UTessellateModifier::GatherDependencies(MeshPartition::IDependencyInterface& Dependencies) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UTessellateModifier::GatherDependencies);

	Super::GatherDependencies(Dependencies);

	Dependencies += ComputeCombinedBounds();
	Dependencies += Extents;
	Dependencies += TessellationMethod;
	Dependencies += bUseTargetEdgeLength;
	Dependencies += Level;
	Dependencies += TargetEdgeLength;
	Dependencies += MaxLevel;
}

void UTessellateModifier::DrawVisualization(const FSceneView* View, FPrimitiveDrawInterface* PDI) const
{
	if (bDrawLocalBounds)
	{
		const FMatrix Matrix = GetComponentToWorld().ToMatrixWithScale();
		DrawWireBox(PDI, Matrix, ComputeLocalBounds(), FLinearColor::Yellow, SDPG_World, 1.0, 0, true);
	}
}
}