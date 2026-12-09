// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Conformers/SnapConformer.h"

// Core
#include "ProfilingDebugging/CpuProfilerTrace.h"

// Engine
#include "Engine/SkeletalMesh.h"
#include "PrimitiveDrawInterface.h"
#include "PrimitiveDrawingUtils.h"

// GeometryCore
#include "Spatial/PointHashGrid3.h"

// CharacterMeshConformer
#include "CharacterMeshConformerLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SnapConformer)

namespace
{
	TAutoConsoleVariable<bool> CVarSnapConformerDebugDraw(
		TEXT("MeshConformer.SnapConformer.DebugDraw"),
		false,
		TEXT("Enable debug drawing for USnapConformer. In place: reference vertices (green) and bind-time vertices, snapped (red) or not (blue). ")
		TEXT("Offset along X: target vertices (white) and conformed vertices, snapped (magenta) or not (yellow), with a silver line from each bind-time position."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarSnapConformerDebugDrawGrid(
		TEXT("MeshConformer.SnapConformer.DebugDraw.Grid"),
		false,
		TEXT("Draw the spatial hash grid used during USnapConformer::Bind."),
		ECVF_Default);

	bool IsAnyDebugViewEnabled()
	{
		return CVarSnapConformerDebugDraw.GetValueOnGameThread() || CVarSnapConformerDebugDrawGrid.GetValueOnGameThread();
	}

	float ComputeGridCellSize(const FBoxSphereBounds& InMeshBounds, int32 InSpatialHashDivisions)
	{
		const float SpatialHashDivisionsSafe = static_cast<float>(FMath::Max(InSpatialHashDivisions, 1));
		return FMath::Max(static_cast<float>(InMeshBounds.BoxExtent.GetMax() * 2.0) / SpatialHashDivisionsSafe, UE_KINDA_SMALL_NUMBER);
	}
}

void FSnapConformerDebugData::ResetUpdateData()
{
	TargetVertices.Empty();
	ConformedVertices.Empty();
}

void USnapConformer::BeginDestroy()
{
	if (DebugDrawCVarChangedHandle.IsValid())
	{
		CVarSnapConformerDebugDraw.AsVariable()->OnChangedDelegate().Remove(DebugDrawCVarChangedHandle);
		DebugDrawCVarChangedHandle.Reset();
	}

	if (DebugDrawGridCVarChangedHandle.IsValid())
	{
		CVarSnapConformerDebugDrawGrid.AsVariable()->OnChangedDelegate().Remove(DebugDrawGridCVarChangedHandle);
		DebugDrawGridCVarChangedHandle.Reset();
	}

	Super::BeginDestroy();
}

bool USnapConformer::Bind(USkeletalMesh* InConformerMesh, USkeletalMesh* InReferenceMesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(USnapConformer::Bind);

	if (!IsValid(InConformerMesh))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "USnapConformer::Bind called with invalid conformer mesh");
		return false;
	}

