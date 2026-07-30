// Copyright Epic Games, Inc. All Rights Reserved.

#include "Conformers/SnapConformer.h"

// Core
#include "ProfilingDebugging/CpuProfilerTrace.h"

// Engine
#include "Engine/SkeletalMesh.h"

// GeometryCore
#include "Spatial/PointHashGrid3.h"

// UnrealEd
#include "DrawDebugHelpers.h"
#include "Editor/EditorEngine.h"

// CharacterMeshConformer
#include "CharacterMeshConformerLog.h"

extern UNREALED_API UEditorEngine* GEditor;

#include UE_INLINE_GENERATED_CPP_BY_NAME(SnapConformer)

static TAutoConsoleVariable<bool> CVarSnapConformerDebugDraw(
	TEXT("MeshConformer.SnapConformer.DebugDraw"),
	false,
	TEXT("Enable debug drawing for USnapConformer."),
	ECVF_Default);

static TAutoConsoleVariable<bool> CVarSnapConformerDebugDrawGrid(
	TEXT("MeshConformer.SnapConformer.DebugDraw.Grid"),
	false,
	TEXT("Draw the spatial hash grid used during USnapConformer::Bind."),
	ECVF_Default);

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
	VertexMapping.Empty();
	OriginalVertices.Reset();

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
	const float SpatialHashDivisionsSafe = static_cast<float>(FMath::Max(SpatialHashDivisions, 1));
	const float CellSize = FMath::Max(static_cast<float>(MeshBounds.BoxExtent.GetMax() * 2.0) / SpatialHashDivisionsSafe, UE_KINDA_SMALL_NUMBER);
	UE::Geometry::TPointHashGrid3<int32, float> SpatialHash(CellSize, INDEX_NONE);
	SpatialHash.Reserve(ReferenceMeshVertices.Num());

	for (int32 ReferenceIndex = 0; ReferenceIndex < ReferenceMeshVertices.Num(); ++ReferenceIndex)
	{
		SpatialHash.InsertPointUnsafe(ReferenceIndex, ReferenceMeshVertices[ReferenceIndex]);
	}

	// Debug draw: spatial hash grid
	if (CVarSnapConformerDebugDrawGrid.GetValueOnGameThread() && GEditor)
	{
		if (const UWorld* World = GEditor->GetEditorWorldContext().World())
		{
			constexpr bool bPersistent = true;
			const FVector BoundsMin = MeshBounds.Origin - MeshBounds.BoxExtent;
			const FVector BoundsMax = MeshBounds.Origin + MeshBounds.BoxExtent;
			const FVector CellExtent(CellSize * 0.5f);

			for (float X = BoundsMin.X; X <= BoundsMax.X; X += CellSize)
			{
				for (float Y = BoundsMin.Y; Y <= BoundsMax.Y; Y += CellSize)
				{
					for (float Z = BoundsMin.Z; Z <= BoundsMax.Z; Z += CellSize)
					{
						const FVector CellCenter(X + CellExtent.X, Y + CellExtent.Y, Z + CellExtent.Z);
						DrawDebugBox(World, CellCenter, CellExtent, FColor::Yellow, bPersistent);
					}
				}
			}
		}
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

	// Debug draw: reference mesh in green, conformer mesh in blue, matched vertices in red
	if (CVarSnapConformerDebugDraw.GetValueOnGameThread() && GEditor)
	{
		if (const UWorld* World = GEditor->GetEditorWorldContext().World())
		{
			constexpr float PointSize = 3.0f;
			constexpr bool bPersistent = true;

			for (int32 Index = 0; Index < ReferenceMeshVertices.Num(); ++Index)
			{
				DrawDebugPoint(World, FVector(ReferenceMeshVertices[Index]), PointSize, FColor::Green, bPersistent);
			}

			for (int32 Index = 0; Index < OriginalVertices.Num(); ++Index)
			{
				const FColor Color = VertexMapping.Contains(Index) ? FColor::Red : FColor::Blue;
				DrawDebugPoint(World, FVector(OriginalVertices[Index]), PointSize, Color, bPersistent);
			}
		}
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

	// Write conformed positions back to the import model using MeshToImportVertexMap
	WriteConformedVerticesToImportModel(ConformerMesh, ConformedVertices, bInRebuildRenderData);

	// Debug draw: conformed vertices in yellow, snapped (mapped) vertices in magenta
	if (CVarSnapConformerDebugDraw.GetValueOnGameThread() && GEditor)
	{
		if (const UWorld* World = GEditor->GetEditorWorldContext().World())
		{
			constexpr float PointSize = 3.0f;
			constexpr bool bPersistent = true;
			const FVector DebugOffset(20.0, 0.0, 0.0);

			// Target mesh (the mesh we're conforming to) in white
			for (const TPair<int32, FVector3f>& TargetPair : TargetFaceVertices)
			{
				DrawDebugPoint(World, FVector(TargetPair.Value) + DebugOffset, PointSize, FColor::White, bPersistent);
			}

			// Conformed vertices in yellow, snapped (mapped) vertices in magenta, with lines from original
			for (int32 Index = 0; Index < ConformedVertices.Num(); ++Index)
			{
				const FColor Color = VertexMapping.Contains(Index) ? FColor::Magenta : FColor::Yellow;
				const FVector ConformedPos = FVector(ConformedVertices[Index]) + DebugOffset;
				const FVector OriginalPos = FVector(OriginalVertices[Index]) + DebugOffset;
				DrawDebugPoint(World, ConformedPos, PointSize, Color, bPersistent);
				DrawDebugLine(World, OriginalPos, ConformedPos, FColor::Silver, bPersistent);
			}
		}
	}
}
