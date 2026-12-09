// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BaseMeshPaintComponentAdapter.h"
#include "IndexTypes.h"
#include "Intersection/IntrRay3Triangle3.h"
#include "Math/Ray.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TriangleTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogMeshPaintAdapter, Log, All);

#if USE_EMBREE
#if USE_EMBREE_MAJOR_VERSION >= 4
#include <embree4/rtcore.h>
#include <embree4/rtcore_ray.h>
#else
#include <embree3/rtcore.h>
#include <embree3/rtcore_ray.h>
#endif
#endif

#if USE_EMBREE
class FMeshPaintAccelerationStructure
{
public:
	~FMeshPaintAccelerationStructure()
	{
		if (Scene)
		{
			rtcReleaseScene(Scene);
		}
	}

	/** Embree positions are float, component space precision is enough for painting. Indices are shared with the adapter. */
	bool Build(TArray<FVector> const& InVertices, TArray<uint32> const& InIndices)
	{
		RTCDevice Device = GetDevice();
		if (!Device || InVertices.IsEmpty() || InIndices.Num() < 3)
		{
			return false;
		}

		// Embree reads vertices with 16 byte loads, so the buffer needs one float of padding past the last vertex.
		Positions.SetNumUninitialized(InVertices.Num() * 3 + 1);
		for (int32 Index = 0; Index < InVertices.Num(); ++Index)
		{
			Positions[Index * 3 + 0] = (float)InVertices[Index].X;
			Positions[Index * 3 + 1] = (float)InVertices[Index].Y;
			Positions[Index * 3 + 2] = (float)InVertices[Index].Z;
		}
		Positions.Last() = 0.0f;

		// Fastest build, queries are a small part of the paint cost.
		const RTCBuildQuality BuildQuality = RTC_BUILD_QUALITY_LOW;

		RTCGeometry Geometry = rtcNewGeometry(Device, RTC_GEOMETRY_TYPE_TRIANGLE);
		rtcSetSharedGeometryBuffer(Geometry, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3, Positions.GetData(), 0, sizeof(float) * 3, InVertices.Num());
		rtcSetSharedGeometryBuffer(Geometry, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, InIndices.GetData(), 0, sizeof(uint32) * 3, InIndices.Num() / 3);
		rtcSetGeometryBuildQuality(Geometry, BuildQuality);
		rtcCommitGeometry(Geometry);

		Scene = rtcNewScene(Device);
		rtcSetSceneBuildQuality(Scene, BuildQuality);
		rtcAttachGeometry(Scene, Geometry);
		rtcReleaseGeometry(Geometry);
		rtcCommitScene(Scene);

		return rtcGetDeviceError(Device) == RTC_ERROR_NONE;
	}

	RTCScene Scene = nullptr;

private:
	static RTCDevice GetDevice()
	{
		// Shared by all adapters for the lifetime of the process.
		static RTCDevice Device = rtcNewDevice(nullptr);
		return Device;
	}

	TArray<float> Positions;
};
#else
class FMeshPaintAccelerationStructure
{
};
#endif

namespace UE::MeshPaintingToolset::Private
{
	struct FSphereQuery
	{
		TArray<FVector> const* Vertices = nullptr;
		TArray<uint32> const* Indices = nullptr;
		FVector BoxMin;
		FVector BoxMax;
		FVector CameraPosition;
		bool bOnlyFrontFacing = false;
		TArray<uint32>* OutTriangles = nullptr;
	};