	if (!IsValid(InReferenceMesh))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "USnapConformer::Bind called with invalid reference mesh");
		return false;
	}

	ConformerMesh = InConformerMesh;

	if (!DebugDrawCVarChangedHandle.IsValid())
	{
		DebugDrawCVarChangedHandle = CVarSnapConformerDebugDraw.AsVariable()->OnChangedDelegate().AddUObject(this, &USnapConformer::OnDebugDrawCVarChanged);
	}

	if (!DebugDrawGridCVarChangedHandle.IsValid())
	{
		DebugDrawGridCVarChangedHandle = CVarSnapConformerDebugDrawGrid.AsVariable()->OnChangedDelegate().AddUObject(this, &USnapConformer::OnDebugDrawCVarChanged);
	}

	VertexMapping.Empty();
	OriginalVertices.Reset();
	DebugData.Reset();
	ReferenceMesh = InReferenceMesh;
	LastTargetMesh.Reset();

	// Read vertices from mesh description for stable ordering
	TArray<FVector3f> ReferenceMeshVertices;
	if (!GetMeshDescriptionVertices(InReferenceMesh, ReferenceMeshVertices))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "USnapConformer::Bind failed to read reference mesh vertices from %ls", *InReferenceMesh->GetName());
		return false;
	}

	if (!GetMeshDescriptionVertices(InConformerMesh, OriginalVertices))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "USnapConformer::Bind failed to read conformer mesh vertices from %ls", *InConformerMesh->GetName());
		return false;
	}

	// Build a spatial hash of the reference mesh vertices for fast coincident lookup
	const FBoxSphereBounds& MeshBounds = InReferenceMesh->GetBounds();
	const float CellSize = ComputeGridCellSize(MeshBounds, SpatialHashDivisions);
	UE::Geometry::TPointHashGrid3<int32, float> SpatialHash(CellSize, INDEX_NONE);
	SpatialHash.Reserve(ReferenceMeshVertices.Num());

	for (int32 ReferenceIndex = 0; ReferenceIndex < ReferenceMeshVertices.Num(); ++ReferenceIndex)
	{
		SpatialHash.InsertPointUnsafe(ReferenceIndex, ReferenceMeshVertices[ReferenceIndex]);
	}

	// Find coincident vertices between the conformer mesh and the reference mesh (in mesh description space)
	for (int32 ConformerIndex = 0; ConformerIndex < OriginalVertices.Num(); ++ConformerIndex)
	{
		const FVector3f& ConformerPosition = OriginalVertices[ConformerIndex];

		const TPair<int32, float> Result = SpatialHash.FindNearestInRadius(
			ConformerPosition,
			UE_KINDA_SMALL_NUMBER,
			[&ReferenceMeshVertices, &ConformerPosition](int32 ReferenceIndex)
			{
				return FVector3f::DistSquared(ConformerPosition, ReferenceMeshVertices[ReferenceIndex]);
			});

		if (Result.Key != INDEX_NONE)
		{
			VertexMapping.Add(ConformerIndex, Result.Key);
		}
	}

	// Precompute the nearest mapped vertex for each unmapped vertex
	NearestMappedNeighbour.Empty();
	NearestMappedNeighbour.Reserve(OriginalVertices.Num() - VertexMapping.Num());

	for (int32 Index = 0; Index < OriginalVertices.Num(); ++Index)
	{
		if (VertexMapping.Contains(Index))
		{
			continue;
		}

		const FVector3f& UnmappedPosition = OriginalVertices[Index];
		float MinDistSqr = TNumericLimits<float>::Max();
		int32 NearestMappedIndex = INDEX_NONE;

		for (const TPair<int32, int32>& MappedPair : VertexMapping)
		{
			const float DistSqr = FVector3f::DistSquared(UnmappedPosition, OriginalVertices[MappedPair.Key]);
			if (DistSqr < MinDistSqr)
			{
				MinDistSqr = DistSqr;
				NearestMappedIndex = MappedPair.Key;
			}
		}

		if (NearestMappedIndex != INDEX_NONE)
		{
			NearestMappedNeighbour.Add(Index, NearestMappedIndex);
		}
	}

	if (IsAnyDebugViewEnabled())
	{
		DebugData = MakeUnique<FSnapConformerDebugData>();
		DebugData->ReferenceVertices = MoveTemp(ReferenceMeshVertices);
		DebugData->GridBounds = MeshBounds.GetBox();
		DebugData->GridCellSize = CellSize;
	}

	return true;
}

bool USnapConformer::IsBound() const
{
	return ConformerMesh != nullptr && !VertexMapping.IsEmpty() && !OriginalVertices.IsEmpty();
}

void USnapConformer::Update(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(USnapConformer::Update);

	LastTargetMesh = InTargetMesh;
	UpdateInternal(InTargetMesh, bInRebuildRenderData, false);
}

void USnapConformer::OnDebugDrawCVarChanged(IConsoleVariable* InCVar)
{
	// Not gated on IsBound() so a bind that matched no vertices can still be diagnosed
	if (!ReferenceMesh.IsValid())
	{
		return;
	}

	if (IsAnyDebugViewEnabled())
	{
		CaptureMissingDebugData();
	}
	else
	{
		DebugData.Reset();
	}
}

