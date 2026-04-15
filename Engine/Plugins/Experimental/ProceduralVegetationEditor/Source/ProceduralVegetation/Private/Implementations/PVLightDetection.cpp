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

void FPVLightDetection::BuildPVCollisionData(const TArray<FPVColliderParams>& Colliders, FPVColliderMeshData& MeshColliderData)
{
	for (auto& Collider : Colliders)
	{
		const UStaticMesh* ColliderMesh = Collider.Mesh.LoadSynchronous();
		if (!ColliderMesh)
		{
			continue;
		}

		if (ColliderMesh->GetRenderData() && ColliderMesh->GetRenderData()->LODResources.IsValidIndex(0))
		{
			const FStaticMeshLODResources& Lod= ColliderMesh->GetRenderData()->LODResources[0];

			FPVMeshTransformData TransformData = FPVMeshTransformData();
			TransformData.Transform = FMatrix44f(Collider.Transform.ToMatrixWithScale());
			TransformData.StartVertex = MeshColliderData.Vertices.Num();
			TransformData.StartIndex = MeshColliderData.Indices.Num();
		
			MeshColliderData.Vertices.Reserve(MeshColliderData.Vertices.Num() + Lod.GetNumVertices());
			MeshColliderData.Indices.Reserve(MeshColliderData.Indices.Num() + Lod.IndexBuffer.GetNumIndices());
		
			for (int i=0; i< Lod.GetNumVertices(); i++)
			{
				MeshColliderData.Vertices.Add(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(i));
			}

			for (int i=0; i< Lod.IndexBuffer.GetNumIndices(); i++)
			{
				MeshColliderData.Indices.Add(Lod.IndexBuffer.GetIndex(i));
			}

			TransformData.EndVertex = MeshColliderData.Vertices.Num();
			TransformData.EndIndex = MeshColliderData.Indices.Num();
			MeshColliderData.Transforms.Add(TransformData);
		}
	}
}

TArray<FPVPointLightVectorData> FPVLightDetection::ExecuteLightDetection(TArray<FPVCollisionData> CollisionData, TArray<FPVRaycastOrigin> RaycastOrigins, const FPVColliderMeshData& MeshColliderData)
{
	if (RaycastOrigins.Num() <= 0)
	{
		return TArray<FPVPointLightVectorData>();
	}
	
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

		FRDGBufferRef RDGVerticesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("Vertices"), sizeof(FVector3f),
			MeshColliderData.Vertices.Num(), MeshColliderData.Vertices.GetData(), sizeof(FVector3f)* MeshColliderData.Vertices.Num());

		FRDGBufferRef RDGIndicesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("Indices"), sizeof(uint32),
			MeshColliderData.Indices.Num(), MeshColliderData.Indices.GetData(), sizeof(uint32)* MeshColliderData.Indices.Num());

		FRDGBufferRef RDGTransformsBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("Transforms"), sizeof(FPVMeshTransformData),
			MeshColliderData.Transforms.Num(), MeshColliderData.Transforms.GetData(), sizeof(FPVMeshTransformData)* MeshColliderData.Transforms.Num());
			
		FRDGBufferRef RDGLightDetectionData = CreateStructuredBuffer(GraphBuilder, TEXT("LightDetectionData"), sizeof(FPVLightDetectionData),
			LightDetectionData.Num(), LightDetectionData.GetData(), sizeof(FPVLightDetectionData)* LightDetectionData.Num());

		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(RDGLightDetectionData), 0u);

		constexpr int MaxBounce = 3;
			
		FPVLightDetectionCS::FParameters* Params = GraphBuilder.AllocParameters<FPVLightDetectionCS::FParameters>();
		Params->NumCollisionData = CollisionData.Num();
		Params->MaxBounce = MaxBounce;
		Params->NumIndices = MeshColliderData.Indices.Num();
		Params->NumVertices = MeshColliderData.Vertices.Num();
		Params->NumMeshTransforms = MeshColliderData.Transforms.Num();
		Params->ColliderMeshVertices = GraphBuilder.CreateSRV(RDGVerticesBuffer);
		Params->ColliderMeshIndices = GraphBuilder.CreateSRV(RDGIndicesBuffer);
		Params->MeshTransforms = GraphBuilder.CreateSRV(RDGTransformsBuffer);
		Params->CollisionData = GraphBuilder.CreateSRV(RDGCollisionDataBuffer);
		Params->RaycastOrigins = GraphBuilder.CreateSRV(RDGRaycastOriginsBuffer);
		Params->Rays = GraphBuilder.CreateSRV(RDGRaysBuffer);
		Params->LightDetectionData = GraphBuilder.CreateUAV(RDGLightDetectionData);

		TShaderMapRef<FPVLightDetectionCS> LightDetectionCS(GetGlobalShaderMap(GMaxRHIFeatureLevel));

		//FIntVector DispatchCount(FMath::DivideAndRoundDown(CollisionData.Num(), 64),1,1);
		FIntVector DispatchCount(RaycastOrigins.Num(),1,1);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PVLightDetection"), LightDetectionCS, Params, DispatchCount);
			
		FRDGBufferRef RDGPointLightVectorData = CreateStructuredBuffer(GraphBuilder, TEXT("PointLightVectorData"), sizeof(FPVPointLightVectorData),
			PointLightVectorData.Num(), PointLightVectorData.GetData(), sizeof(FPVPointLightVectorData)* PointLightVectorData.Num());

		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(RDGPointLightVectorData), 0u);
			
		FPVLightVectorCalculationCS::FParameters* Params2 = GraphBuilder.AllocParameters<FPVLightVectorCalculationCS::FParameters>();
		Params2->MaxBounce = MaxBounce;
		Params2->NumRays = Rays.Num();
		Params2->LightDetectionData = GraphBuilder.CreateSRV(RDGLightDetectionData);
		Params2->Rays = GraphBuilder.CreateSRV(RDGRaysBuffer);
		Params2->PointLightVectorData = GraphBuilder.CreateUAV(RDGPointLightVectorData);
		TShaderMapRef<FPVLightVectorCalculationCS> LightVectorCalculationCS(GetGlobalShaderMap(GMaxRHIFeatureLevel));

		//FIntVector DispatchCount(FMath::DivideAndRoundDown(CollisionData.Num(), 64),1,1);
		FIntVector DispatchCount2(PointLightVectorData.Num(),1,1);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PVightVectorCalculation"), LightVectorCalculationCS, Params2, DispatchCount2);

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