	/** Accepts a triangle when its bounds overlap the brush box and, optionally, it faces the camera. */
	static void TestTriangle(FSphereQuery const& Query, uint32 TriangleIndex)
	{
		FVector const& V0 = (*Query.Vertices)[(*Query.Indices)[TriangleIndex * 3 + 0]];
		FVector const& V1 = (*Query.Vertices)[(*Query.Indices)[TriangleIndex * 3 + 1]];
		FVector const& V2 = (*Query.Vertices)[(*Query.Indices)[TriangleIndex * 3 + 2]];

		const FVector TriMin = V0.ComponentMin(V1).ComponentMin(V2);
		const FVector TriMax = V0.ComponentMax(V1).ComponentMax(V2);
		if (TriMin.X > Query.BoxMax.X || TriMin.Y > Query.BoxMax.Y || TriMin.Z > Query.BoxMax.Z
			|| TriMax.X < Query.BoxMin.X || TriMax.Y < Query.BoxMin.Y || TriMax.Z < Query.BoxMin.Z)
		{
			return;
		}

		if (Query.bOnlyFrontFacing)
		{
			const FVector Normal = FVector::CrossProduct(V1 - V0, V2 - V0);
			if (FVector::DotProduct(Query.CameraPosition - V0, Normal) >= 0.0)
			{
				return;
			}
		}

		Query.OutTriangles->Add(TriangleIndex);
	}

	struct FTriangleBoundsQuery
	{
		TArray<FVector> const* Vertices = nullptr;
		TArray<uint32> const* Indices = nullptr;
		FVector Center;
		double RadiusSquared = 0.0;
		TArray<uint32>* OutTriangles = nullptr;
	};

	/** Accepts a triangle when its bounds touch the sphere. */
	static void TestTriangleBounds(FTriangleBoundsQuery const& Query, uint32 TriangleIndex)
	{
		FVector const& V0 = (*Query.Vertices)[(*Query.Indices)[TriangleIndex * 3 + 0]];
		FVector const& V1 = (*Query.Vertices)[(*Query.Indices)[TriangleIndex * 3 + 1]];
		FVector const& V2 = (*Query.Vertices)[(*Query.Indices)[TriangleIndex * 3 + 2]];

		const FVector TriMin = V0.ComponentMin(V1).ComponentMin(V2);
		const FVector TriMax = V0.ComponentMax(V1).ComponentMax(V2);
		const FVector Closest = Query.Center.ComponentMax(TriMin).ComponentMin(TriMax);
		if (FVector::DistSquared(Closest, Query.Center) <= Query.RadiusSquared)
		{
			Query.OutTriangles->Add(TriangleIndex);
		}
	}

#if USE_EMBREE
	static bool EmbreeSphereQueryFunction(RTCPointQueryFunctionArguments* Args)
	{
		TestTriangle(*static_cast<FSphereQuery const*>(Args->userPtr), Args->primID);
		return false;
	}

	static bool EmbreeTriangleBoundsQueryFunction(RTCPointQueryFunctionArguments* Args)
	{
		TestTriangleBounds(*static_cast<FTriangleBoundsQuery const*>(Args->userPtr), Args->primID);
		return false;
	}
#endif
}

bool FBaseMeshPaintComponentAdapter::Initialize()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FBaseMeshPaintComponentAdapter::Initialize);

	AccelerationStructure.Reset();
	if (!InitializeVertexData() || MeshVertices.IsEmpty() || MeshIndices.IsEmpty())
	{
		return false;
	}

	if (!BuildAccelerationStructure())
	{
		UE_LOGF(LogMeshPaintAdapter, Warning, "Failed to build an Embree scene for mesh paint, queries will test every triangle.");
	}
	return true;
}

bool FBaseMeshPaintComponentAdapter::BuildAccelerationStructure()
{
#if USE_EMBREE
	TRACE_CPUPROFILER_EVENT_SCOPE(FBaseMeshPaintComponentAdapter::BuildAccelerationStructure);

	TPimplPtr<FMeshPaintAccelerationStructure> NewAccelerationStructure = MakePimpl<FMeshPaintAccelerationStructure>();
	if (!NewAccelerationStructure->Build(MeshVertices, MeshIndices))
	{
		return false;
	}
	AccelerationStructure = MoveTemp(NewAccelerationStructure);
	return true;
#else
	return false;
#endif
}

const TArray<FVector>& FBaseMeshPaintComponentAdapter::GetMeshVertices() const
{
	return MeshVertices;
}

const TArray<uint32>& FBaseMeshPaintComponentAdapter::GetMeshIndices() const
{
	return MeshIndices;
}

void FBaseMeshPaintComponentAdapter::GetVertexPosition(int32 VertexIndex, FVector& OutVertex) const
{
	OutVertex = MeshVertices[VertexIndex];
}

