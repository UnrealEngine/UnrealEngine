// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkinnedGeometryShaderParameters.h"
#include "Skinning/SkinnedGeometryReadback.h"
#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheScheduler.h"
#include "Skinning/SkinningSceneExtension.h"
#include "RenderUtils.h"
#include "ScenePrivate.h"
#include "SkeletalMeshDeformerHelpers.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"
#include "SystemTextures.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#if !UE_BUILD_SHIPPING
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"
#endif

namespace UE::SkinnedGeometry::Private
{
	struct FCacheViews
	{
		FRDGBufferSRVRef Vertices = nullptr;
		FRDGBufferSRVRef States = nullptr;
		uint32 NumInstanceStates = 0;
	};

	struct FDefaultViews
	{
		FRDGBufferSRVRef ByteAddress = nullptr;
		FRDGBufferSRVRef Positions = nullptr;
		FRDGBufferSRVRef Tangents = nullptr;
	};
}

RDG_REGISTER_BLACKBOARD_STRUCT(UE::SkinnedGeometry::Private::FCacheViews);
RDG_REGISTER_BLACKBOARD_STRUCT(UE::SkinnedGeometry::Private::FDefaultViews);

FSkinnedGeometry FSkinningSceneExtension::GetSkinnedGeometry(FRDGBuilder& GraphBuilder, const FSkeletalMeshObject& MeshObject)
{
	const int32 LODIndex = MeshObject.GetLOD();
	const FSkeletalMeshObject::FSkinningSceneExtensionPrivateData& PrivateData = MeshObject.SkinningSceneExtensionPrivateData;
	FHeaderData* HeaderData = nullptr;
	int32 PrimitiveIndex = INDEX_NONE;
	const bool bIsRegistered = GetHeaderFromMeshObject(&MeshObject, HeaderData, PrimitiveIndex);
	if (bIsRegistered && HeaderData->bIsInstanced)
	{
		return {};
	}

	const bool bIsCacheLOD = bIsRegistered
		&& SkinningCacheScheduler
		&& PrivateData.IsSkinningCacheEligible(ESkinningCacheEligibility::Raster)
		&& PrivateData.IsRasterCacheLOD(LODIndex);

	if (bIsCacheLOD)
	{
		ensureMsgf(!SkinningCacheScheduler->IsDispatchPending(GraphBuilder), TEXT("Skinning cache: skinned geometry was requested before this graph dispatched the cache."));
		UE::SkinningCache::GetPlanTask(GraphBuilder).Wait();
	}

	const FSkinningCache* Cache = bIsCacheLOD ? &SkinningCacheScheduler->GetCache() : nullptr;
	const bool bIsCacheServed = Cache != nullptr && Cache->IsRasterFromCache(PrimitiveIndex);
	if (!bIsCacheServed)
	{
		return FSkeletalMeshDeformerHelpers::GetSkinnedGeometry(GraphBuilder, &MeshObject);
	}

	using UE::SkinnedGeometry::Private::FCacheViews;

	const FCacheViews* CacheViews = GraphBuilder.Blackboard.Get<FCacheViews>();
	if (!CacheViews)
	{
		FRDGBufferRef Vertices = Cache->RegisterVertexBuffer(GraphBuilder);
		const FSkinningCacheInstances::FStateBuffers States = Cache->GetInstances().GetStateBuffers(GraphBuilder);
		if (!Vertices || !States.InstanceStates)
		{
			return {};
		}

		CacheViews = &GraphBuilder.Blackboard.Create<FCacheViews>(FCacheViews
		{
			  .Vertices = GraphBuilder.CreateSRV(Vertices)
			, .States = States.InstanceStates
			, .NumInstanceStates = States.NumInstanceStates
		});
	}

	const FStaticMeshVertexBuffer& VertexBuffer = MeshObject.GetSkeletalMeshRenderData().LODRenderData[LODIndex].StaticVertexBuffers.StaticMeshVertexBuffer;
	const bool bHasHighPrecisionTangents = VertexBuffer.GetUseHighPrecisionTangentBasis();
	const uint32 NumPoseBytes = UE::SkinningCache::GetNumPoseBytes(VertexBuffer.GetNumVertices(), bHasHighPrecisionTangents);

	FSkinnedGeometry Geometry;
	Geometry.Vertices = CacheViews->Vertices;
	Geometry.States = CacheViews->States;
	Geometry.InstanceId = uint32(HeaderData->PrimitiveSceneInfo->GetInstanceSceneDataOffset());
	Geometry.VertexFactoryFlags = UE::HLSL::PackSkinningCacheVertexFactoryFlags(NumPoseBytes, bHasHighPrecisionTangents);
	Geometry.NumInstanceStates = CacheViews->NumInstanceStates;
	Geometry.LODIndex = LODIndex;
	Geometry.Source = FSkinnedGeometry::ESource::SkinningCache;
	return Geometry;
}

