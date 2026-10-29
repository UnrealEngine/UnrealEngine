// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GPUScene.h"
#include "HAL/IConsoleManager.h"
#include "InstanceDataSceneProxy.h"
#include "InstanceUniformShaderParameters.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveSceneInfoData.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveSceneProxyDesc.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "Rendering/RenderCommandPipes.h"
#include "RHIGPUReadback.h"
#include "ScenePrivate.h"
#include "StateStream/StateStreamGameInterface.h"
#include "UnifiedBuffer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Renderer::Private::GPUSceneReservedResourceTests
{

// Builds a proxy without a component, so GetUsedMaterials must not reach the base implementation's check(Component).
struct FTestProxyDesc : public FPrimitiveSceneProxyDesc
{
	FCustomPrimitiveData TestCustomPrimitiveData;

	FTestProxyDesc()
	{
		CustomPrimitiveData = &TestCustomPrimitiveData;
		Mobility = EComponentMobility::Movable;
		bIsVisible = true;
	}

	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override
	{
	}
};

// Has GPU-only instance data, like a GPU-driven instanced skinned mesh: GPU Scene allocates its instance and payload slots but never uploads them.
class FGPUOnlyInstancesSceneProxy : public FPrimitiveSceneProxy
{
public:
	FGPUOnlyInstancesSceneProxy(const FPrimitiveSceneProxyDesc& InDesc, int32 NumInstances)
		: FPrimitiveSceneProxy(InDesc)
		, InstanceSceneDataBuffers(/*InbInstanceDataIsGPUOnly=*/true)
	{
		FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
		FInstanceSceneDataBuffers::FWriteView ProxyData = InstanceSceneDataBuffers.BeginWriteAccess(AccessTag);
		InstanceSceneDataBuffers.SetPrimitiveLocalToWorld(FMatrix::Identity, AccessTag);
		ProxyData.NumInstancesGPUOnly = NumInstances;
		// Custom data gives the primitive a payload allocation.
		ProxyData.NumCustomDataFloats = 4;
		ProxyData.Flags.bHasPerInstanceCustomData = true;
		ProxyData.InstanceLocalBounds.Add(FRenderBounds(FVector3f(-1.0f), FVector3f(1.0f)));
		InstanceSceneDataBuffers.EndWriteAccess(AccessTag);
		InstanceSceneDataBuffers.ValidateData();

		SetupInstanceSceneDataBuffers(&InstanceSceneDataBuffers);
	}

	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	virtual uint32 GetMemoryFootprint() const override
	{
		return sizeof(*this);
	}

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		return FPrimitiveViewRelevance();
	}

private:
	FInstanceSceneDataBuffers InstanceSceneDataBuffers;
};

struct FTestPrimitive
{
	FTestProxyDesc ProxyDesc;
	FPrimitiveSceneInfoData SceneData;
	FPrimitiveSceneDesc SceneDesc;
	FGPUOnlyInstancesSceneProxy* Proxy = nullptr;
};

struct FAllocation
{
	uint32 InstanceOffset = 0;
	uint32 NumInstances = 0;
	uint32 PayloadOffset = 0;
	uint32 NumPayloadFloat4s = 0;
};

// Instance data index of (InstanceId, ArrayIndex). The SOA layout is a single tile spanning the whole buffer.
static uint32 GetInstanceDataIndex(uint32 InstanceId, uint32 ArrayIndex, uint32 TileSizeLog2)
{
	const uint32 NumArrays = FInstanceSceneShaderData::GetDataStrideInFloat4s();
	return (((InstanceId >> TileSizeLog2) * NumArrays + ArrayIndex) << TileSizeLog2) + (InstanceId & ((1u << TileSizeLog2) - 1u));
}

// Derived from the buffer rather than FGPUScene internals: the tiled layout always lives in a reserved buffer and uses the cvar tile size,
// the SOA layout has one array per float4 of instance data, each as long as the buffer reserve.
static uint32 GetInstanceDataTileSizeLog2(const FGPUScene& GPUScene)
{
	const FRDGBufferDesc& Desc = GPUScene.InstanceSceneDataBuffer->Desc;
	if (EnumHasAnyFlags(Desc.Usage, EBufferUsageFlags::ReservedResource))
	{
		return uint32(FMath::Max(0, IConsoleManager::Get().FindConsoleVariable(TEXT("r.GPUScene.InstanceDataTileSizeLog2"))->GetInt()));
	}
	return FMath::FloorLog2(Desc.NumElements / FInstanceSceneShaderData::GetDataStrideInFloat4s());
}