TArray<uint32> FBaseMeshPaintComponentAdapter::SphereIntersectTriangles(const float ComponentSpaceSquaredBrushRadius, const FVector& ComponentSpaceBrushPosition, const FVector& ComponentSpaceCameraPosition, const bool bOnlyFrontFacing) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FBaseMeshPaintComponentAdapter::SphereIntersectTriangles);

	TArray<uint32> OutTriangles;

	// Use a bit of distance bias to make sure that we get all of the overlapping triangles.  We
	// definitely don't want our brush to be cut off by a hard triangle edge
	const float SquaredRadiusBias = ComponentSpaceSquaredBrushRadius * 0.025f;

	const double Extent = FMath::Sqrt(ComponentSpaceSquaredBrushRadius + SquaredRadiusBias);

	UE::MeshPaintingToolset::Private::FSphereQuery Query;
	Query.Vertices = &MeshVertices;
	Query.Indices = &MeshIndices;
	Query.BoxMin = ComponentSpaceBrushPosition - FVector(Extent);
	Query.BoxMax = ComponentSpaceBrushPosition + FVector(Extent);
	Query.CameraPosition = ComponentSpaceCameraPosition;
	Query.bOnlyFrontFacing = bOnlyFrontFacing;
	Query.OutTriangles = &OutTriangles;

#if USE_EMBREE
	if (AccelerationStructure.IsValid())
	{
		// Embree culls by distance to a sphere, so the radius must enclose the brush box.
		RTCPointQuery PointQuery;
		PointQuery.x = (float)ComponentSpaceBrushPosition.X;
		PointQuery.y = (float)ComponentSpaceBrushPosition.Y;
		PointQuery.z = (float)ComponentSpaceBrushPosition.Z;
		PointQuery.time = 0.0f;
		PointQuery.radius = (float)(Extent * UE_DOUBLE_SQRT_3);

		RTCPointQueryContext QueryContext;
		rtcInitPointQueryContext(&QueryContext);
		rtcPointQuery(AccelerationStructure->Scene, &PointQuery, &QueryContext, &UE::MeshPaintingToolset::Private::EmbreeSphereQueryFunction, &Query);
		return OutTriangles;
	}
#endif

	const uint32 NumTriangles = (uint32)(MeshIndices.Num() / 3);
	for (uint32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
	{
		UE::MeshPaintingToolset::Private::TestTriangle(Query, TriangleIndex);
	}
	return OutTriangles;
}

void FBaseMeshPaintComponentAdapter::FindTrianglesInSphere(const FVector& ComponentSpaceCenter, const double ComponentSpaceRadius, TArray<uint32>& InOutTriangles) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FBaseMeshPaintComponentAdapter::FindTrianglesInSphere);

	UE::MeshPaintingToolset::Private::FTriangleBoundsQuery Query;
	Query.Vertices = &MeshVertices;
	Query.Indices = &MeshIndices;
	Query.Center = ComponentSpaceCenter;
	Query.RadiusSquared = FMath::Square(ComponentSpaceRadius);
	Query.OutTriangles = &InOutTriangles;

#if USE_EMBREE
	if (AccelerationStructure.IsValid())
	{
		// Embree holds the positions as floats, so its sphere is a little larger. The test of each triangle is in doubles.
		RTCPointQuery PointQuery;
		PointQuery.x = (float)ComponentSpaceCenter.X;
		PointQuery.y = (float)ComponentSpaceCenter.Y;
		PointQuery.z = (float)ComponentSpaceCenter.Z;
		PointQuery.time = 0.0f;
		PointQuery.radius = (float)(ComponentSpaceRadius * 1.001);

		RTCPointQueryContext QueryContext;
		rtcInitPointQueryContext(&QueryContext);
		rtcPointQuery(AccelerationStructure->Scene, &PointQuery, &QueryContext, &UE::MeshPaintingToolset::Private::EmbreeTriangleBoundsQueryFunction, &Query);
		return;
	}
#endif

	const uint32 NumTriangles = (uint32)(MeshIndices.Num() / 3);
	for (uint32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
	{
		UE::MeshPaintingToolset::Private::TestTriangleBounds(Query, TriangleIndex);
	}
}