void USnapConformer::CaptureMissingDebugData()
{
	if (!DebugData)
	{
		DebugData = MakeUnique<FSnapConformerDebugData>();
	}

	if (DebugData->ReferenceVertices.IsEmpty())
	{
		if (USkeletalMesh* Reference = ReferenceMesh.Get())
		{
			GetMeshDescriptionVertices(Reference, DebugData->ReferenceVertices);
			DebugData->GridBounds = Reference->GetBounds().GetBox();
			DebugData->GridCellSize = ComputeGridCellSize(Reference->GetBounds(), SpatialHashDivisions);
		}
	}

	if (CVarSnapConformerDebugDraw.GetValueOnGameThread() && DebugData->ConformedVertices.IsEmpty())
	{
		if (USkeletalMesh* TargetMesh = LastTargetMesh.Get())
		{
			UpdateInternal(TargetMesh, false, true);
		}
	}
}

void USnapConformer::UpdateInternal(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData, bool bInDebugRefreshOnly)
{
	if (!IsBound())
	{
		return;
	}

	// Collect the reference mesh description indices we actually need from the target
	TSet<int32> RequiredReferenceIndices;
	RequiredReferenceIndices.Reserve(VertexMapping.Num());
	Algo::Transform(VertexMapping, RequiredReferenceIndices, &TPair<int32, int32>::Value);

	// Read only the needed target vertices from the import model, mapped to mesh description order.
	// Bail on failure rather than proceeding, which would write the original bind-time positions
	// back and revert any existing deformation.
	TMap<int32, FVector3f> TargetFaceVertices;
	if (!GetImportModelVerticesAtMeshDescIndices(InTargetMesh, RequiredReferenceIndices, TargetFaceVertices))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "USnapConformer::Update failed to read target mesh vertices from %ls", *InTargetMesh->GetName());
		return;
	}

	// Compute per-mapped-vertex offsets from the original undeformed positions to the target face
	TMap<int32, FVector3f> MappedOffsets;
	for (const TPair<int32, int32>& Pair : VertexMapping)
	{
		const int32 ConformerVertexIndex = Pair.Key;
		const int32 ReferenceVertexIndex = Pair.Value;
		if (const FVector3f* TargetVertex = TargetFaceVertices.Find(ReferenceVertexIndex))
		{
			const FVector3f Offset = *TargetVertex - OriginalVertices[ConformerVertexIndex];
			MappedOffsets.Add(ConformerVertexIndex, Offset);
		}
	}

	// Snap/offset algorithm:
	// For each vertex in the conformer mesh we need to decide how it moves to follow the target face.
	//
	// - Mapped vertices (ones that had an exact positional match with the reference mesh during Bind)
	//   are snapped directly to the corresponding target face vertex position. These are the "anchors"
	//   that drive the deformation.
	//
	// - Unmapped vertices (ones that didn't coincide with any reference vertex) are displaced by the
	//   offset of their nearest mapped neighbour. This propagates the deformation to surrounding
	//   vertices without requiring a full spatial deformer — each unmapped vertex simply inherits
	//   the translation of the closest anchor point.
	//
	// The result is that the conformer mesh follows the target face exactly where they overlap,
	// and moves rigidly elsewhere based on the nearest overlap point's displacement.
	TArray<FVector3f> ConformedVertices = OriginalVertices;

	for (int32 Index = 0; Index < ConformedVertices.Num(); ++Index)
	{
		if (const int32* ReferenceIndex = VertexMapping.Find(Index))
		{
			// Mapped vertex: snap directly to the target face position
			if (const FVector3f* TargetVertex = TargetFaceVertices.Find(*ReferenceIndex))
			{
				ConformedVertices[Index] = *TargetVertex;
			}
		}
		else
		{
			// Unmapped vertex: apply the offset of the nearest mapped neighbour (precomputed at bind time)
			if (const int32* NearestMappedIndex = NearestMappedNeighbour.Find(Index))
			{
				if (const FVector3f* Offset = MappedOffsets.Find(*NearestMappedIndex))
				{
					ConformedVertices[Index] += *Offset;
				}
			}
		}
	}

	if (!bInDebugRefreshOnly)
	{
		// Write conformed positions back to the import model using MeshToImportVertexMap
		WriteConformedVerticesToImportModel(ConformerMesh, ConformedVertices, bInRebuildRenderData);
	}

	// The snapshots are only read by DrawDebug
	if (bInDebugRefreshOnly || CVarSnapConformerDebugDraw.GetValueOnGameThread())
	{
		if (!DebugData)
		{
			DebugData = MakeUnique<FSnapConformerDebugData>();
		}

		DebugData->TargetVertices = MoveTemp(TargetFaceVertices);
		DebugData->ConformedVertices = MoveTemp(ConformedVertices);
	}
	else if (DebugData)
	{
		DebugData->ResetUpdateData();
	}
}

