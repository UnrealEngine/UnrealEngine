// Copyright Epic Games, Inc. All Rights Reserved.

#include "Conformers/WrapConformer.h"

// Core
#include "ProfilingDebugging/CpuProfilerTrace.h"

// Engine
#include "Engine/SkeletalMesh.h"

// GeometryCore
#include "Distance/DistPoint3Triangle3.h"

// GeometryFramework
#include "DynamicMesh/DynamicMesh3.h"

// GeometryFramework
#include "Spatial/MeshAABBTree3.h"

// CharacterMeshConformer
#include "CharacterMeshConformerLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WrapConformer)

namespace 
{
	/** Compute tangent, bitangent, normal from three vertex positions (matching Titan's CalculateLocalCoordSystem). */
	static void ComputeLocalFrame(
		const FVector3f& V0, const FVector3f& V1, const FVector3f& V2,
		FVector3f& OutTangent, FVector3f& OutBitangent, FVector3f& OutNormal)
	{
		const FVector3f Edge1 = V1 - V0;
		const FVector3f Edge2 = V2 - V0;

		OutTangent = Edge1.GetSafeNormal();
		OutBitangent = (Edge2 - FVector3f::DotProduct(Edge2, OutTangent) * OutTangent).GetSafeNormal();
		OutNormal = FVector3f::CrossProduct(Edge1, Edge2).GetSafeNormal();
	}

	/** Evaluate a barycentric position from three vertices and weights. */
	static FVector3f EvaluateBarycentric(
		const FVector3f& V0, const FVector3f& V1, const FVector3f& V2,
		const FVector3f& Weights)
	{
		return Weights.X * V0 + Weights.Y * V1 + Weights.Z * V2;
	}
}

/**
 * Per-vertex binding data for the wrap deformer.
 * Stores barycentric coordinates on a driver mesh triangle plus an offset
 * expressed in the triangle's local coordinate system.
 */
struct FWrapVertexBinding
{
	/** Vertex indices of the bound driver mesh triangle. */
	FIntVector3 TriangleIndices = FIntVector3::ZeroValue;

	/** Barycentric weights on that triangle. */
	FVector3f BarycentricWeights = FVector3f::ZeroVector;

	/**
	 * Offset from the barycentric point to the actual wrapped vertex,
	 * projected into the triangle's local frame (tangent, bitangent, normal).
	 */
	FVector3f DeltaInLocalFrame = FVector3f::ZeroVector;

	/** Whether this binding is valid (a closest triangle was found). */
	bool bIsBound = false;
};

UWrapConformer::UWrapConformer() = default;

