// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVLightDetection.h"

#include "MeshDescriptionAdapter.h"
#include "RenderingThread.h"
#include "Runtime/RHICore/Internal/RHICoreResourceCollection.h"
#include "PVLightDetectionCS.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "StaticMeshResources.h"
#include "Engine/StaticMesh.h"
#include "Nodes/PVObjectInteractionSettings.h"

IMPLEMENT_GLOBAL_SHADER(FPVLightDetectionCS, "/Plugins/Experimental/ProceduralVegetationEditor/PVLightDetectionCS.usf", "MainCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FPVLightVectorCalculationCS, "/Plugins/Experimental/ProceduralVegetationEditor/PVLightVectorCalculationCS.usf", "MainCS", SF_Compute);

TArray<FVector3f> FPVLightDetection::GetApicalRayArray()
{
	static TArray<FVector3f> ApicalRays =
	{
		{-2.84143e-8, -1.40031e-9, 1.0}, {0.234507, 0.114193, 0.982423}, {-0.305524, 0.0235983, 0.981009}, {0.00739088, 0.424973, 0.9323}, {-0.317116, -0.389863, 0.902587},
	   {0.149854, -0.528508, 0.90468}, {0.606845, -0.207917, 0.826982}, {-0.404097, 0.623729, 0.755625}, {0.492474, 0.354341, 0.808317}, {-0.639645, 0.0519751, 0.78914},
	   {-0.247094, -0.752495, 0.684462}, {0.652055, 0.594714, 0.566125}, {0.351819, 0.797601, 0.573025}, {0.00147185, 0.785973, 0.65508}, {-0.74921, 0.497099, 0.557625},
	   {-0.751355, -0.365035, 0.603212}, {0.418768, -0.713289, 0.617841}, {0.872889, 0.252431, 0.502171}, {-0.966985, 0.0907287, 0.355526}, {0.785918, -0.456201, 0.45183},
	   {0.929777, -0.0727426, 0.430619}, {-0.0424619, 1.04075, 0.173671}, {-0.476119, 0.894721, 0.255286}, {-0.879871, -0.41078, 0.308392}, {-0.588844, -0.814759, 0.268149},
	   {-0.287579, -0.953623, 0.272879}, {0.122043, -0.998882, 0.265045}, {0.605764, -0.800053, 0.239487}, {0.746444, 0.739372, 0.107898}, {0.959235, -0.418556, 0.048922},
	   {1.00368, 0.129782, 0.0646386}, {0.499379, 0.930634, -0.123444}, {-0.861201, 0.57548, 0.0203667}, {-1.02923, -0.156867, -0.00512988}, {-0.821102, -0.645414, -0.0101089},
	   {-1.00156, 0.242109, -0.203205}, {0.898769, 0.422095, -0.253771}, {0.125841, 0.985105, -0.286825}, {-0.486041, 0.889624, -0.130751}, {-0.397868, -0.926287, -0.270558},
	   {-0.0784483, -0.996366, -0.318154}, {0.306366, -0.951752, -0.254201}, {0.67136, -0.753999, -0.231252}, {1.00567, 0.0428265, -0.250912}, {-0.932872, -0.156542, -0.435971},
	   {-0.38234, 0.865618, -0.443661}, {0.600538, 0.66739, -0.545646}, {-0.720414, 0.550412, -0.481888}, {-0.728051, -0.599793, -0.384338}, {0.806914, -0.378309, -0.554144},
	   {0.767476, 0.163515, -0.659601}, {0.0763147, 0.694541, -0.801055}, {-0.612633, 0.339384, -0.774136}, {-0.589258, -0.46293, -0.71389}, {-0.315536, -0.675672, -0.733484},
	   {0.29348, -0.697025, -0.714709}, {0.483263, 0.290497, -0.903892}, {-0.228362, 0.626725, -0.766045}, {-0.582414, -0.0466, -0.885318}, {0.204627, -0.49566, -0.873935},
	   {0.337001, -0.219798, -0.948781}, {-0.19544, -0.260404, -0.979539}, {-0.10889, 0.227743, -0.987461}, {1.52086e-7, 1.37666e-8, -1.0}
	};

	return ApicalRays;
}

TArray<FPVCollisionData> FPVLightDetection::BuildPVCollisionDataSkeleton(const UPVGrowerData* Skeleton)
{
	TArray<FPVCollisionData> CollisionData;

	for (auto Primitive : Skeleton->Primitives)
	{
		for (int i = 0 ; i < Primitive->BranchBuds.Num() -1; i++)
		{
			auto Point = Skeleton->GetPoint(Primitive->BranchBuds[i]);
			auto Point2 = Skeleton->GetPoint(Primitive->BranchBuds[i + 1]);

			FPVCollisionData Data;
			Data.Type = 1;
			Data.ApicalRay = 1;
			Data.PointNumber = Point->Bud.BudNumber;
			Data.BranchNumber = Primitive->BranchNumber;
			Data.Position = FVector3f(Point->Position) * 100;
			FVector3f Position2 = FVector3f(Point2->Position) * 100;
			Data.Direction = (Position2 - Data.Position).GetSafeNormal();
			Data.Extents = FVector3f(Point->Bud.LateralMeristem.LateralMeristem * 100, (Position2 - Data.Position).Length(), 0);
			CollisionData.Add(Data);
		}
	}

	return CollisionData;
}

TArray<FPVRaycastOrigin> FPVLightDetection::BuildPVRayOriginData(const UPVGrowerData* Skeleton)
{
	TArray<FPVRaycastOrigin> RayOriginData;
	//for (auto Point : Skeleton->Points)
	for (auto Primitive : Skeleton->Primitives)
	{
		for (int i = 0 ; i < Primitive->BranchBuds.Num(); i++)
		{
			auto Point = Skeleton->GetPoint(Primitive->BranchBuds[i]);

			FPVRaycastOrigin RaycastOrigin;
			RaycastOrigin.PointNumber = Point->Bud.BudNumber;
			RaycastOrigin.BranchNumber = Primitive->BranchNumber;
			RaycastOrigin.Position = FVector3f(Point->Position) * 100;
			RayOriginData.Add(RaycastOrigin);
		}
	}

	return RayOriginData;
}

void FPVLightDetection::BuildLeafMeshGeometry(const UStaticMesh* Mesh, FPVLeafMeshGeometry& OutGeometry)
{
	OutGeometry.Reset();
	if (!Mesh) return;
	if (!Mesh->GetRenderData() || !Mesh->GetRenderData()->LODResources.IsValidIndex(0)) return;

	const FStaticMeshLODResources& Lod = Mesh->GetRenderData()->LODResources[0];
	const int32 NumVerts   = Lod.GetNumVertices();
	const int32 NumIndices = Lod.IndexBuffer.GetNumIndices();

	OutGeometry.Vertices.Reserve(NumVerts);
	OutGeometry.Indices.Reserve(NumIndices);

	FVector3f ObjMin( TNumericLimits<float>::Max(),  TNumericLimits<float>::Max(),  TNumericLimits<float>::Max());
	FVector3f ObjMax(-TNumericLimits<float>::Max(), -TNumericLimits<float>::Max(), -TNumericLimits<float>::Max());

	for (int32 i = 0; i < NumVerts; ++i)
	{
		const FVector3f V = Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(i);
		OutGeometry.Vertices.Add(V);
		ObjMin.X = FMath::Min(ObjMin.X, V.X); ObjMin.Y = FMath::Min(ObjMin.Y, V.Y); ObjMin.Z = FMath::Min(ObjMin.Z, V.Z);
		ObjMax.X = FMath::Max(ObjMax.X, V.X); ObjMax.Y = FMath::Max(ObjMax.Y, V.Y); ObjMax.Z = FMath::Max(ObjMax.Z, V.Z);
	}

	for (int32 i = 0; i < NumIndices; ++i)
	{
		OutGeometry.Indices.Add(Lod.IndexBuffer.GetIndex(i));
	}

	OutGeometry.ObjMin = ObjMin;
	OutGeometry.ObjMax = ObjMax;
}

void FPVLightDetection::BuildPVLeafInstanceData(const FPVLeafMeshGeometry& LeafGeometry, const TArray<FPVLeafTransform>& LeafTransforms, FPVColliderMeshData& OutMeshColliderData)
{
	if (!LeafGeometry.IsValid() || LeafTransforms.Num() == 0)
		return;

	FPVMeshGeometryRange LeafGeomRange;
	LeafGeomRange.StartVertex = OutMeshColliderData.Vertices.Num();
	LeafGeomRange.StartIndex  = OutMeshColliderData.Indices.Num();
	OutMeshColliderData.Vertices.Append(LeafGeometry.Vertices);
	OutMeshColliderData.Indices.Append(LeafGeometry.Indices);
	LeafGeomRange.EndVertex = OutMeshColliderData.Vertices.Num();
	LeafGeomRange.EndIndex  = OutMeshColliderData.Indices.Num();
	const int32 LeafGeomIndex = OutMeshColliderData.Geometries.Add(LeafGeomRange);

	const FVector3f ObjMin = LeafGeometry.ObjMin;
	const FVector3f ObjMax = LeafGeometry.ObjMax;

	const FVector3f ObjCorners[8] = {
		{ObjMin.X, ObjMin.Y, ObjMin.Z}, {ObjMax.X, ObjMin.Y, ObjMin.Z},
		{ObjMin.X, ObjMax.Y, ObjMin.Z}, {ObjMax.X, ObjMax.Y, ObjMin.Z},
		{ObjMin.X, ObjMin.Y, ObjMax.Z}, {ObjMax.X, ObjMin.Y, ObjMax.Z},
		{ObjMin.X, ObjMax.Y, ObjMax.Z}, {ObjMax.X, ObjMax.Y, ObjMax.Z},
	};

	for (const FPVLeafTransform& Leaf : LeafTransforms)
	{
		const FMatrix44f M(Leaf.Transform.ToMatrixWithScale());

		FVector3f WMin( TNumericLimits<float>::Max(),  TNumericLimits<float>::Max(),  TNumericLimits<float>::Max());
		FVector3f WMax(-TNumericLimits<float>::Max(), -TNumericLimits<float>::Max(), -TNumericLimits<float>::Max());
		for (const FVector3f& C : ObjCorners)
		{
			const FVector3f W = M.TransformPosition(C);
			WMin.X = FMath::Min(WMin.X, W.X); WMin.Y = FMath::Min(WMin.Y, W.Y); WMin.Z = FMath::Min(WMin.Z, W.Z);
			WMax.X = FMath::Max(WMax.X, W.X); WMax.Y = FMath::Max(WMax.Y, W.Y); WMax.Z = FMath::Max(WMax.Z, W.Z);
		}

		FPVLeafMeshInstanceData Instance;
		Instance.Transform     = M;
		Instance.AABBMin       = FVector4f(WMin.X, WMin.Y, WMin.Z, 0.f);
		Instance.AABBMax       = FVector4f(WMax.X, WMax.Y, WMax.Z, 0.f);
		Instance.GeometryIndex = LeafGeomIndex;
		Instance.BranchNumber  = Leaf.BranchNumber;
		Instance._Pad[0] = Instance._Pad[1] = 0;
		OutMeshColliderData.LeafInstances.Add(Instance);
	}
}

void FPVLightDetection::BuildPVCollisionData(const TArray<FPVColliderParams>& Colliders, FPVColliderMeshData& MeshColliderData)
{
	// Cache entry used to deduplicate geometry across instances of the same UStaticMesh
	struct FGeometryCacheEntry
	{
		int32     GeometryIndex;
		FVector3f ObjMin;
		FVector3f ObjMax;
	};
	TMap<const UStaticMesh*, FGeometryCacheEntry> GeometryCache;

	for (const FPVColliderParams& Collider : Colliders)
	{
		const UStaticMesh* ColliderMesh = Collider.Mesh.LoadSynchronous();
		if (!ColliderMesh) continue;
		if (!ColliderMesh->GetRenderData() || !ColliderMesh->GetRenderData()->LODResources.IsValidIndex(0)) continue;

		const FStaticMeshLODResources& Lod = ColliderMesh->GetRenderData()->LODResources[0];

		// Find or register shared geometry for this unique mesh
		FGeometryCacheEntry* CacheEntry = GeometryCache.Find(ColliderMesh);
		if (!CacheEntry)
		{
			const int32 NumVerts   = Lod.GetNumVertices();
			const int32 NumIndices = Lod.IndexBuffer.GetNumIndices();

			FPVMeshGeometryRange GeomRange;
			GeomRange.StartVertex = MeshColliderData.Vertices.Num();
			GeomRange.StartIndex  = MeshColliderData.Indices.Num();

			MeshColliderData.Vertices.Reserve(MeshColliderData.Vertices.Num() + NumVerts);
			MeshColliderData.Indices.Reserve(MeshColliderData.Indices.Num()   + NumIndices);

			FVector3f ObjMin( TNumericLimits<float>::Max(),  TNumericLimits<float>::Max(),  TNumericLimits<float>::Max());
			FVector3f ObjMax(-TNumericLimits<float>::Max(), -TNumericLimits<float>::Max(), -TNumericLimits<float>::Max());

			for (int32 i = 0; i < NumVerts; ++i)
			{
				const FVector3f V = Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(i);
				MeshColliderData.Vertices.Add(V);
				ObjMin.X = FMath::Min(ObjMin.X, V.X);
				ObjMin.Y = FMath::Min(ObjMin.Y, V.Y);
				ObjMin.Z = FMath::Min(ObjMin.Z, V.Z);
				ObjMax.X = FMath::Max(ObjMax.X, V.X);
				ObjMax.Y = FMath::Max(ObjMax.Y, V.Y);
				ObjMax.Z = FMath::Max(ObjMax.Z, V.Z);
			}

			for (int32 i = 0; i < NumIndices; ++i)
			{
				MeshColliderData.Indices.Add(Lod.IndexBuffer.GetIndex(i));
			}

			GeomRange.EndVertex = MeshColliderData.Vertices.Num();
			GeomRange.EndIndex  = MeshColliderData.Indices.Num();

			FGeometryCacheEntry NewEntry;
			NewEntry.GeometryIndex = MeshColliderData.Geometries.Add(GeomRange);
			NewEntry.ObjMin        = ObjMin;
			NewEntry.ObjMax        = ObjMax;
			CacheEntry = &GeometryCache.Add(ColliderMesh, NewEntry);
		}

		// Build world-space AABB by transforming all 8 corners of the object-space AABB
		const FMatrix44f  M(Collider.Transform.ToMatrixWithScale());
		const FVector3f   ObjMin = CacheEntry->ObjMin;
		const FVector3f   ObjMax = CacheEntry->ObjMax;

		const FVector3f ObjCorners[8] = {
			{ObjMin.X, ObjMin.Y, ObjMin.Z}, {ObjMax.X, ObjMin.Y, ObjMin.Z},
			{ObjMin.X, ObjMax.Y, ObjMin.Z}, {ObjMax.X, ObjMax.Y, ObjMin.Z},
			{ObjMin.X, ObjMin.Y, ObjMax.Z}, {ObjMax.X, ObjMin.Y, ObjMax.Z},
			{ObjMin.X, ObjMax.Y, ObjMax.Z}, {ObjMax.X, ObjMax.Y, ObjMax.Z},
		};

		FVector3f WMin( TNumericLimits<float>::Max(),  TNumericLimits<float>::Max(),  TNumericLimits<float>::Max());
		FVector3f WMax(-TNumericLimits<float>::Max(), -TNumericLimits<float>::Max(), -TNumericLimits<float>::Max());

		for (const FVector3f& Corner : ObjCorners)
		{
			const FVector3f W = M.TransformPosition(Corner);
			WMin.X = FMath::Min(WMin.X, W.X);
			WMin.Y = FMath::Min(WMin.Y, W.Y);
			WMin.Z = FMath::Min(WMin.Z, W.Z);
			WMax.X = FMath::Max(WMax.X, W.X);
			WMax.Y = FMath::Max(WMax.Y, W.Y);
			WMax.Z = FMath::Max(WMax.Z, W.Z);
		}

		FPVMeshInstanceData Instance;
		Instance.Transform     = M;
		Instance.AABBMin       = FVector4f(WMin.X, WMin.Y, WMin.Z, 0.0f);
		Instance.AABBMax       = FVector4f(WMax.X, WMax.Y, WMax.Z, 0.0f);
		Instance.GeometryIndex = CacheEntry->GeometryIndex;
		Instance._Pad[0]       = 0;
		Instance._Pad[1]       = 0;
		Instance._Pad[2]       = 0;
		MeshColliderData.Instances.Add(Instance);
	}
}

TArray<FPVPointLightVectorData> FPVLightDetection::ExecuteLightDetection(TArray<FPVCollisionData> CollisionData, TArray<FPVRaycastOrigin> RaycastOrigins, const FPVColliderMeshData& MeshColliderData)
{
	if (RaycastOrigins.Num() <= 0)
	{
		return TArray<FPVPointLightVectorData>();
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(PV::LightDetection::ExecuteLightDetection);

	TArray<FVector3f> Rays = GetApicalRayArray();

	TArray<FPVLightDetectionData> LightDetectionData;
	LightDetectionData.Init({0,0, FVector3f(), 0, 0, 0},RaycastOrigins.Num() * 64);

	TArray<FPVPointLightVectorData> PointLightVectorData;
	PointLightVectorData.Init({0,0, FVector3f(), FVector3f()},RaycastOrigins.Num());

	FEvent* Signal = FGenericPlatformProcess::GetSynchEventFromPool(true);

	ENQUEUE_RENDER_COMMAND(RunNeuralNetwork)
	([ &CollisionData, Signal, &LightDetectionData, &Rays , &RaycastOrigins, &PointLightVectorData, &MeshColliderData](FRHICommandListImmediate& RHICmdList){

		FRDGBuilder GraphBuilder(RHICmdList);

		FRDGBufferRef RDGCollisionDataBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("CollisionData"), sizeof(FPVCollisionData),
			CollisionData.Num(), CollisionData.GetData(), sizeof(FPVCollisionData)* CollisionData.Num());

		FRDGBufferRef RDGRaycastOriginsBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("PointData"), sizeof(FPVRaycastOrigin),
			RaycastOrigins.Num(), RaycastOrigins.GetData(), sizeof(FPVRaycastOrigin)* RaycastOrigins.Num());

		FRDGBufferRef RDGRaysBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("Rays"), sizeof(FVector3f),
			Rays.Num(), Rays.GetData(), sizeof(FVector3f)* Rays.Num());

		// Vertex and index buffers — provide a 1-element dummy when no external meshes are present
		static const FVector3f             DummyVertex(0.0f, 0.0f, 0.0f);
		static const uint32                DummyIndex        = 0u;
		static const FPVMeshGeometryRange  DummyGeomRange    = {};
		static const FPVMeshInstanceData   DummyInstance     = { FMatrix44f(ForceInit), FVector4f(ForceInit), FVector4f(ForceInit), 0, {0, 0, 0} };
		static const FPVLeafMeshInstanceData DummyLeafInstance = { FMatrix44f(ForceInit), FVector4f(ForceInit), FVector4f(ForceInit), 0, 0, {0, 0} };

		FRDGBufferRef RDGVerticesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("Vertices"), sizeof(FVector3f),
			FMath::Max(MeshColliderData.Vertices.Num(), 1),
			MeshColliderData.Vertices.Num() > 0 ? MeshColliderData.Vertices.GetData() : &DummyVertex,
			sizeof(FVector3f) * FMath::Max(MeshColliderData.Vertices.Num(), 1));

		FRDGBufferRef RDGIndicesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("Indices"), sizeof(uint32),
			FMath::Max(MeshColliderData.Indices.Num(), 1),
			MeshColliderData.Indices.Num() > 0 ? MeshColliderData.Indices.GetData() : &DummyIndex,
			sizeof(uint32) * FMath::Max(MeshColliderData.Indices.Num(), 1));

		FRDGBufferRef RDGGeometriesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshGeometries"), sizeof(FPVMeshGeometryRange),
			FMath::Max(MeshColliderData.Geometries.Num(), 1),
			MeshColliderData.Geometries.Num() > 0 ? MeshColliderData.Geometries.GetData() : &DummyGeomRange,
			sizeof(FPVMeshGeometryRange) * FMath::Max(MeshColliderData.Geometries.Num(), 1));

		FRDGBufferRef RDGInstancesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MeshInstances"), sizeof(FPVMeshInstanceData),
			FMath::Max(MeshColliderData.Instances.Num(), 1),
			MeshColliderData.Instances.Num() > 0 ? MeshColliderData.Instances.GetData() : &DummyInstance,
			sizeof(FPVMeshInstanceData) * FMath::Max(MeshColliderData.Instances.Num(), 1));

		FRDGBufferRef RDGLeafInstancesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("LeafInstances"), sizeof(FPVLeafMeshInstanceData),
			FMath::Max(MeshColliderData.LeafInstances.Num(), 1),
			MeshColliderData.LeafInstances.Num() > 0 ? MeshColliderData.LeafInstances.GetData() : &DummyLeafInstance,
			sizeof(FPVLeafMeshInstanceData) * FMath::Max(MeshColliderData.LeafInstances.Num(), 1));

		FRDGBufferRef RDGLightDetectionData = CreateStructuredBuffer(GraphBuilder, TEXT("LightDetectionData"), sizeof(FPVLightDetectionData),
			LightDetectionData.Num(), LightDetectionData.GetData(), sizeof(FPVLightDetectionData)* LightDetectionData.Num());

		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(RDGLightDetectionData), 0u);

		constexpr int MaxBounce = 3;

		// Pass 1: fire 64 rays per skeleton point
		FPVLightDetectionCS::FParameters* Params = GraphBuilder.AllocParameters<FPVLightDetectionCS::FParameters>();
		Params->NumCollisionData     = CollisionData.Num();
		Params->MaxBounce            = MaxBounce;
		Params->NumRaycastOrigins    = RaycastOrigins.Num();
		Params->NumInstances         = MeshColliderData.Instances.Num();
		Params->NumGeometries        = MeshColliderData.Geometries.Num();
		Params->NumLeafInstances     = MeshColliderData.LeafInstances.Num();
		Params->CollisionData        = GraphBuilder.CreateSRV(RDGCollisionDataBuffer);
		Params->RaycastOrigins       = GraphBuilder.CreateSRV(RDGRaycastOriginsBuffer);
		Params->Rays                 = GraphBuilder.CreateSRV(RDGRaysBuffer);
		Params->ColliderMeshVertices = GraphBuilder.CreateSRV(RDGVerticesBuffer);
		Params->ColliderMeshIndices  = GraphBuilder.CreateSRV(RDGIndicesBuffer);
		Params->MeshGeometries       = GraphBuilder.CreateSRV(RDGGeometriesBuffer);
		Params->MeshInstances        = GraphBuilder.CreateSRV(RDGInstancesBuffer);
		Params->LeafInstances        = GraphBuilder.CreateSRV(RDGLeafInstancesBuffer);
		Params->LightDetectionData   = GraphBuilder.CreateUAV(RDGLightDetectionData);

		TShaderMapRef<FPVLightDetectionCS> LightDetectionCS(GetGlobalShaderMap(GMaxRHIShaderPlatform));

		// 2D dispatch: one group of 64 threads per skeleton point, capped to avoid D3D12 X-dim limit
		const int32 NumPoints  = RaycastOrigins.Num();
		const int32 DispatchX  = FMath::Min(NumPoints, 65535);
		const int32 DispatchY  = FMath::DivideAndRoundUp(NumPoints, 65535);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PVLightDetection"), LightDetectionCS, Params, FIntVector(DispatchX, DispatchY, 1));

		// Pass 2: collapse 64 ray results per point into a single light vector
		FRDGBufferRef RDGPointLightVectorData = CreateStructuredBuffer(GraphBuilder, TEXT("PointLightVectorData"), sizeof(FPVPointLightVectorData),
			PointLightVectorData.Num(), PointLightVectorData.GetData(), sizeof(FPVPointLightVectorData)* PointLightVectorData.Num());

		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(RDGPointLightVectorData), 0u);

		FPVLightVectorCalculationCS::FParameters* Params2 = GraphBuilder.AllocParameters<FPVLightVectorCalculationCS::FParameters>();
		Params2->MaxBounce            = MaxBounce;
		Params2->NumRays              = Rays.Num();
		Params2->NumPoints            = NumPoints;
		Params2->LightDetectionData   = GraphBuilder.CreateSRV(RDGLightDetectionData);
		Params2->Rays                 = GraphBuilder.CreateSRV(RDGRaysBuffer);
		Params2->PointLightVectorData = GraphBuilder.CreateUAV(RDGPointLightVectorData);

		TShaderMapRef<FPVLightVectorCalculationCS> LightVectorCalculationCS(GetGlobalShaderMap(GMaxRHIShaderPlatform));

		// Same 2D dispatch — one thread per skeleton point
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PVLightVectorCalculation"), LightVectorCalculationCS, Params2, FIntVector(DispatchX, DispatchY, 1));

		FRHIGPUBufferReadback* Readback = new FRHIGPUBufferReadback(TEXT("ReadBackPointLightVectorData"));
		AddEnqueueCopyPass(GraphBuilder, Readback, RDGPointLightVectorData, sizeof(FPVPointLightVectorData)* PointLightVectorData.Num());

		GraphBuilder.Execute();
		RHICmdList.SubmitAndBlockUntilGPUIdle();

		Readback->Wait(RHICmdList, RHICmdList.GetGPUMask());

		const FPVPointLightVectorData* Src = static_cast<FPVPointLightVectorData*>(Readback->Lock(sizeof(FPVPointLightVectorData) * PointLightVectorData.Num()));
		FMemory::Memcpy(PointLightVectorData.GetData(), Src, sizeof(FPVPointLightVectorData) * PointLightVectorData.Num());

		Readback->Unlock();

		delete Readback;

		Signal->Trigger();
	});

	Signal->Wait();
	FPlatformProcess::ReturnSynchEventToPool(Signal);

	//PrintLightDetectionData(LightDetectionData);
	//PrintPointLightVectorData(PointLightVectorData);

	return PointLightVectorData;
}

void FPVLightDetection::PrintLightDetectionData(TArray<FPVLightDetectionData> LightDetectionData)
{
	for (auto Data : LightDetectionData)
	{
		UE_LOGF(LogTemp, Log, "LightDetectionData PointNumber %i RayNumber %i Hits %i Direction %ls FaliureType %i Light Value %f", Data.PointNumber, Data.RayNumber, Data.Hits, *Data.Direction.ToString(), Data.FaliureType, Data.LightValue);
	}
}

void FPVLightDetection::PrintPointLightVectorData(TArray<FPVPointLightVectorData> PointLightVectorData)
{
	for (auto Data : PointLightVectorData)
	{
		UE_LOGF(LogTemp, Log, "PointLightVectorData PointNumber %i LightAvailable %f OptimalDirection %ls SubOptimalDirection %ls", Data.PointNumber, Data.LightAvailable, *Data.LightOptimalDirection.ToString(), *Data.LightSubOptimalDirection.ToString());
	}
}