namespace UE::SkinnedGeometry
{
	FShaderParameters GetShaderParameters(FRDGBuilder& GraphBuilder, const FSkinnedGeometry& Geometry)
	{
		using UE::SkinnedGeometry::Private::FDefaultViews;

		const FDefaultViews* Defaults = GraphBuilder.Blackboard.Get<FDefaultViews>();
		if (!Defaults)
		{
			Defaults = &GraphBuilder.Blackboard.Create<FDefaultViews>(FDefaultViews
			{
				  .ByteAddress = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultByteAddressBuffer(GraphBuilder, 4u))
				, .Positions = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultBuffer(GraphBuilder, sizeof(float)), PF_R32_FLOAT)
				, .Tangents = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultBuffer(GraphBuilder, sizeof(FPackedRGBA16N)), PF_R16G16B16A16_SNORM)
			});
		}

		FShaderParameters Parameters;
		Parameters.SkinnedGeometryVertices = Geometry.Vertices ? Geometry.Vertices : Defaults->ByteAddress;
		Parameters.SkinnedGeometryStates = Geometry.States ? Geometry.States : Defaults->ByteAddress;
		Parameters.SkinnedGeometryPositions = Geometry.Positions ? Geometry.Positions : Defaults->Positions;
		Parameters.SkinnedGeometryPreviousPositions = Geometry.PreviousPositions ? Geometry.PreviousPositions : Defaults->Positions;
		Parameters.SkinnedGeometryTangents = Geometry.Tangents ? Geometry.Tangents : Defaults->Tangents;
		Parameters.SkinnedGeometrySource = uint32(Geometry.Source);
		Parameters.SkinnedGeometryInstanceId = Geometry.InstanceId;
		Parameters.SkinnedGeometryLODIndex = uint32(Geometry.LODIndex);
		Parameters.SkinnedGeometryVertexFactoryFlags = Geometry.VertexFactoryFlags;
		Parameters.SkinnedGeometryNumInstanceStates = Geometry.NumInstanceStates;
		Parameters.SkinnedGeometryHasTangents = Geometry.HasTangents() ? 1u : 0u;
		return Parameters;
	}
}

#if !UE_BUILD_SHIPPING

class FReadSkinnedGeometryCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FReadSkinnedGeometryCS);
	SHADER_USE_PARAMETER_STRUCT(FReadSkinnedGeometryCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(UE::SkinnedGeometry::FShaderParameters, SkinnedGeometry)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float>, Output)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 ThreadGroupSize = 64;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5) || UE::SkinningCache::IsEnabled(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		OutEnvironment.SetDefine(TEXT("NUM_READ_FLOATS_PER_VERTEX"), UE::SkinnedGeometry::NumReadFloatsPerVertex);
	}
};

IMPLEMENT_GLOBAL_SHADER(FReadSkinnedGeometryCS, "/Engine/Private/Skinning/SkinnedGeometryRead.usf", "ReadSkinnedGeometryCS", SF_Compute);

