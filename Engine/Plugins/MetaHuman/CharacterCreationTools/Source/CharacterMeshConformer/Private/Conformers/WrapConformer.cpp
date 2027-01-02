// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Conformers/WrapConformer.h"

// Core
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

// Engine
#include "Engine/EngineTypes.h"
#include "Engine/SkeletalMesh.h"
#include "PrimitiveDrawInterface.h"

// GeometryCore
#include "Distance/DistPoint3Triangle3.h"

// GeometryFramework
#include "DynamicMesh/DynamicMesh3.h"

// GeometryFramework
#include "Spatial/MeshAABBTree3.h"

// CharacterMeshConformer
#include "CharacterMeshConformerLog.h"
#include "Conformers/WrapConformerFarField.h"
#include "Conformers/WrapConformerLocalWrap.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WrapConformer)

namespace
{
	TAutoConsoleVariable<bool> CVarWrapConformerFarField(
		TEXT("MeshConformer.WrapConformer.FarField"),
		true,
		TEXT("Blend vertices by distance from the driver surface towards the best-fit rigid motion of the driver vertices the mesh is bound to. ")
		TEXT("When off, every vertex follows its bound triangle. Takes effect on the next update."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarWrapConformerInnerDistance(
		TEXT("MeshConformer.WrapConformer.InnerDistance"),
		1.0f,
		TEXT("Vertices bound closer than this to the driver surface, in mesh units, use only the local wrap result."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarWrapConformerOuterDistance(
		TEXT("MeshConformer.WrapConformer.OuterDistance"),
		3.0f,
		TEXT("Vertices bound farther than this from the driver surface, in mesh units, use only the far-field rigid motion."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDraw(
		TEXT("MeshConformer.WrapConformer.DebugDraw"),
		false,
		TEXT("Enable debug drawing for UWrapConformer: a yellow line from each wrapped vertex's bind-time position to its position after the last update."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawBindings(
		TEXT("MeshConformer.WrapConformer.DebugDraw.Bindings"),
		false,
		TEXT("Draw a cyan line from each wrapped vertex's bind-time position to the point it is bound to on the reference mesh. ")
		TEXT("Long lines are vertices bound far from the surface, possibly to the wrong part of the mesh."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawUnbound(
		TEXT("MeshConformer.WrapConformer.DebugDraw.Unbound"),
		false,
		TEXT("Draw a red point at each wrapped vertex that has no binding and keeps its bind-time position."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawDriverCorrespondence(
		TEXT("MeshConformer.WrapConformer.DebugDraw.DriverCorrespondence"),
		false,
		TEXT("Draw a magenta line from each reference mesh vertex to the target mesh vertex with the same index. ")
		TEXT("Update assumes both meshes share vertex order, so long, chaotic lines mean bindings read the wrong target vertices."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawReferenceMesh(
		TEXT("MeshConformer.WrapConformer.DebugDraw.ReferenceMesh"),
		false,
		TEXT("Draw the reference mesh the vertices were bound against as a blue wireframe."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawTargetMesh(
		TEXT("MeshConformer.WrapConformer.DebugDraw.TargetMesh"),
		false,
		TEXT("Draw the target mesh used by the last update as an orange wireframe, with the reference mesh's triangles."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawOriginalMesh(
		TEXT("MeshConformer.WrapConformer.DebugDraw.OriginalMesh"),
		false,
		TEXT("Draw the conformed mesh as it was at bind time, before deformation, as a white wireframe."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawConformedMesh(
		TEXT("MeshConformer.WrapConformer.DebugDraw.ConformedMesh"),
		false,
		TEXT("Draw the conformed mesh after the last update as a green wireframe."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawFrames(
		TEXT("MeshConformer.WrapConformer.DebugDraw.Frames"),
		false,
		TEXT("Draw the tangent (red), bitangent (green) and normal (blue) of each bound triangle on the target mesh, at the vertex's bound point. ")
		TEXT("These axes carry the stored offset, so flipped or collapsed frames misplace vertices."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawWrapWeights(
		TEXT("MeshConformer.WrapConformer.DebugDraw.WrapWeights"),
		false,
		TEXT("Draw a point at each conformed vertex, green where it follows the local wrap and red where it follows the far-field rigid motion. ")
		TEXT("Requires MeshConformer.WrapConformer.FarField."),
		ECVF_Default);

	TAutoConsoleVariable<bool> CVarWrapConformerDebugDrawRigidMesh(
		TEXT("MeshConformer.WrapConformer.DebugDraw.RigidMesh"),
		false,
		TEXT("Draw the conformed mesh moved only by the far-field rigid motion as a purple wireframe. Requires MeshConformer.WrapConformer.FarField."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarWrapConformerDebugDrawStride(
		TEXT("MeshConformer.WrapConformer.DebugDraw.Stride"),
		1,
		TEXT("Draw every Nth vertex or triangle, to keep dense meshes readable."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarWrapConformerDebugDrawVertexIndex(
		TEXT("MeshConformer.WrapConformer.DebugDraw.VertexIndex"),
		-1,
		TEXT("When 0 or more, wrapped-vertex views draw only this vertex, along with its bound triangle on the reference and target meshes."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarWrapConformerDebugDrawMinLength(
		TEXT("MeshConformer.WrapConformer.DebugDraw.MinLength"),
		0.0f,
		TEXT("Skip displacement, binding and correspondence lines shorter than this, in mesh units, so outliers stand out."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarWrapConformerDebugDrawFrameLength(
		TEXT("MeshConformer.WrapConformer.DebugDraw.FrameLength"),
		0.5f,
		TEXT("Length of the axes drawn by MeshConformer.WrapConformer.DebugDraw.Frames, in mesh units."),
		ECVF_Default);

	// The cvars that turn on a debug view, which is when FWrapConformerDebugData is captured. Mirrors the views DrawDebug draws.
	TConstArrayView<IConsoleVariable*> GetDebugViewCVars()
	{
		static IConsoleVariable* const CVars[] =
		{
			CVarWrapConformerDebugDraw.AsVariable(),
			CVarWrapConformerDebugDrawBindings.AsVariable(),
			CVarWrapConformerDebugDrawUnbound.AsVariable(),
			CVarWrapConformerDebugDrawDriverCorrespondence.AsVariable(),
			CVarWrapConformerDebugDrawReferenceMesh.AsVariable(),
			CVarWrapConformerDebugDrawTargetMesh.AsVariable(),
			CVarWrapConformerDebugDrawOriginalMesh.AsVariable(),
			CVarWrapConformerDebugDrawConformedMesh.AsVariable(),
			CVarWrapConformerDebugDrawFrames.AsVariable(),
			CVarWrapConformerDebugDrawWrapWeights.AsVariable(),
			CVarWrapConformerDebugDrawRigidMesh.AsVariable(),
		};
		return CVars;
	}

	bool IsAnyDebugDrawEnabled()
	{
		for (const IConsoleVariable* CVar : GetDebugViewCVars())
		{
			if (CVar->GetBool())
			{
				return true;
			}
		}

		return false;
	}

}

void FWrapConformerDebugData::ResetUpdateData()
{
	DeformedDriverVertices.Reset();
	ConformedVertices.Reset();
	RigidVertices.Reset();
	WrapWeights.Reset();
}

UWrapConformer::UWrapConformer() = default;

void UWrapConformer::BeginDestroy()
{
	// The handles are in GetDebugViewCVars() order. Unsubscribing here keeps a retained cvar from calling into a destroyed conformer or an unloaded module.
	const TConstArrayView<IConsoleVariable*> DebugViewCVars = GetDebugViewCVars();
	for (int32 Index = 0; Index < DebugViewCVarsChangedHandles.Num(); ++Index)
	{
		DebugViewCVars[Index]->OnChangedDelegate().Remove(DebugViewCVarsChangedHandles[Index]);
	}

	DebugViewCVarsChangedHandles.Reset();

	Super::BeginDestroy();
}

bool UWrapConformer::Bind(USkeletalMesh* InConformerMesh, USkeletalMesh* InReferenceMesh)
{
	using namespace UE::Geometry;
	using namespace UE::CharacterMeshConformer::Private;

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
	ReferenceMesh = InReferenceMesh;
	LastTargetMesh.Reset();

	if (DebugViewCVarsChangedHandles.IsEmpty())
	{
		// Only the debug view cvars are watched, so other cvar changes do not trigger a redraw
		for (IConsoleVariable* CVar : GetDebugViewCVars())
		{
			DebugViewCVarsChangedHandles.Add(CVar->OnChangedDelegate().AddUObject(this, &UWrapConformer::OnDebugViewCVarsChanged));
		}
	}

	Bindings.Reset();
	DriverVertices.Reset();
	OriginalConformerVertices.Reset();
	FarFieldDriverIndices.Reset();
	FarFieldDriverWeights.Reset();
	DebugData.Reset();

	const bool bCaptureDebugData = IsAnyDebugDrawEnabled();
	if (bCaptureDebugData)
	{
		DebugData = MakeUnique<FWrapConformerDebugData>();
	}

	// Read conformer mesh vertices
	TArray<FVector3f> ConformerVertices;
	if (!GetMeshDescriptionVertices(InConformerMesh, ConformerVertices))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "UWrapConformer::Bind failed to read conformer mesh vertices from %ls", *InConformerMesh->GetName());
		return false;
	}

	OriginalConformerVertices = ConformerVertices;

	// Only needed for debug drawing, so a missing topology does not fail the bind.
	if (bCaptureDebugData)
	{
		GetMeshDescriptionTriangles(InConformerMesh, DebugData->ConformerTriangles);
	}

	// Read driver (reference) mesh vertices and triangles
	if (!GetMeshDescriptionVertices(InReferenceMesh, DriverVertices))
	{
		UE_LOGF(LogCharacterMeshConformer, Error, "UWrapConformer::Bind failed to read reference mesh vertices from %ls", *InReferenceMesh->GetName());
		return false;
	}

	TArray<FIntVector3> DriverTriangles;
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

		// A zero-area triangle has no local frame (ComputeLocalFrame returns a zero normal), so a vertex bound to it would lose
		// part of its offset. Leaving it out of the tree binds such vertices to a neighboring triangle instead. The threshold
		// matches the one below which GetSafeNormal returns zero.
		if (DriverVertices.IsValidIndex(Tri.X) && DriverVertices.IsValidIndex(Tri.Y) && DriverVertices.IsValidIndex(Tri.Z))
		{
			const FVector3f AreaVector = FVector3f::CrossProduct(DriverVertices[Tri.Y] - DriverVertices[Tri.X], DriverVertices[Tri.Z] - DriverVertices[Tri.X]);
			if (AreaVector.SizeSquared() <= UE_SMALL_NUMBER)
			{
				continue;
			}
		}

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

		// A triangle that can't be read leaves the vertex unbound
		ComputeWrapVertexBinding(WrappedVertex, DriverTri, FVector3f(DistQuery.TriangleBaryCoords), DriverVertices, Binding);
	}

	// The far field follows the driver region the mesh is attached to, weighted by how much the bindings rely on each vertex,
	// so deformation elsewhere on the driver (e.g. the neck seam under a fringe) does not skew it. Each binding also gives
	// every vertex of its triangle a minimum share: a vertex bound on a triangle edge has a zero barycentric weight on the
	// opposite vertex, and edge-only support would leave the fit without the points that determine rotation about that edge.
	constexpr float MinTriangleVertexShare = 0.25f;
	TMap<int32, float> FarFieldWeightByDriverVertex;
	for (const FWrapVertexBinding& Binding : Bindings)
	{
		if (Binding.bIsBound)
		{
			const FVector3f Weights = (1.0f - MinTriangleVertexShare) * Binding.BarycentricWeights + FVector3f(MinTriangleVertexShare / 3.0f);
			FarFieldWeightByDriverVertex.FindOrAdd(Binding.TriangleIndices.X) += Weights.X;
			FarFieldWeightByDriverVertex.FindOrAdd(Binding.TriangleIndices.Y) += Weights.Y;
			FarFieldWeightByDriverVertex.FindOrAdd(Binding.TriangleIndices.Z) += Weights.Z;
		}
	}

	FarFieldWeightByDriverVertex.KeySort(TLess<int32>());
	FarFieldDriverIndices.Reserve(FarFieldWeightByDriverVertex.Num());
	FarFieldDriverWeights.Reserve(FarFieldWeightByDriverVertex.Num());
	for (const TPair<int32, float>& Pair : FarFieldWeightByDriverVertex)
	{
		if (Pair.Value > 0.0f)
		{
			FarFieldDriverIndices.Add(Pair.Key);
			FarFieldDriverWeights.Add(Pair.Value);
		}
	}

	if (bCaptureDebugData)
	{
		DebugData->DriverTriangles = MoveTemp(DriverTriangles);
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

	LastTargetMesh = InTargetMesh;
	UpdateInternal(InTargetMesh, bInRebuildRenderData, false);
}

void UWrapConformer::OnDebugViewCVarsChanged(IConsoleVariable* InCVar)
{
	if (!IsBound())
	{
		return;
	}

	if (IsAnyDebugDrawEnabled())
	{
		RefreshDebugData();
	}
	else
	{
		DebugData.Reset();
	}
}

void UWrapConformer::RefreshDebugData()
{
	if (!IsBound())
	{
		return;
	}

	if (!DebugData)
	{
		DebugData = MakeUnique<FWrapConformerDebugData>();
	}

	if (DebugData->ConformerTriangles.IsEmpty() && ConformerMesh)
	{
		GetMeshDescriptionTriangles(ConformerMesh.Get(), DebugData->ConformerTriangles);
	}

	if (USkeletalMesh* Reference = ReferenceMesh.Get(); Reference && DebugData->DriverTriangles.IsEmpty())
	{
		GetMeshDescriptionTriangles(Reference, DebugData->DriverTriangles);
	}

	if (USkeletalMesh* TargetMesh = LastTargetMesh.Get(); TargetMesh && DebugData->DeformedDriverVertices.IsEmpty())
	{
		UpdateInternal(TargetMesh, false, true);
	}
}

void UWrapConformer::UpdateInternal(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData, bool bInDebugRefreshOnly)
{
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

	using namespace UE::CharacterMeshConformer::Private;

	// A debug refresh replays the last update's settings; reading the cvars again would show a result the mesh does not have.
	if (!bInDebugRefreshOnly)
	{
		LastUpdateSettings.bFarField = CVarWrapConformerFarField.GetValueOnGameThread();
		LastUpdateSettings.InnerDistance = FMath::Max(0.0f, CVarWrapConformerInnerDistance.GetValueOnGameThread());
		LastUpdateSettings.OuterDistance = FMath::Max(LastUpdateSettings.InnerDistance, CVarWrapConformerOuterDistance.GetValueOnGameThread());
	}

	const float InnerDistance = LastUpdateSettings.InnerDistance;
	const float OuterDistance = LastUpdateSettings.OuterDistance;

	FWeightedRigidFit RigidFit;
	const bool bUseFarField = LastUpdateSettings.bFarField
		&& ComputeWeightedRigidFit(DriverVertices, DeformedDriverVertices, FarFieldDriverIndices, FarFieldDriverWeights, RigidFit);

	// Evaluate each binding against the deformed driver mesh
	TArray<FVector3f> ConformedVertices;
	ConformedVertices.SetNum(Bindings.Num());

	// Per-vertex far-field data is only stored for DrawDebug; the update itself needs it one vertex at a time.
	const bool bCaptureDebugData = bInDebugRefreshOnly || IsAnyDebugDrawEnabled();
	const bool bCaptureFarField = bCaptureDebugData && bUseFarField;
	TArray<FVector3f> RigidVertices;
	TArray<float> WrapWeights;
	if (bCaptureFarField)
	{
		RigidVertices.SetNum(Bindings.Num());
		WrapWeights.SetNumZeroed(Bindings.Num());
	}

	for (int32 Index = 0; Index < Bindings.Num(); ++Index)
	{
		const FWrapVertexBinding& Binding = Bindings[Index];
		const FVector3f OriginalVertex = OriginalConformerVertices.IsValidIndex(Index)
			? OriginalConformerVertices[Index]
			: FVector3f::ZeroVector;

		// Without the far field the rigid position is the bind-time position, which unbound vertices keep.
		const FVector3f RigidVertex = bUseFarField ? RigidFit.TransformPosition(OriginalVertex) : OriginalVertex;
		if (bCaptureFarField)
		{
			RigidVertices[Index] = RigidVertex;
		}

		if (!Binding.bIsBound)
		{
			ConformedVertices[Index] = RigidVertex;
			continue;
		}

		const FVector3f WrappedVertex = EvaluateWrapVertexBinding(Binding, DeformedDriverVertices);

		if (bUseFarField)
		{
			// The local frame is orthonormal, so the stored offset's length is the bind distance to the driver surface.
			const float WrapWeight = ComputeWrapWeight(Binding.DeltaInLocalFrame.Size(), InnerDistance, OuterDistance);
			ConformedVertices[Index] = FMath::Lerp(RigidVertex, WrappedVertex, WrapWeight);
			if (bCaptureFarField)
			{
				WrapWeights[Index] = WrapWeight;
			}
		}
		else
		{
			ConformedVertices[Index] = WrappedVertex;
		}
	}

	if (!bInDebugRefreshOnly)
	{
		WriteConformedVerticesToImportModel(ConformerMesh, ConformedVertices, bInRebuildRenderData);
	}

	if (bCaptureDebugData)
	{
		if (!DebugData)
		{
			DebugData = MakeUnique<FWrapConformerDebugData>();
		}

		DebugData->DeformedDriverVertices = MoveTemp(DeformedDriverVertices);
		DebugData->ConformedVertices = MoveTemp(ConformedVertices);
		DebugData->RigidVertices = MoveTemp(RigidVertices);
		DebugData->WrapWeights = MoveTemp(WrapWeights);
	}
	else if (DebugData)
	{
		// Drop a capture from an earlier update so the views never show stale data.
		DebugData->ResetUpdateData();
	}
}

void UWrapConformer::DrawDebug(FPrimitiveDrawInterface* PDI, const FTransform& InLocalToWorld) const
{
	using namespace UE::CharacterMeshConformer::Private;

	const bool bDrawDisplacement = CVarWrapConformerDebugDraw.GetValueOnGameThread();
	const bool bDrawBindings = CVarWrapConformerDebugDrawBindings.GetValueOnGameThread();
	const bool bDrawUnbound = CVarWrapConformerDebugDrawUnbound.GetValueOnGameThread();
	const bool bDrawDriverCorrespondence = CVarWrapConformerDebugDrawDriverCorrespondence.GetValueOnGameThread();
	const bool bDrawReferenceMesh = CVarWrapConformerDebugDrawReferenceMesh.GetValueOnGameThread();
	const bool bDrawTargetMesh = CVarWrapConformerDebugDrawTargetMesh.GetValueOnGameThread();
	const bool bDrawOriginalMesh = CVarWrapConformerDebugDrawOriginalMesh.GetValueOnGameThread();
	const bool bDrawConformedMesh = CVarWrapConformerDebugDrawConformedMesh.GetValueOnGameThread();
	const bool bDrawFrames = CVarWrapConformerDebugDrawFrames.GetValueOnGameThread();
	const bool bDrawWrapWeights = CVarWrapConformerDebugDrawWrapWeights.GetValueOnGameThread();
	const bool bDrawRigidMesh = CVarWrapConformerDebugDrawRigidMesh.GetValueOnGameThread();
	const bool bDrawWrappedVertices = bDrawDisplacement || bDrawBindings || bDrawUnbound || bDrawFrames || bDrawWrapWeights;
	const bool bDrawMeshes = bDrawReferenceMesh || bDrawTargetMesh || bDrawOriginalMesh || bDrawConformedMesh || bDrawRigidMesh;
	if (!PDI || !IsBound() || !(bDrawWrappedVertices || bDrawDriverCorrespondence || bDrawMeshes))
	{
		return;
	}

	const int32 Stride = FMath::Max(1, CVarWrapConformerDebugDrawStride.GetValueOnGameThread());
	const int32 SelectedVertex = CVarWrapConformerDebugDrawVertexIndex.GetValueOnGameThread();
	const float MinLength = FMath::Max(0.0f, CVarWrapConformerDebugDrawMinLength.GetValueOnGameThread());
	const float FrameLength = CVarWrapConformerDebugDrawFrameLength.GetValueOnGameThread();

	const FLinearColor DisplacementColor = FLinearColor::Yellow;
	const FLinearColor BindingColor(0.0f, 1.0f, 1.0f);
	const FLinearColor UnboundColor = FLinearColor::Red;
	const FLinearColor CorrespondenceColor(1.0f, 0.0f, 1.0f);
	const FLinearColor ReferenceMeshColor(0.2f, 0.4f, 1.0f);
	const FLinearColor TargetMeshColor(1.0f, 0.5f, 0.0f);
	const FLinearColor OriginalMeshColor = FLinearColor::White;
	const FLinearColor ConformedMeshColor = FLinearColor::Green;
	const FLinearColor RigidMeshColor(0.6f, 0.2f, 1.0f);
	constexpr float UnboundPointSize = 6.0f;
	constexpr float WrapWeightPointSize = 4.0f;

	static const FWrapConformerDebugData EmptyDebugData;
	const FWrapConformerDebugData& Debug = DebugData ? *DebugData : EmptyDebugData;

	// Target data only exists once an Update has succeeded; bindings were validated against it at that point.
	const bool bHasTarget = !Debug.DeformedDriverVertices.IsEmpty();
	const bool bHasConformed = Debug.ConformedVertices.Num() == Bindings.Num();
	const bool bHasFarField = bHasConformed && Debug.RigidVertices.Num() == Bindings.Num() && Debug.WrapWeights.Num() == Bindings.Num();

	const auto ToWorld = [&InLocalToWorld](const FVector3f& InPosition)
	{
		return InLocalToWorld.TransformPosition(FVector(InPosition));
	};

	const auto DrawSegment = [PDI, &ToWorld](const FVector3f& InStart, const FVector3f& InEnd, const FLinearColor& InColor)
	{
		PDI->DrawLine(ToWorld(InStart), ToWorld(InEnd), InColor, SDPG_Foreground);
	};

	const auto DrawFilteredSegment = [&DrawSegment, MinLength](const FVector3f& InStart, const FVector3f& InEnd, const FLinearColor& InColor)
	{
		if (FVector3f::Distance(InStart, InEnd) >= MinLength)
		{
			DrawSegment(InStart, InEnd, InColor);
		}
	};

	const auto DrawTriangle = [&DrawSegment](TConstArrayView<FVector3f> InVertices, const FIntVector3& InTriangle, const FLinearColor& InColor)
	{
		if (InVertices.IsValidIndex(InTriangle.X) && InVertices.IsValidIndex(InTriangle.Y) && InVertices.IsValidIndex(InTriangle.Z))
		{
			DrawSegment(InVertices[InTriangle.X], InVertices[InTriangle.Y], InColor);
			DrawSegment(InVertices[InTriangle.Y], InVertices[InTriangle.Z], InColor);
			DrawSegment(InVertices[InTriangle.Z], InVertices[InTriangle.X], InColor);
		}
	};

	if (bDrawReferenceMesh)
	{
		for (int32 TriIndex = 0; TriIndex < Debug.DriverTriangles.Num(); TriIndex += Stride)
		{
			DrawTriangle(DriverVertices, Debug.DriverTriangles[TriIndex], ReferenceMeshColor);
		}
	}

	if (bDrawTargetMesh && bHasTarget)
	{
		for (int32 TriIndex = 0; TriIndex < Debug.DriverTriangles.Num(); TriIndex += Stride)
		{
			DrawTriangle(Debug.DeformedDriverVertices, Debug.DriverTriangles[TriIndex], TargetMeshColor);
		}
	}

	if (bDrawOriginalMesh)
	{
		for (int32 TriIndex = 0; TriIndex < Debug.ConformerTriangles.Num(); TriIndex += Stride)
		{
			DrawTriangle(OriginalConformerVertices, Debug.ConformerTriangles[TriIndex], OriginalMeshColor);
		}
	}

	if (bDrawConformedMesh && bHasConformed)
	{
		for (int32 TriIndex = 0; TriIndex < Debug.ConformerTriangles.Num(); TriIndex += Stride)
		{
			DrawTriangle(Debug.ConformedVertices, Debug.ConformerTriangles[TriIndex], ConformedMeshColor);
		}
	}

	if (bDrawRigidMesh && bHasFarField)
	{
		for (int32 TriIndex = 0; TriIndex < Debug.ConformerTriangles.Num(); TriIndex += Stride)
		{
			DrawTriangle(Debug.RigidVertices, Debug.ConformerTriangles[TriIndex], RigidMeshColor);
		}
	}

	if (bDrawDriverCorrespondence && bHasTarget)
	{
		const int32 NumCorrespondences = FMath::Min(DriverVertices.Num(), Debug.DeformedDriverVertices.Num());
		for (int32 VertexIndex = 0; VertexIndex < NumCorrespondences; VertexIndex += Stride)
		{
			DrawFilteredSegment(DriverVertices[VertexIndex], Debug.DeformedDriverVertices[VertexIndex], CorrespondenceColor);
		}
	}

	if (!bDrawWrappedVertices)
	{
		return;
	}

	const bool bHasSelectedVertex = SelectedVertex >= 0;
	const int32 FirstVertex = bHasSelectedVertex ? SelectedVertex : 0;
	const int32 EndVertex = bHasSelectedVertex ? FMath::Min(SelectedVertex + 1, Bindings.Num()) : Bindings.Num();
	const int32 VertexStep = bHasSelectedVertex ? 1 : Stride;

	for (int32 VertexIndex = FirstVertex; VertexIndex < EndVertex; VertexIndex += VertexStep)
	{
		if (!OriginalConformerVertices.IsValidIndex(VertexIndex))
		{
			continue;
		}

		const FWrapVertexBinding& Binding = Bindings[VertexIndex];
		const FVector3f& OriginalVertex = OriginalConformerVertices[VertexIndex];

		if (bDrawWrapWeights && bHasFarField)
		{
			const FLinearColor WeightColor = FMath::Lerp(FLinearColor::Red, FLinearColor::Green, Debug.WrapWeights[VertexIndex]);
			PDI->DrawPoint(ToWorld(Debug.ConformedVertices[VertexIndex]), WeightColor, WrapWeightPointSize, SDPG_Foreground);
		}

		if (!Binding.bIsBound)
		{
			if (bDrawUnbound)
			{
				PDI->DrawPoint(ToWorld(OriginalVertex), UnboundColor, UnboundPointSize, SDPG_Foreground);
			}
			continue;
		}

		if (bDrawDisplacement && bHasConformed)
		{
			DrawFilteredSegment(OriginalVertex, Debug.ConformedVertices[VertexIndex], DisplacementColor);
		}

		const FIntVector3& Tri = Binding.TriangleIndices;
		if (bDrawBindings)
		{
			const FVector3f BindPoint = EvaluateBarycentric(
				DriverVertices[Tri.X], DriverVertices[Tri.Y], DriverVertices[Tri.Z], Binding.BarycentricWeights);
			DrawFilteredSegment(OriginalVertex, BindPoint, BindingColor);
		}

		if (bDrawFrames && bHasTarget)
		{
			const FVector3f& V0 = Debug.DeformedDriverVertices[Tri.X];
			const FVector3f& V1 = Debug.DeformedDriverVertices[Tri.Y];
			const FVector3f& V2 = Debug.DeformedDriverVertices[Tri.Z];
			FVector3f Tangent, Bitangent, Normal;
			ComputeLocalFrame(V0, V1, V2, Tangent, Bitangent, Normal);
			const FVector3f BaryPoint = EvaluateBarycentric(V0, V1, V2, Binding.BarycentricWeights);
			DrawSegment(BaryPoint, BaryPoint + Tangent * FrameLength, FLinearColor::Red);
			DrawSegment(BaryPoint, BaryPoint + Bitangent * FrameLength, FLinearColor::Green);
			DrawSegment(BaryPoint, BaryPoint + Normal * FrameLength, FLinearColor::Blue);
		}

		// A single selected vertex also shows the triangle it is bound to, before and after deformation.
		if (bHasSelectedVertex)
		{
			DrawTriangle(DriverVertices, Tri, ReferenceMeshColor);
			if (bHasTarget)
			{
				DrawTriangle(Debug.DeformedDriverVertices, Tri, TargetMeshColor);
			}
		}
	}
}