// Calls Func(BufferOffset, PackedOffset, Count) for each contiguous run of one array within one tile. The packed layout is [Array][Instance].
template<typename FuncType>
static void ForEachInstanceDataRun(const FAllocation& Allocation, uint32 TileSizeLog2, FuncType&& Func)
{
	const uint32 NumArrays = FInstanceSceneShaderData::GetDataStrideInFloat4s();
	const uint32 TileSize = 1u << TileSizeLog2;
	for (uint32 Index = 0; Index < Allocation.NumInstances;)
	{
		const uint32 InstanceId = Allocation.InstanceOffset + Index;
		const uint32 Count = FMath::Min(TileSize - (InstanceId & (TileSize - 1u)), Allocation.NumInstances - Index);
		for (uint32 ArrayIndex = 0; ArrayIndex < NumArrays; ++ArrayIndex)
		{
			Func(GetInstanceDataIndex(InstanceId, ArrayIndex, TileSizeLog2), ArrayIndex * Allocation.NumInstances + Index, Count);
		}
		Index += Count;
	}
}

static TArray<FVector4f> MakePattern(uint32 NumFloat4s, float Seed)
{
	// Small integers are exact in float and cannot be confused with zeroed or cleared memory.
	TArray<FVector4f> Pattern;
	Pattern.SetNumUninitialized(NumFloat4s);
	for (uint32 Index = 0; Index < NumFloat4s; ++Index)
	{
		const float Base = Seed + float(Index * 4);
		Pattern[Index] = FVector4f(Base, Base + 1.0f, Base + 2.0f, Base + 3.0f);
	}
	return Pattern;
}

static void WriteGPUSceneData(FScene* Scene, const FAllocation& Allocation, TArray<FVector4f> InstancePattern, TArray<FVector4f> PayloadPattern)
{
	ENQUEUE_RENDER_COMMAND(GPUSceneReservedResourceTestWrite)(
		[Scene, Allocation, InstancePattern = MoveTemp(InstancePattern), PayloadPattern = MoveTemp(PayloadPattern)](FRHICommandListImmediate& RHICmdList)
		{
			FGPUScene& GPUScene = Scene->GPUScene;
			FRDGBuilder GraphBuilder(RHICmdList);

			FRDGBuffer* InstanceBuffer = GraphBuilder.RegisterExternalBuffer(GPUScene.InstanceSceneDataBuffer);
			FRDGBuffer* InstanceSource = CreateStructuredBuffer(GraphBuilder, TEXT("GPUSceneReservedResourceTest.InstancePattern"), InstancePattern);
			ForEachInstanceDataRun(Allocation, GetInstanceDataTileSizeLog2(GPUScene),
				[&GraphBuilder, InstanceBuffer, InstanceSource](uint32 BufferOffset, uint32 PackedOffset, uint32 Count)
				{
					MemcpyResource(GraphBuilder, InstanceBuffer, InstanceSource, FMemcpyResourceParams{ Count, PackedOffset, BufferOffset });
				});

			if (!PayloadPattern.IsEmpty())
			{
				FRDGBuffer* PayloadSource = CreateStructuredBuffer(GraphBuilder, TEXT("GPUSceneReservedResourceTest.PayloadPattern"), PayloadPattern);
				MemcpyResource(GraphBuilder, GraphBuilder.RegisterExternalBuffer(GPUScene.InstancePayloadDataBuffer), PayloadSource,
					FMemcpyResourceParams{ uint32(PayloadPattern.Num()), 0, Allocation.PayloadOffset });
			}

			GraphBuilder.Execute();
		});
	FlushRenderingCommands();
}