bool UWrapConformer::Bind(USkeletalMesh* InConformerMesh, USkeletalMesh* InReferenceMesh)
{
	using namespace UE::Geometry;

	TRACE_CPUPROFILER_EVENT_SCOPE(UWrapConformer::Bind);

	if (!IsValid(InConformerMesh))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "UWrapConformer::Bind called with invalid conformer mesh");
		return false;
	}

	if (!IsValid(InReferenceMesh))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "UWrapConformer::Bind called with invalid reference mesh");
		return false;
	}

	ConformerMesh = InConformerMesh;
	Bindings.Reset();
	DriverVertices.Reset();
	DriverTriangles.Reset();
	OriginalConformerVertices.Reset();

	// Read conformer mesh vertices
	TArray<FVector3f> ConformerVertices;
	if (!GetMeshDescriptionVertices(InConformerMesh, ConformerVertices))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "UWrapConformer::Bind failed to read conformer mesh vertices from %ls", *InConformerMesh->GetName());
		return false;
	}

	OriginalConformerVertices = ConformerVertices;

	// Read driver (reference) mesh vertices and triangles
	if (!GetMeshDescriptionVertices(InReferenceMesh, DriverVertices))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "UWrapConformer::Bind failed to read reference mesh vertices from %ls", *InReferenceMesh->GetName());
		return false;
	}

	if (!GetMeshDescriptionTriangles(InReferenceMesh, DriverTriangles))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "UWrapConformer::Bind failed to read reference mesh triangles from %ls", *InReferenceMesh->GetName());
		return false;
	}

	// Build FDynamicMesh3 from driver data for the AABB tree
	FDynamicMesh3 DynamicMesh;
	DynamicMesh.EnableTriangleGroups(0);

	for (const FVector3f& Vertex : DriverVertices)
	{
		DynamicMesh.AppendVertex(FVector3d(Vertex));
	}

	// Map from FDynamicMesh3 triangle ID to our DriverTriangles index
	TArray<int32> DynamicTriToDriverTri;
	DynamicTriToDriverTri.Reserve(DriverTriangles.Num());

	for (int32 TriIndex = 0; TriIndex < DriverTriangles.Num(); ++TriIndex)
	{
		const FIntVector3& Tri = DriverTriangles[TriIndex];
		int32 DynamicTriID = DynamicMesh.AppendTriangle(Tri.X, Tri.Y, Tri.Z);
		if (DynamicTriID >= 0)
		{
			// Ensure the mapping array is large enough for this ID
			if (DynamicTriToDriverTri.Num() <= DynamicTriID)
			{
				DynamicTriToDriverTri.SetNumZeroed(DynamicTriID + 1);
			}
			DynamicTriToDriverTri[DynamicTriID] = TriIndex;
		}
	}

	TMeshAABBTree3<FDynamicMesh3> AABBTree(&DynamicMesh, true);

	// Compute per-vertex bindings
	Bindings.SetNum(ConformerVertices.Num());

	for (int32 VertexIndex = 0; VertexIndex < ConformerVertices.Num(); ++VertexIndex)
	{
		const FVector3f& WrappedVertex = ConformerVertices[VertexIndex];
		const FVector3d WrappedVertexD(WrappedVertex);

		FWrapVertexBinding& Binding = Bindings[VertexIndex];

		// Find the closest triangle on the driver mesh
		double NearestDistSqr = TNumericLimits<double>::Max();
		int32 NearestTriID = AABBTree.FindNearestTriangle(WrappedVertexD, NearestDistSqr);
		if (NearestTriID < 0)
		{
			Binding.bIsBound = false;
			continue;
		}

		// Get the closest point and barycentric coordinates on that triangle
		FTriangle3d Triangle;
		DynamicMesh.GetTriVertices(NearestTriID, Triangle.V[0], Triangle.V[1], Triangle.V[2]);

		FDistPoint3Triangle3d DistQuery(WrappedVertexD, Triangle);

		// Runs the query and stores the result in DistQuery
		DistQuery.GetSquared();

		// Map back to our stored driver triangle indices
		const int32 DriverTriIndex = DynamicTriToDriverTri[NearestTriID];
		const FIntVector3& DriverTri = DriverTriangles[DriverTriIndex];

		// Driver triangle indices are raw mesh-description VertexIDs; they only align with the
		// densely-built DriverVertices array when the mesh description is compact. Guard against
		// non-compact (sparse) IDs rather than reading out of bounds.
		if (!DriverVertices.IsValidIndex(DriverTri.X)
			|| !DriverVertices.IsValidIndex(DriverTri.Y)
			|| !DriverVertices.IsValidIndex(DriverTri.Z))
		{
			Binding.bIsBound = false;
			continue;
		}

		const FVector3f& V0 = DriverVertices[DriverTri.X];
		const FVector3f& V1 = DriverVertices[DriverTri.Y];
		const FVector3f& V2 = DriverVertices[DriverTri.Z];

		Binding.TriangleIndices = DriverTri;
		Binding.BarycentricWeights = FVector3f(DistQuery.TriangleBaryCoords);

		// Compute the local frame of the driver triangle
		FVector3f Tangent, Bitangent, Normal;
		ComputeLocalFrame(V0, V1, V2, Tangent, Bitangent, Normal);

		// Compute the delta from the barycentric point to the actual wrapped vertex
		const FVector3f BaryPoint = EvaluateBarycentric(V0, V1, V2, Binding.BarycentricWeights);
		const FVector3f Delta = WrappedVertex - BaryPoint;

		// Project delta into the triangle's local coordinate system
		Binding.DeltaInLocalFrame = FVector3f(
			FVector3f::DotProduct(Delta, Tangent),
			FVector3f::DotProduct(Delta, Bitangent),
			FVector3f::DotProduct(Delta, Normal));

		Binding.bIsBound = true;
	}

	return true;
}