void FBaseMeshPaintComponentAdapter::GetInfluencedVertexIndices(const float ComponentSpaceSquaredBrushRadius, const FVector& ComponentSpaceBrushPosition, const FVector& ComponentSpaceCameraPosition, const bool bOnlyFrontFacing, TSet<int32> &InfluencedVertices) const
{
	// Get a list of (optionally front-facing) triangles that are within a reasonable distance to the brush
	const TArray<uint32> InfluencedTriangles = SphereIntersectTriangles(
		ComponentSpaceSquaredBrushRadius,
		ComponentSpaceBrushPosition,
		ComponentSpaceCameraPosition,
		bOnlyFrontFacing);

	// Make sure we're dealing with triangle lists
	const int32 NumIndexBufferIndices = MeshIndices.Num();
	check(NumIndexBufferIndices % 3 == 0);

	InfluencedVertices.Reserve(InfluencedTriangles.Num());
	for (const int32 InfluencedTriangle : InfluencedTriangles)
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FVector& VertexPosition = MeshVertices[MeshIndices[InfluencedTriangle * 3 + Index]];
			if ((VertexPosition - ComponentSpaceBrushPosition).SizeSquared() <= ComponentSpaceSquaredBrushRadius)
			{
				InfluencedVertices.Add(MeshIndices[InfluencedTriangle * 3 + Index]);
			}
		}
	}
}

void FBaseMeshPaintComponentAdapter::GetInfluencedVertexData(const float ComponentSpaceSquaredBrushRadius, const FVector& ComponentSpaceBrushPosition, const FVector& ComponentSpaceCameraPosition, const bool bOnlyFrontFacing, TArray<TPair<int32, FVector>>& OutData) const
{
	// Get a list of (optionally front-facing) triangles that are within a reasonable distance to the brush
	TArray<uint32> InfluencedTriangles = SphereIntersectTriangles(
		ComponentSpaceSquaredBrushRadius,
		ComponentSpaceBrushPosition,
		ComponentSpaceCameraPosition,
		bOnlyFrontFacing);

	// Make sure we're dealing with triangle lists
	const int32 NumIndexBufferIndices = MeshIndices.Num();
	check(NumIndexBufferIndices % 3 == 0);

	OutData.Reserve(InfluencedTriangles.Num() * 3);
	for(int32 InfluencedTriangle : InfluencedTriangles)
	{
		for(int32 Index = 0; Index < 3; ++Index)
		{
			const FVector& VertexPosition = MeshVertices[MeshIndices[InfluencedTriangle * 3 + Index]];
			if((VertexPosition - ComponentSpaceBrushPosition).SizeSquared() <= ComponentSpaceSquaredBrushRadius)
			{
				OutData.AddDefaulted();
				TPair<int32, FVector>& OutPair = OutData.Last();
				OutPair.Key = MeshIndices[InfluencedTriangle * 3 + Index];
				OutPair.Value = MeshVertices[OutPair.Key];
			}
		}
	}
}

TArray<FVector> FBaseMeshPaintComponentAdapter::SphereIntersectVertices(const float ComponentSpaceSquaredBrushRadius, const FVector& ComponentSpaceBrushPosition, const FVector& ComponentSpaceCameraPosition, const bool bOnlyFrontFacing) const
{
	// Get list of intersecting triangles with given sphere data
	const TArray<uint32> IntersectedTriangles = SphereIntersectTriangles(ComponentSpaceSquaredBrushRadius, ComponentSpaceBrushPosition, ComponentSpaceCameraPosition, bOnlyFrontFacing);
	// Get a list of unique vertices indexed by the influenced triangles
	TSet<int32> InfluencedVertices;
	InfluencedVertices.Reserve(IntersectedTriangles.Num());
	for (int32 IntersectedTriangle : IntersectedTriangles)
	{
		InfluencedVertices.Add(MeshIndices[IntersectedTriangle * 3 + 0]);
		InfluencedVertices.Add(MeshIndices[IntersectedTriangle * 3 + 1]);
		InfluencedVertices.Add(MeshIndices[IntersectedTriangle * 3 + 2]);
	}

	TArray<FVector> InRangeVertices;
	InRangeVertices.Empty(MeshVertices.Num());
	for (int32 VertexIndex : InfluencedVertices)
	{
		const FVector& Vertex = MeshVertices[VertexIndex];
		if (FVector::DistSquared(ComponentSpaceBrushPosition, Vertex) <= ComponentSpaceSquaredBrushRadius)
		{
			InRangeVertices.Add(Vertex);
		}
	}

	return InRangeVertices;
}