static void ReadGPUSceneData(FScene* Scene, const FAllocation& Allocation, TArray<FVector4f>& OutInstanceData, TArray<FVector4f>& OutPayloadData)
{
	const uint32 NumInstanceFloat4s = Allocation.NumInstances * FInstanceSceneShaderData::GetDataStrideInFloat4s();
	OutInstanceData.SetNumZeroed(NumInstanceFloat4s);
	OutPayloadData.SetNumZeroed(Allocation.NumPayloadFloat4s);

	ENQUEUE_RENDER_COMMAND(GPUSceneReservedResourceTestRead)(
		[Scene, Allocation, NumInstanceFloat4s, &OutInstanceData, &OutPayloadData](FRHICommandListImmediate& RHICmdList)
		{
			FGPUScene& GPUScene = Scene->GPUScene;
			FRDGBuilder GraphBuilder(RHICmdList);
			FRHIGPUBufferReadback InstanceReadback(TEXT("GPUSceneReservedResourceTest.InstanceReadback"));
			FRHIGPUBufferReadback PayloadReadback(TEXT("GPUSceneReservedResourceTest.PayloadReadback"));

			FRDGBuffer* InstanceBuffer = GraphBuilder.RegisterExternalBuffer(GPUScene.InstanceSceneDataBuffer);
			// AddEnqueueCopyPass copies from the packed buffers, so they must be created with SourceCopy.
			FRDGBufferDesc PackedInstancesDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), NumInstanceFloat4s);
			PackedInstancesDesc.Usage |= EBufferUsageFlags::SourceCopy;
			FRDGBuffer* PackedInstances = GraphBuilder.CreateBuffer(PackedInstancesDesc, TEXT("GPUSceneReservedResourceTest.PackedInstances"));
			ForEachInstanceDataRun(Allocation, GetInstanceDataTileSizeLog2(GPUScene),
				[&GraphBuilder, InstanceBuffer, PackedInstances](uint32 BufferOffset, uint32 PackedOffset, uint32 Count)
				{
					MemcpyResource(GraphBuilder, PackedInstances, InstanceBuffer, FMemcpyResourceParams{ Count, BufferOffset, PackedOffset });
				});
			AddEnqueueCopyPass(GraphBuilder, &InstanceReadback, PackedInstances, NumInstanceFloat4s * sizeof(FVector4f));

			if (Allocation.NumPayloadFloat4s > 0)
			{
				FRDGBufferDesc PackedPayloadDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), Allocation.NumPayloadFloat4s);
				PackedPayloadDesc.Usage |= EBufferUsageFlags::SourceCopy;
				FRDGBuffer* PackedPayload = GraphBuilder.CreateBuffer(PackedPayloadDesc, TEXT("GPUSceneReservedResourceTest.PackedPayload"));
				MemcpyResource(GraphBuilder, PackedPayload, GraphBuilder.RegisterExternalBuffer(GPUScene.InstancePayloadDataBuffer),
					FMemcpyResourceParams{ Allocation.NumPayloadFloat4s, Allocation.PayloadOffset, 0 });
				AddEnqueueCopyPass(GraphBuilder, &PayloadReadback, PackedPayload, Allocation.NumPayloadFloat4s * sizeof(FVector4f));
			}

			GraphBuilder.Execute();
			RHICmdList.SubmitAndBlockUntilGPUIdle();

			FMemory::Memcpy(OutInstanceData.GetData(), InstanceReadback.Lock(NumInstanceFloat4s * sizeof(FVector4f)), NumInstanceFloat4s * sizeof(FVector4f));
			InstanceReadback.Unlock();
			if (Allocation.NumPayloadFloat4s > 0)
			{
				FMemory::Memcpy(OutPayloadData.GetData(), PayloadReadback.Lock(Allocation.NumPayloadFloat4s * sizeof(FVector4f)), Allocation.NumPayloadFloat4s * sizeof(FVector4f));
				PayloadReadback.Unlock();
			}
		});
	FlushRenderingCommands();
}

} // namespace UE::Renderer::Private::GPUSceneReservedResourceTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGPUSceneReservedResourceSwitchPreservesGPUOnlyInstancesTest,
	"System.Renderer.GPUScene.ReservedResourceSwitchPreservesGPUOnlyInstances",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FGPUSceneReservedResourceSwitchPreservesGPUOnlyInstancesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Renderer::Private::GPUSceneReservedResourceTests;

	if (!GIsRHIInitialized || !GDynamicRHI || GUsingNullRHI || !FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: GPU Scene buffers require rendering and a non-null RHI."));
		return true;
	}
	if (!GRHIGlobals.ReservedResources.Supported)
	{
		AddInfo(TEXT("Skipped: the RHI does not support reserved resources."));
		return true;
	}

	// Each override is a tagged SetByTemp write, unset afterwards so the original value and set-by priority come back. A value set from the
	// interactive console outranks SetByTemp, so it is overwritten at console priority and written back.
	struct FCVarOverride
	{
		IConsoleVariable* CVar = nullptr;
		int32 OriginalValue = 0;
		EConsoleVariableFlags OriginalSetBy = ECVF_SetByConstructor;
	};
	const FName OverrideTag(TEXT("GPUSceneReservedResourceTest"));
	TArray<FCVarOverride> CVarOverrides;
	auto SetCVar = [this, &CVarOverrides, OverrideTag](const TCHAR* Name, int32 Value)
	{
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name);
		if (!TestNotNull(FString::Printf(TEXT("%s exists"), Name), CVar))
		{
			return;
		}
		const FCVarOverride* Override = CVarOverrides.FindByPredicate([CVar](const FCVarOverride& Entry) { return Entry.CVar == CVar; });
		if (!Override)
		{
			Override = &CVarOverrides.Add_GetRef(FCVarOverride{ CVar, CVar->GetInt(), EConsoleVariableFlags(CVar->GetFlags() & ECVF_SetByMask) });
		}
		if (Override->OriginalSetBy > ECVF_SetByTemp)
		{
			CVar->Set(Value, Override->OriginalSetBy);
		}
		else
		{
			CVar->Set(Value, ECVF_SetByTemp, OverrideTag);
		}
		TestEqual(FString::Printf(TEXT("%s accepted %d"), Name, Value), CVar->GetInt(), Value);
	};
	ON_SCOPE_EXIT
	{
		for (const FCVarOverride& Override : CVarOverrides)
		{
			if (Override.OriginalSetBy > ECVF_SetByTemp)
			{
				Override.CVar->Set(Override.OriginalValue, Override.OriginalSetBy);
			}
			else
			{
				Override.CVar->Unset(ECVF_SetByTemp, OverrideTag);
			}
		}
		FlushRenderingCommands();
	};

	SetCVar(TEXT("r.GPUScene.UseReservedResources"), 1);
	SetCVar(TEXT("r.GPUScene.InstanceDataTileSizeLog2"), 12);
	SetCVar(TEXT("r.GPUScene.UploadEveryFrame"), 0);
	FlushRenderingCommands();

	// A new world gets a new FGPUScene, so the one-way reserved resource latch starts unset.
	TStrongObjectPtr<UWorld> World(NewObject<UWorld>(GetTransientPackage(), NAME_None, RF_Transient));
	World->WorldType = EWorldType::EditorPreview;
	World->InitializeNewWorld(UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.CreateFXSystem(false)
		.SetTransactional(false));
	ON_SCOPE_EXIT
	{
		World->CleanupWorld();
		if (World->Scene)
		{
			World->Scene->Release();
			World->Scene = nullptr;
		}
		FlushRenderingCommands();
	};

	FScene* Scene = World->Scene ? World->Scene->GetRenderScene() : nullptr;
	if (!TestNotNull(TEXT("Initialized world has a real renderer scene"), Scene))
	{
		return false;
	}

	// The scene owns the proxies once added; the descs must outlive their removal.
	TArray<TUniquePtr<FTestPrimitive>> Primitives;
	auto AddPrimitive = [Scene, &Primitives](int32 NumInstances)
	{
		TUniquePtr<FTestPrimitive>& Primitive = Primitives.Add_GetRef(MakeUnique<FTestPrimitive>());
		const FBoxSphereBounds Bounds(FVector::ZeroVector, FVector(100.0), 100.0);
		Primitive->ProxyDesc.Scene = Scene;
		Primitive->Proxy = new FGPUOnlyInstancesSceneProxy(Primitive->ProxyDesc, NumInstances);
		Primitive->SceneData.SceneProxy = Primitive->Proxy;
		Primitive->SceneDesc.SceneProxy = Primitive->Proxy;
		Primitive->SceneDesc.ProxyDesc = &Primitive->ProxyDesc;
		Primitive->SceneDesc.PrimitiveSceneData = &Primitive->SceneData;
		Primitive->SceneDesc.Bounds = Bounds;
		Primitive->SceneDesc.LocalBounds = Bounds;
		Primitive->SceneDesc.RenderMatrix = FMatrix::Identity;
		Primitive->SceneDesc.AttachmentRootPosition = Bounds.Origin;
		Primitive->SceneDesc.Mobility = EComponentMobility::Movable;
		Scene->AddPrimitive(&Primitive->SceneDesc);
		return Primitive.Get();
	};
	ON_SCOPE_EXIT
	{
		for (const TUniquePtr<FTestPrimitive>& Primitive : Primitives)
		{
			if (Primitive->Proxy)
			{
				Scene->RemovePrimitive(&Primitive->SceneDesc);
			}
		}
		FlushRenderingCommands();
	};

	auto ProcessScene = [Scene]()
	{
		UE::RenderCommandPipe::FSyncScope SyncScope;
		ENQUEUE_SCENE_UPDATE(GPUSceneReservedResourceTestProcessScene, Scene)(
			[Scene](FRHICommandListImmediate& RHICmdList)
			{
				Scene->StartFrame();
				FRDGBuilder GraphBuilder(RHICmdList);
				SceneData::FSyncScope SceneDataSyncScope(SceneData::FDependencyManager::GetGlobal());
				Scene->UpdateAllPrimitiveSceneInfos(GraphBuilder, EUpdateAllPrimitiveSceneInfosAsyncOps::None);
				GraphBuilder.Execute();
			});
		FlushRenderingCommands();
	};

	auto GetAllocation = [Scene](const FTestPrimitive* Primitive)
	{
		FAllocation Result;
		ENQUEUE_RENDER_COMMAND(GPUSceneReservedResourceTestGetAllocation)(
			[Scene, Proxy = Primitive->Proxy, &Result](FRHICommandListImmediate& RHICmdList)
			{
				const FInstanceDataAllocation& Allocation = Scene->PrimitiveData.InstanceDataAllocations.GetReadView()[Proxy->GetPrimitiveSceneInfo()->GetPersistentIndex()];
				Result.InstanceOffset = uint32(Allocation.InstanceSceneDataOffset);
				Result.NumInstances = uint32(Allocation.NumInstanceSceneDataEntries);
				Result.PayloadOffset = uint32(Allocation.InstancePayloadDataOffset);
				Result.NumPayloadFloat4s = Allocation.NumInstanceSceneDataEntries * Allocation.InstancePayloadDataStride;
			});
		FlushRenderingCommands();
		return Result;
	};

	auto TestBuffersReserved = [this, Scene](const TCHAR* What, bool bExpectReserved)
	{
		bool bInstanceReserved = false;
		bool bPayloadReserved = false;
		ENQUEUE_RENDER_COMMAND(GPUSceneReservedResourceTestQueryBuffers)(
			[Scene, &bInstanceReserved, &bPayloadReserved](FRHICommandListImmediate& RHICmdList)
			{
				bInstanceReserved = EnumHasAnyFlags(Scene->GPUScene.InstanceSceneDataBuffer->Desc.Usage, EBufferUsageFlags::ReservedResource);
				bPayloadReserved = EnumHasAnyFlags(Scene->GPUScene.InstancePayloadDataBuffer->Desc.Usage, EBufferUsageFlags::ReservedResource);
			});
		FlushRenderingCommands();
		// Without this the preservation checks below would pass trivially.
		TestEqual(FString::Printf(TEXT("%s: instance data buffer is reserved"), What), bInstanceReserved, bExpectReserved);
		TestEqual(FString::Printf(TEXT("%s: payload data buffer is reserved"), What), bPayloadReserved, bExpectReserved);
	};

	auto TestData = [this](const TCHAR* What, const TArray<FVector4f>& Actual, const TArray<FVector4f>& Expected)
	{
		int32 NumMismatches = 0;
		int32 FirstMismatch = INDEX_NONE;
		for (int32 Index = 0; Index < Expected.Num(); ++Index)
		{
			if (Actual[Index] != Expected[Index])
			{
				if (FirstMismatch == INDEX_NONE)
				{
					FirstMismatch = Index;
				}
				++NumMismatches;
			}
		}
		if (NumMismatches > 0)
		{
			AddError(FString::Printf(TEXT("%s: %d of %d float4s differ, first at %d: got (%s) expected (%s)"), What, NumMismatches, Expected.Num(), FirstMismatch,
				*Actual[FirstMismatch].ToString(), *Expected[FirstMismatch].ToString()));
		}
	};

	FTestPrimitive* Preserved = AddPrimitive(64);
	ProcessScene();
	TestBuffersReserved(TEXT("Below the reserved threshold"), false);

	const FAllocation PreservedAllocation = GetAllocation(Preserved);
	if (!TestTrue(TEXT("GPU-only primitive has instance and payload slots"), PreservedAllocation.NumInstances == 64 && PreservedAllocation.NumPayloadFloat4s > 0))
	{
		return false;
	}
	const TArray<FVector4f> InstancePattern = MakePattern(PreservedAllocation.NumInstances * FInstanceSceneShaderData::GetDataStrideInFloat4s(), 1000000.0f);
	const TArray<FVector4f> PayloadPattern = MakePattern(PreservedAllocation.NumPayloadFloat4s, 2000000.0f);
	WriteGPUSceneData(Scene, PreservedAllocation, InstancePattern, PayloadPattern);

	auto TestPreserved = [this, Scene, &PreservedAllocation, &InstancePattern, &PayloadPattern, &TestData](const TCHAR* What)
	{
		TArray<FVector4f> InstanceData;
		TArray<FVector4f> PayloadData;
		ReadGPUSceneData(Scene, PreservedAllocation, InstanceData, PayloadData);
		TestData(*FString::Printf(TEXT("%s: GPU-only instance data"), What), InstanceData, InstancePattern);
		TestData(*FString::Printf(TEXT("%s: GPU-only payload data"), What), PayloadData, PayloadPattern);
	};
	TestPreserved(TEXT("Written"));

	// Unrelated growth past the instance threshold latches reserved resources.
	FTestPrimitive* Large = AddPrimitive(5000);
	FTestPrimitive* Tail = AddPrimitive(64);
	ProcessScene();
	TestBuffersReserved(TEXT("Scene growth"), true);
	TestPreserved(TEXT("Scene growth switched to reserved"));

	SetCVar(TEXT("r.GPUScene.UseReservedResources"), 0);
	ProcessScene();
	TestBuffersReserved(TEXT("r.GPUScene.UseReservedResources 0"), false);
	TestPreserved(TEXT("Switched from reserved"));

	SetCVar(TEXT("r.GPUScene.UseReservedResources"), 1);
	ProcessScene();
	TestBuffersReserved(TEXT("r.GPUScene.UseReservedResources 1"), true);
	TestPreserved(TEXT("Switched back to reserved"));

	// A full upload must neither clear existing GPU-only instances nor drop the clear queued for a removed primitive.
	const FAllocation LargeAllocation = GetAllocation(Large);
	const FAllocation TailAllocation = GetAllocation(Tail);
	// A removed range at the end of the allocator is clamped away instead of cleared.
	if (!TestTrue(TEXT("Removed range is below the instance high water mark"), TailAllocation.InstanceOffset >= LargeAllocation.InstanceOffset + LargeAllocation.NumInstances))
	{
		return false;
	}
	const TArray<FVector4f> LargePattern = MakePattern(LargeAllocation.NumInstances * FInstanceSceneShaderData::GetDataStrideInFloat4s(), 3000000.0f);
	WriteGPUSceneData(Scene, LargeAllocation, LargePattern, TArray<FVector4f>());

	SetCVar(TEXT("r.GPUScene.UploadEveryFrame"), 1);
	Scene->RemovePrimitive(&Large->SceneDesc);
	Large->Proxy = nullptr;
	ProcessScene();
	SetCVar(TEXT("r.GPUScene.UploadEveryFrame"), 0);
	TestPreserved(TEXT("Full upload"));

	// Clearing rewrites only the packed primitive ID and flags in X of the first array.
	TArray<FVector4f> RemovedData;
	TArray<FVector4f> UnusedPayload;
	FAllocation RemovedAllocation = LargeAllocation;
	RemovedAllocation.NumPayloadFloat4s = 0;
	ReadGPUSceneData(Scene, RemovedAllocation, RemovedData, UnusedPayload);
	int32 NumUncleared = 0;
	for (uint32 Index = 0; Index < LargeAllocation.NumInstances; ++Index)
	{
		NumUncleared += RemovedData[Index].X == LargePattern[Index].X ? 1 : 0;
	}
	TestEqual(TEXT("Full upload: instances of the removed primitive are cleared"), NumUncleared, 0);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