namespace UE::SkinnedGeometry
{
	FRDGBufferRef AddReadPass(FRDGBuilder& GraphBuilder, const FSkinnedGeometry& Geometry, uint32 NumVertices)
	{
		const uint32 NumOutputFloats = NumVertices * NumReadFloatsPerVertex;
		FRDGBufferDesc OutputDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(float), NumOutputFloats);
		OutputDesc.Usage |= EBufferUsageFlags::SourceCopy;
		FRDGBufferRef Output = GraphBuilder.CreateBuffer(OutputDesc, TEXT("SkinnedGeometry.Read"));
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Output), 0u);

		FReadSkinnedGeometryCS::FParameters* Parameters = GraphBuilder.AllocParameters<FReadSkinnedGeometryCS::FParameters>();
		Parameters->SkinnedGeometry = GetShaderParameters(GraphBuilder, Geometry);
		Parameters->NumVertices = NumVertices;
		Parameters->Output = GraphBuilder.CreateUAV(Output);

		TShaderMapRef<FReadSkinnedGeometryCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		const FIntVector GroupCount = FComputeShaderUtils::GetGroupCountWrapped(int32(NumVertices), int32(FReadSkinnedGeometryCS::ThreadGroupSize));
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("SkinnedGeometry.Read (%u vertices)", NumVertices), Shader, Parameters, GroupCount);
		return Output;
	}

	void FReadbacks::Request(const FSkeletalMeshObject* MeshObject, TFunction<void(FReadback&&)>&& OnReadback)
	{
		Requests.Add({ .OnReadback = MoveTemp(OnReadback), .MeshObject = MeshObject });
	}

	void FReadbacks::Update(FRDGBuilder& GraphBuilder, TFunctionRef<FSkinnedGeometry(const FSkeletalMeshObject*)> GetGeometry)
	{
		for (int32 PendingIndex = Pending.Num() - 1; PendingIndex >= 0; --PendingIndex)
		{
			FPending& Readback = Pending[PendingIndex];
			if (!Readback.GPUReadback->IsReady())
			{
				continue;
			}

			const uint32 NumBytes = Readback.NumVertices * NumReadFloatsPerVertex * sizeof(float);
			const float* Data = static_cast<const float*>(Readback.GPUReadback->Lock(NumBytes));
			FReadback& Result = Readback.Result;
			Result.ResolvedSource = FSkinnedGeometry::ESource(uint8(Data[0]));

			if (Result.ResolvedSource != FSkinnedGeometry::ESource::None)
			{
				Result.Positions.Reserve(Readback.NumVertices);
				Result.PreviousPositions.Reserve(Readback.NumVertices);
				Result.TangentsX.Reserve(Readback.NumVertices);
				Result.TangentsZ.Reserve(Readback.NumVertices);

				for (uint32 VertexIndex = 0; VertexIndex < Readback.NumVertices; ++VertexIndex)
				{
					const float* Vertex = Data + VertexIndex * NumReadFloatsPerVertex;
					Result.Positions.Add(FVector3f(Vertex[1], Vertex[2], Vertex[3]));
					Result.PreviousPositions.Add(FVector3f(Vertex[4], Vertex[5], Vertex[6]));
					Result.TangentsX.Add(FVector4f(Vertex[7], Vertex[8], Vertex[9], 0.0f));
					Result.TangentsZ.Add(FVector4f(Vertex[10], Vertex[11], Vertex[12], Vertex[13]));
				}
			}

			Readback.GPUReadback->Unlock();
			Readback.OnReadback(MoveTemp(Result));

			const EAllowShrinking AllowShrinking = EAllowShrinking::No;
			Pending.RemoveAtSwap(PendingIndex, 1, AllowShrinking);
		}

		if (LastUpdateFrame == GFrameCounterRenderThread)
		{
			return;
		}

		LastUpdateFrame = GFrameCounterRenderThread;

		for (FRequest& Request : Requests)
		{
			const FSkinnedGeometry Geometry = GetGeometry(Request.MeshObject);

			FReadback Result;
			Result.Source = Geometry.Source;
			Result.LODIndex = Geometry.LODIndex;

			if (!Geometry.IsValid())
			{
				Request.OnReadback(MoveTemp(Result));
				continue;
			}

			const FSkeletalMeshRenderData& RenderData = Request.MeshObject->GetSkeletalMeshRenderData();
			const uint32 NumVertices = RenderData.LODRenderData.IsValidIndex(Geometry.LODIndex) ? RenderData.LODRenderData[Geometry.LODIndex].GetNumVertices() : 0u;
			if (NumVertices == 0)
			{
				Request.OnReadback(MoveTemp(Result));
				continue;
			}

			FRDGBufferRef Output = AddReadPass(GraphBuilder, Geometry, NumVertices);

			FPending& Readback = Pending.AddDefaulted_GetRef();
			Readback.GPUReadback = MakeUnique<FRHIGPUBufferReadback>(TEXT("SkinnedGeometry.Readback"));
			Readback.OnReadback = MoveTemp(Request.OnReadback);
			Readback.Result = MoveTemp(Result);
			Readback.NumVertices = NumVertices;
			AddEnqueueCopyPass(GraphBuilder, Readback.GPUReadback.Get(), Output, NumVertices * NumReadFloatsPerVertex * sizeof(float));
		}

		Requests.Reset();
	}
}

#endif