bool UWrapConformer::IsBound() const
{
	return ConformerMesh != nullptr && Bindings.Num() > 0;
}

void UWrapConformer::Update(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UWrapConformer::Update);

	if (!IsBound())
	{
		return;
	}

	// Read the deformed driver vertex positions from the target mesh
	TArray<FVector3f> DeformedDriverVertices;
	if (!GetImportModelVerticesInMeshDescOrder(InTargetMesh, DeformedDriverVertices))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "UWrapConformer::Update failed to read target mesh vertices from %ls", *InTargetMesh->GetName());
		return;
	}

	// Validate that the deformed mesh has enough vertices for all binding triangle indices
	int32 MaxTriangleIndex = 0;
	for (const FWrapVertexBinding& Binding : Bindings)
	{
		if (Binding.bIsBound)
		{
			MaxTriangleIndex = FMath::Max(MaxTriangleIndex, Binding.TriangleIndices.X);
			MaxTriangleIndex = FMath::Max(MaxTriangleIndex, Binding.TriangleIndices.Y);
			MaxTriangleIndex = FMath::Max(MaxTriangleIndex, Binding.TriangleIndices.Z);
		}
	}
	if (DeformedDriverVertices.Num() <= MaxTriangleIndex)
	{
		UE_LOGF(LogCharacterMeshConformer, Error,
			"UWrapConformer::Update: deformed driver has %d vertices but bindings reference index %d",
			DeformedDriverVertices.Num(), MaxTriangleIndex);
		return;
	}

	// Evaluate each binding against the deformed driver mesh
	TArray<FVector3f> ConformedVertices;
	ConformedVertices.SetNum(Bindings.Num());

	for (int32 Index = 0; Index < Bindings.Num(); ++Index)
	{
		const FWrapVertexBinding& Binding = Bindings[Index];
		if (!Binding.bIsBound)
		{
			// Unbound vertex: use the original conformer position captured at bind time
			ConformedVertices[Index] = (Index < OriginalConformerVertices.Num())
				? OriginalConformerVertices[Index]
				: FVector3f::ZeroVector;
			continue;
		}

		const FVector3f& V0 = DeformedDriverVertices[Binding.TriangleIndices.X];
		const FVector3f& V1 = DeformedDriverVertices[Binding.TriangleIndices.Y];
		const FVector3f& V2 = DeformedDriverVertices[Binding.TriangleIndices.Z];

		// Recompute the local frame from the deformed triangle
		FVector3f Tangent, Bitangent, Normal;
		ComputeLocalFrame(V0, V1, V2, Tangent, Bitangent, Normal);

		// Evaluate the barycentric position on the deformed triangle
		const FVector3f BaryPoint = EvaluateBarycentric(V0, V1, V2, Binding.BarycentricWeights);

		// Transform the stored delta back into world space using the deformed local frame
		ConformedVertices[Index] = BaryPoint
			+ Binding.DeltaInLocalFrame.X * Tangent
			+ Binding.DeltaInLocalFrame.Y * Bitangent
			+ Binding.DeltaInLocalFrame.Z * Normal;
	}

	WriteConformedVerticesToImportModel(ConformerMesh, ConformedVertices, bInRebuildRenderData);
}