bool FBaseMeshPaintComponentAdapter::RayIntersectAdapter(UE::Geometry::FIndex3i& HitTriangle, FVector& HitPosition, const FVector Start, const FVector End) const
{
#if USE_EMBREE
	if (AccelerationStructure.IsValid())
	{
		const FVector Direction = (End - Start).GetSafeNormal();

		RTCRayHit RayHit;
		RayHit.ray.org_x = (float)Start.X;
		RayHit.ray.org_y = (float)Start.Y;
		RayHit.ray.org_z = (float)Start.Z;
		RayHit.ray.dir_x = (float)Direction.X;
		RayHit.ray.dir_y = (float)Direction.Y;
		RayHit.ray.dir_z = (float)Direction.Z;
		RayHit.ray.tnear = 0.0f;
		// Matches the AABB tree path, which ignores End and finds the nearest hit along the whole ray.
		RayHit.ray.tfar = UE_BIG_NUMBER;
		RayHit.ray.time = 0.0f;
		RayHit.ray.mask = 0xFFFFFFFF;
		RayHit.ray.id = 0;
		RayHit.ray.flags = 0;
		RayHit.hit.geomID = RTC_INVALID_GEOMETRY_ID;
		RayHit.hit.primID = RTC_INVALID_GEOMETRY_ID;
		RayHit.hit.instID[0] = RTC_INVALID_GEOMETRY_ID;

#if USE_EMBREE_MAJOR_VERSION >= 4
		rtcIntersect1(AccelerationStructure->Scene, &RayHit);
#else
		RTCIntersectContext Context;
		rtcInitIntersectContext(&Context);
		rtcIntersect1(AccelerationStructure->Scene, &Context, &RayHit);
#endif

		if (RayHit.hit.geomID == RTC_INVALID_GEOMETRY_ID)
		{
			return false;
		}

		const int32 TriangleIndex = (int32)RayHit.hit.primID;
		HitTriangle = UE::Geometry::FIndex3i(MeshIndices[TriangleIndex * 3 + 0], MeshIndices[TriangleIndex * 3 + 1], MeshIndices[TriangleIndex * 3 + 2]);
		HitPosition = Start + Direction * (double)RayHit.ray.tfar;
		return true;
	}
#endif

	const FRay3d Ray((FVector3d)Start, ((FVector3d)End - (FVector3d)Start).GetSafeNormal());
	double NearestT = TNumericLimits<double>::Max();
	int32 NearestTriangle = INDEX_NONE;
	const int32 NumTriangles = MeshIndices.Num() / 3;
	for (int32 TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
	{
		const UE::Geometry::FTriangle3d Triangle(
			(FVector3d)MeshVertices[MeshIndices[TriangleIndex * 3 + 0]],
			(FVector3d)MeshVertices[MeshIndices[TriangleIndex * 3 + 1]],
			(FVector3d)MeshVertices[MeshIndices[TriangleIndex * 3 + 2]]);
		UE::Geometry::FIntrRay3Triangle3d Intersection(Ray, Triangle);
		if (Intersection.Find() && Intersection.RayParameter < NearestT)
		{
			NearestT = Intersection.RayParameter;
			NearestTriangle = TriangleIndex;
		}
	}

	if (NearestTriangle == INDEX_NONE)
	{
		return false;
	}
	HitTriangle = UE::Geometry::FIndex3i(MeshIndices[NearestTriangle * 3 + 0], MeshIndices[NearestTriangle * 3 + 1], MeshIndices[NearestTriangle * 3 + 2]);
	HitPosition = (FVector)Ray.PointAt(NearestT);
	return true;
}