void USnapConformer::DrawDebug(FPrimitiveDrawInterface* PDI, const FTransform& InLocalToWorld) const
{
	const bool bDrawVertices = CVarSnapConformerDebugDraw.GetValueOnGameThread();
	const bool bDrawGrid = CVarSnapConformerDebugDrawGrid.GetValueOnGameThread();
	// Not gated on IsBound(): a bind that matched no vertices still has its reference vertices and grid, and drawing them is
	// how such a bind is diagnosed. Each view below checks the data it draws.
	if (!PDI || !DebugData || !(bDrawVertices || bDrawGrid))
	{
		return;
	}

	const FSnapConformerDebugData& Debug = *DebugData;

	constexpr float PointSize = 3.0f;

	const auto ToWorld = [&InLocalToWorld](const FVector& InPosition)
	{
		return InLocalToWorld.TransformPosition(InPosition);
	};

	if (bDrawGrid && Debug.GridBounds.IsValid && Debug.GridCellSize > 0.0f)
	{
		const FMatrix LocalToWorldMatrix = InLocalToWorld.ToMatrixWithScale();
		const FVector CellSize(Debug.GridCellSize);

		for (double X = Debug.GridBounds.Min.X; X <= Debug.GridBounds.Max.X; X += Debug.GridCellSize)
		{
			for (double Y = Debug.GridBounds.Min.Y; Y <= Debug.GridBounds.Max.Y; Y += Debug.GridCellSize)
			{
				for (double Z = Debug.GridBounds.Min.Z; Z <= Debug.GridBounds.Max.Z; Z += Debug.GridCellSize)
				{
					const FVector CellMin(X, Y, Z);
					DrawWireBox(PDI, LocalToWorldMatrix, FBox(CellMin, CellMin + CellSize), FLinearColor::Yellow, SDPG_Foreground);
				}
			}
		}
	}

	if (!bDrawVertices)
	{
		return;
	}

	// Bind view, in place: reference mesh in green, conformer mesh in blue, matched vertices in red
	for (const FVector3f& ReferenceVertex : Debug.ReferenceVertices)
	{
		PDI->DrawPoint(ToWorld(FVector(ReferenceVertex)), FLinearColor::Green, PointSize, SDPG_Foreground);
	}

	for (int32 Index = 0; Index < OriginalVertices.Num(); ++Index)
	{
		const FLinearColor Color = VertexMapping.Contains(Index) ? FLinearColor::Red : FLinearColor::Blue;
		PDI->DrawPoint(ToWorld(FVector(OriginalVertices[Index])), Color, PointSize, SDPG_Foreground);
	}

	// Update view, offset so it does not overlap the bind view
	if (Debug.ConformedVertices.Num() != OriginalVertices.Num())
	{
		return;
	}

	const FVector DebugOffset(20.0, 0.0, 0.0);

	// Target mesh (the mesh we're conforming to) in white
	for (const TPair<int32, FVector3f>& TargetPair : Debug.TargetVertices)
	{
		PDI->DrawPoint(ToWorld(FVector(TargetPair.Value) + DebugOffset), FLinearColor::White, PointSize, SDPG_Foreground);
	}

	// Conformed vertices in yellow, snapped (mapped) vertices in magenta, with lines from original
	const FLinearColor LineColor(FColor::Silver);
	for (int32 Index = 0; Index < Debug.ConformedVertices.Num(); ++Index)
	{
		const FLinearColor Color = VertexMapping.Contains(Index) ? FLinearColor(FColor::Magenta) : FLinearColor::Yellow;
		const FVector ConformedPos = ToWorld(FVector(Debug.ConformedVertices[Index]) + DebugOffset);
		const FVector OriginalPos = ToWorld(FVector(OriginalVertices[Index]) + DebugOffset);
		PDI->DrawPoint(ConformedPos, Color, PointSize, SDPG_Foreground);
		PDI->DrawLine(OriginalPos, ConformedPos, LineColor, SDPG_Foreground);
	}
}
