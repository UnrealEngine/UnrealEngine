// Copyright Epic Games, Inc. All Rights Reserved.

#include "RayTracingScene.h"

#if RHI_RAYTRACING

#include "RayTracingInstanceBufferUtil.h"
#include "RenderCore.h"
#include "RayTracingDefinitions.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RaytracingOptions.h"
#include "PrimitiveSceneProxy.h"
#include "SceneUniformBuffer.h"
#include "SceneRendering.h"
#include "RayTracingInstanceCulling.h"
#include "Rendering/RayTracingGeometryManager.h"

static TAutoConsoleVariable<int32> CVarRayTracingSceneBuildMode(
	TEXT("r.RayTracing.Scene.BuildMode"),
	1,
	TEXT("Controls the mode in which ray tracing scene is built:\n")
	TEXT(" 0: Fast build\n")
	TEXT(" 1: Fast trace (default)\n"),
	ECVF_RenderThreadSafe | ECVF_Scalability
);

static TAutoConsoleVariable<int32> CVarRayTracingSceneFarFieldBuildMode(
	TEXT("r.RayTracing.Scene.FarFieldBuildMode"),
	1,
	TEXT("Controls the mode in which Far Field ray tracing scene is built:\n")
	TEXT(" 0: Fast build\n")
	TEXT(" 1: Fast trace (default)\n"),
	ECVF_RenderThreadSafe | ECVF_Scalability
);

static TAutoConsoleVariable<bool> CVarRayTracingSceneUseTracingFeedback(
	TEXT("r.RayTracing.Scene.UseTracingFeedback"),
	false,
	TEXT("When set to true, will only schedule updates of dynamic geometry instances that were hit in the previous frame."),
	ECVF_RenderThreadSafe
);

bool IsRayTracingFeedbackEnabled(const FSceneViewFamily& ViewFamily)
{
	// TODO: For now Feedback is limited to inline passes
	return !HasRayTracedOverlay(ViewFamily) && CVarRayTracingSceneUseTracingFeedback.GetValueOnRenderThread() && GRHISupportsInlineRayTracing;
}

BEGIN_SHADER_PARAMETER_STRUCT(FBuildInstanceBufferPassParams, )
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, InstanceBuffer)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, OutputStats)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, DebugInstanceGPUSceneIndexBuffer)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
END_SHADER_PARAMETER_STRUCT()

const FRayTracingScene::FInstanceHandle FRayTracingScene::INVALID_INSTANCE_HANDLE = FInstanceHandle();

// Round up buffer sizes to some multiple to avoid pathological growth reallocations.
static constexpr uint32 AllocationGranularity = 8 * 1024;
static constexpr uint64 BufferAllocationGranularity = 16 * 1024 * 1024;

using FInstanceBufferStats = uint32;

FRayTracingScene::FRayTracingScene()
{
	const uint8 NumLayers = uint8(ERayTracingSceneLayer::NUM);
	Layers.AddDefaulted(NumLayers);
}

FRayTracingScene::~FRayTracingScene()
{
	ReleaseFeedbackReadbackBuffers();
	ReleaseReadbackBuffers();
}

void FRayTracingScene::BuildInitializationData()
{
	const uint8 NumLayers = uint8(ERayTracingSceneLayer::NUM);

	for (uint32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
	{
		FLayer& Layer = Layers[LayerIndex];

		Layer.InitializationData = BuildRayTracingSceneInitializationData(Layer.Instances);
	}

	bInitializationDataBuilt = true;
}

void FRayTracingScene::InitPreViewTranslation(const FViewMatrices& ViewMatrices)
{
	PreViewTranslation = ViewMatrices.GetPreViewTranslation();
}

void FRayTracingScene::Create(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FGPUScene* GPUScene, ERDGPassFlags ComputePassFlags)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FRayTracingScene::Create);
	QUICK_SCOPE_CYCLE_COUNTER(STAT_RayTracingScene_Create);

	const ERayTracingAccelerationStructureFlags BuildFlags = CVarRayTracingSceneBuildMode.GetValueOnRenderThread()
		? ERayTracingAccelerationStructureFlags::FastTrace
		: ERayTracingAccelerationStructureFlags::FastBuild;

	const ERayTracingAccelerationStructureFlags FarFieldBuildFlags = CVarRayTracingSceneFarFieldBuildMode.GetValueOnRenderThread()
		? ERayTracingAccelerationStructureFlags::FastTrace
		: ERayTracingAccelerationStructureFlags::FastBuild;

	if (!bInitializationDataBuilt)
	{
		BuildInitializationData();
	}

	bUsedThisFrame = true;

	FRHICommandListBase& RHICmdList = GraphBuilder.RHICmdList;

	const uint8 NumLayers = uint8(ERayTracingSceneLayer::NUM);

	FRDGBufferUAVRef InstanceStatsBufferUAV = nullptr;
	{
		// one counter per layer in the stats buffer
		FRDGBufferDesc InstanceStatsBufferDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FInstanceBufferStats), NumLayers);
		InstanceStatsBufferDesc.Usage |= BUF_SourceCopy;

		InstanceStatsBuffer = GraphBuilder.CreateBuffer(InstanceStatsBufferDesc, TEXT("FRayTracingScene::InstanceStatsBuffer"));
		InstanceStatsBufferUAV = GraphBuilder.CreateUAV(InstanceStatsBuffer);

		AddClearUAVPass(GraphBuilder, InstanceStatsBufferUAV, 0, ComputePassFlags);
	}

	for (uint32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
	{
		FLayer& Layer = Layers[LayerIndex];

		{
			FRayTracingSceneInitializer Initializer;
			Initializer.DebugName = FName(TEXT("FRayTracingScene"));
			Initializer.MaxNumInstances = Layer.InitializationData.NumNativeGPUSceneInstances + Layer.InitializationData.NumNativeCPUInstances;
			Initializer.NumTotalSegments = Layer.InitializationData.TotalNumSegments;
			Initializer.BuildFlags = LayerIndex == uint8(ERayTracingSceneLayer::FarField) ? FarFieldBuildFlags : BuildFlags;
			Layer.RayTracingSceneRHI = RHICreateRayTracingScene(MoveTemp(Initializer));
		}

		const uint32 NumInstanceGroups = Layer.InitializationData.NumGPUInstanceGroups + Layer.InitializationData.NumCPUInstanceGroups;
		const uint32 NumInstanceGroupsAligned = FMath::DivideAndRoundUp(FMath::Max(NumInstanceGroups, 1U), AllocationGranularity) * AllocationGranularity;

		const uint32 NumInstanceDescriptors = Layer.InitializationData.NumGPUInstanceDescriptors + Layer.InitializationData.NumCPUInstanceDescriptors;
		const uint32 NumInstanceDescriptorsAligned = FMath::DivideAndRoundUp(FMath::Max(NumInstanceDescriptors, 1U), AllocationGranularity) * AllocationGranularity;

		const uint32 NumNativeInstances = Layer.InitializationData.NumNativeGPUSceneInstances + Layer.InitializationData.NumNativeCPUInstances;
		const uint32 NumNativeInstancesAligned = FMath::DivideAndRoundUp(FMath::Max(NumNativeInstances, 1U), AllocationGranularity) * AllocationGranularity;

		const uint32 NumTransformsAligned = FMath::DivideAndRoundUp(FMath::Max(Layer.InitializationData.NumNativeCPUInstances, 1U), AllocationGranularity) * AllocationGranularity;

		FRayTracingAccelerationStructureSize SizeInfo = Layer.RayTracingSceneRHI->GetSizeInfo();
		SizeInfo.ResultSize = FMath::DivideAndRoundUp(FMath::Max(SizeInfo.ResultSize, 1ull), BufferAllocationGranularity) * BufferAllocationGranularity;

		// Allocate GPU buffer if current one is too small or significantly larger than what we need.
		if (!Layer.RayTracingScenePooledBuffer.IsValid()
			|| SizeInfo.ResultSize > Layer.RayTracingScenePooledBuffer->GetSize()
			|| SizeInfo.ResultSize < Layer.RayTracingScenePooledBuffer->GetSize() / 2)
		{
			FRDGBufferDesc Desc = FRDGBufferDesc::CreateBufferDesc(1, uint32(SizeInfo.ResultSize));
			Desc.Usage = EBufferUsageFlags::AccelerationStructure;

			Layer.RayTracingScenePooledBuffer = AllocatePooledBuffer(Desc, TEXT("FRayTracingScene::SceneBuffer"));
		}

		Layer.RayTracingSceneBufferRDG = GraphBuilder.RegisterExternalBuffer(Layer.RayTracingScenePooledBuffer);
		Layer.RayTracingSceneBufferSRV = GraphBuilder.CreateSRV(FRDGBufferSRVDesc(Layer.RayTracingSceneBufferRDG, Layer.RayTracingSceneRHI, 0));

		{
			const uint64 ScratchAlignment = GRHIRayTracingScratchBufferAlignment;
			FRDGBufferDesc ScratchBufferDesc;
			ScratchBufferDesc.Usage = EBufferUsageFlags::RayTracingScratch | EBufferUsageFlags::StructuredBuffer;
			ScratchBufferDesc.BytesPerElement = uint32(ScratchAlignment);
			ScratchBufferDesc.NumElements = uint32(FMath::DivideAndRoundUp(SizeInfo.BuildScratchSize, ScratchAlignment));

			Layer.BuildScratchBuffer = GraphBuilder.CreateBuffer(ScratchBufferDesc, TEXT("FRayTracingScene::ScratchBuffer"));
		}

		{
			FRDGBufferDesc InstanceBufferDesc;
			InstanceBufferDesc.Usage = EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::StructuredBuffer;
			InstanceBufferDesc.BytesPerElement = GRHIRayTracingInstanceDescriptorSize;
			InstanceBufferDesc.NumElements = NumNativeInstancesAligned;

			Layer.InstanceBuffer = GraphBuilder.CreateBuffer(InstanceBufferDesc, TEXT("FRayTracingScene::InstanceBuffer"));
		}

		{
			// Round to PoT to avoid resizing too often
			const uint32 NumGeometries = FMath::RoundUpToPowerOfTwo(Layer.InitializationData.ReferencedGeometries.Num());
			const uint32 AccelerationStructureAddressesBufferSize = NumGeometries * sizeof(FRayTracingAccelerationStructureAddress);

			if (Layer.AccelerationStructureAddressesBuffer.NumBytes < AccelerationStructureAddressesBufferSize)
			{
				// Need to pass "BUF_MultiGPUAllocate", as virtual addresses are different per GPU
				Layer.AccelerationStructureAddressesBuffer.Initialize(
					GraphBuilder.RHICmdList, TEXT("FRayTracingScene::AccelerationStructureAddressesBuffer"), AccelerationStructureAddressesBufferSize, BUF_Volatile | BUF_MultiGPUAllocate);
			}

			// Feedback
			if (bTracingFeedbackEnabled)
			{				
				{
					FRDGBufferDesc InstanceHitCountBufferDesc;
					InstanceHitCountBufferDesc.Usage = EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::StructuredBuffer;
					InstanceHitCountBufferDesc.BytesPerElement = sizeof(uint32);
					InstanceHitCountBufferDesc.NumElements = NumNativeInstancesAligned;

					Layer.InstanceHitCountBuffer = GraphBuilder.CreateBuffer(InstanceHitCountBufferDesc, TEXT("FRayTracingScene::InstanceHitCount"));
					Layer.InstanceHitCountBufferUAV = GraphBuilder.CreateUAV(Layer.InstanceHitCountBuffer, ERDGUnorderedAccessViewFlags::SkipBarrier);
					AddClearUAVPass(GraphBuilder, Layer.InstanceHitCountBufferUAV, 0, ComputePassFlags);
				}

				{
					FRDGBufferDesc AccelerationStructureIndexBufferDesc;
					AccelerationStructureIndexBufferDesc.Usage = EBufferUsageFlags::ShaderResource | EBufferUsageFlags::StructuredBuffer;
					AccelerationStructureIndexBufferDesc.BytesPerElement = sizeof(uint32);
					AccelerationStructureIndexBufferDesc.NumElements = NumNativeInstancesAligned;

					Layer.AccelerationStructureIndexBuffer = GraphBuilder.CreateBuffer(AccelerationStructureIndexBufferDesc, TEXT("FRayTracingScene::AccelerationStructureIndexBuffer"));
					GraphBuilder.QueueBufferUpload(Layer.AccelerationStructureIndexBuffer,
						Layer.InitializationData.InstanceGeometryIndices.GetData(),
						Layer.InitializationData.InstanceGeometryIndices.GetTypeSize() * Layer.InitializationData.InstanceGeometryIndices.Num());
				}

				{
					FRDGBufferDesc GeometryHandleBufferDesc;
					GeometryHandleBufferDesc.Usage = EBufferUsageFlags::ShaderResource | EBufferUsageFlags::StructuredBuffer;
					GeometryHandleBufferDesc.BytesPerElement = sizeof(int32);
					GeometryHandleBufferDesc.NumElements = FMath::Max(Layer.GeometryHandles.Num(), 1);

					Layer.GeometryHandleBuffer = GraphBuilder.CreateBuffer(GeometryHandleBufferDesc, TEXT("FRayTracingScene::GeometryHandleBuffer"));
					GraphBuilder.QueueBufferUpload(Layer.GeometryHandleBuffer,
						Layer.GeometryHandles.GetData(),
						Layer.GeometryHandles.GetTypeSize() * Layer.GeometryHandles.Num());
				}
			}
		}

		{
			// Create/resize instance group upload buffer (if necessary)
			const uint32 UploadBufferSize = NumInstanceGroupsAligned * sizeof(FRayTracingInstanceGroup);

			if (!Layer.InstanceGroupUploadBuffer.IsValid()
				|| UploadBufferSize > Layer.InstanceGroupUploadBuffer->GetSize()
				|| UploadBufferSize < Layer.InstanceGroupUploadBuffer->GetSize() / 2)
			{
				const FRHIBufferCreateDesc CreateDesc =
					FRHIBufferCreateDesc::CreateStructured(TEXT("FRayTracingScene::InstanceGroupUploadBuffer"), UploadBufferSize, sizeof(FRayTracingInstanceGroup))
					.AddUsage(EBufferUsageFlags::ShaderResource | EBufferUsageFlags::Volatile)
					.DetermineInitialState();

				Layer.InstanceGroupUploadBuffer = RHICmdList.CreateBuffer(CreateDesc);
				Layer.InstanceGroupUploadSRV = RHICmdList.CreateShaderResourceView(Layer.InstanceGroupUploadBuffer, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Layer.InstanceGroupUploadBuffer));
			}
		}

		{
			// Create/resize instance upload buffer (if necessary)
			const uint32 UploadBufferSize = NumInstanceDescriptorsAligned * sizeof(FRayTracingInstanceDescriptor);

			if (!Layer.InstanceUploadBuffer.IsValid()
				|| UploadBufferSize > Layer.InstanceUploadBuffer->GetSize()
				|| UploadBufferSize < Layer.InstanceUploadBuffer->GetSize() / 2)
			{
				const FRHIBufferCreateDesc CreateDesc =
					FRHIBufferCreateDesc::CreateStructured(TEXT("FRayTracingScene::InstanceUploadBuffer"), UploadBufferSize, sizeof(FRayTracingInstanceDescriptor))
					.AddUsage(EBufferUsageFlags::ShaderResource | EBufferUsageFlags::Volatile)
					.DetermineInitialState();

				Layer.InstanceUploadBuffer = RHICmdList.CreateBuffer(CreateDesc);
				Layer.InstanceUploadSRV = RHICmdList.CreateShaderResourceView(Layer.InstanceUploadBuffer, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Layer.InstanceUploadBuffer));
			}
		}

		{
			const uint32 UploadBufferSize = NumTransformsAligned * sizeof(FVector4f) * 3;

			// Create/resize transform upload buffer (if necessary)
			if (!Layer.TransformUploadBuffer.IsValid()
				|| UploadBufferSize > Layer.TransformUploadBuffer->GetSize()
				|| UploadBufferSize < Layer.TransformUploadBuffer->GetSize() / 2)
			{
				const FRHIBufferCreateDesc CreateDesc =
					FRHIBufferCreateDesc::CreateStructured(TEXT("FRayTracingScene::TransformUploadBuffer"), UploadBufferSize, sizeof(FVector4f))
					.AddUsage(EBufferUsageFlags::ShaderResource | EBufferUsageFlags::Volatile)
					.DetermineInitialState();

				Layer.TransformUploadBuffer = RHICmdList.CreateBuffer(CreateDesc);
				Layer.TransformUploadSRV = RHICmdList.CreateShaderResourceView(Layer.TransformUploadBuffer, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Layer.TransformUploadBuffer));
			}
		}

		FRDGBufferUAVRef DebugInstanceGPUSceneIndexBufferUAV = nullptr;
		if (bNeedsDebugInstanceGPUSceneIndexBuffer)
		{
			FRDGBufferDesc DebugInstanceGPUSceneIndexBufferDesc;
			DebugInstanceGPUSceneIndexBufferDesc.Usage = EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::StructuredBuffer;
			DebugInstanceGPUSceneIndexBufferDesc.BytesPerElement = sizeof(uint32);
			DebugInstanceGPUSceneIndexBufferDesc.NumElements = FMath::Max(NumNativeInstances, 1u);

			Layer.DebugInstanceGPUSceneIndexBuffer = GraphBuilder.CreateBuffer(DebugInstanceGPUSceneIndexBufferDesc, TEXT("FRayTracingScene::DebugInstanceGPUSceneIndexBuffer"));
			DebugInstanceGPUSceneIndexBufferUAV = GraphBuilder.CreateUAV(Layer.DebugInstanceGPUSceneIndexBuffer);

			AddClearUAVPass(GraphBuilder, DebugInstanceGPUSceneIndexBufferUAV, 0xFFFFFFFF);
		}

		if (Layer.InstancesDebugData.Num() > 0 && NumNativeInstances > 0)
		{
			// Create InstanceDebugBuffer (one entry per instance in TLAS)
			// This requires replicating the data in InstancesDebugData (one entry per FRayTracingGeometryInstance) according to NumTransforms in each geometry instance

			check(Layer.InstancesDebugData.Num() == Layer.Instances.Num());

			FRDGUploadData<FRayTracingInstanceDebugData> UploadData(GraphBuilder, NumNativeInstances);

			{
				const uint32 NumItems = Layer.InstancesDebugData.Num();

				// Distribute work evenly to the available task graph workers based on NumItems.
				const uint32 TargetItemsPerTask = 512;
				const uint32 NumThreads = FMath::Min(FTaskGraphInterface::Get().GetNumWorkerThreads(), CVarRHICmdWidth.GetValueOnRenderThread());
				const uint32 NumTasks = FMath::Min(NumThreads, FMath::DivideAndRoundUp(NumItems, TargetItemsPerTask));
				const uint32 NumItemsPerTask = FMath::DivideAndRoundUp(NumItems, NumTasks);

				for (uint32 TaskIndex = 0; TaskIndex < NumTasks; ++TaskIndex)
				{
					const uint32 TaskFirstItemIndex = TaskIndex * NumItemsPerTask;
					const uint32 TaskNumItems = FMath::Min(NumItemsPerTask, NumItems - TaskFirstItemIndex);

					TConstArrayView<FRayTracingGeometryInstance> TaskInstancesData(Layer.Instances.GetData() + TaskFirstItemIndex, TaskNumItems);
					TConstArrayView<FRayTracingInstanceDebugData> TaskInstancesDebugData(Layer.InstancesDebugData.GetData() + TaskFirstItemIndex, TaskNumItems);
					TConstArrayView<uint32> TaskBaseInstancePrefixSum(Layer.InitializationData.BaseInstancePrefixSum.GetData() + TaskFirstItemIndex, TaskNumItems);

					GraphBuilder.AddSetupTask([UploadData, TaskInstancesDebugData, TaskInstancesData, TaskBaseInstancePrefixSum]()
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(FillRayTracingInstanceDebugBuffer);

							for (int32 Index = 0; Index < TaskInstancesDebugData.Num(); ++Index)
							{
								const FRayTracingGeometryInstance& SceneInstance = TaskInstancesData[Index];
								const uint32 BaseInstanceIndex = TaskBaseInstancePrefixSum[Index];

								for (uint32 TransformIndex = 0; TransformIndex < SceneInstance.NumTransforms; ++TransformIndex)
								{
									// write data in the same order used in InstanceBuffer used to build TLAS / InstanceIndex() in hit shaders
									UploadData[BaseInstanceIndex + TransformIndex] = TaskInstancesDebugData[Index];
								}
							}
						});
				}
			}

			Layer.InstanceDebugBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("FRayTracingScene::InstanceDebugData"), UploadData);
		}

		if (NumNativeInstances > 0)
		{
			// Fill instance upload buffer on separate thread since results are only needed in RHI thread
			GraphBuilder.AddCommandListSetupTask(
				[NumInstanceDescriptors,
				NumGPUInstanceGroups = Layer.InitializationData.NumGPUInstanceGroups,
				NumCPUInstanceGroups = Layer.InitializationData.NumCPUInstanceGroups,
				NumNativeGPUSceneInstances = Layer.InitializationData.NumNativeGPUSceneInstances,
				NumNativeCPUInstances = Layer.InitializationData.NumNativeCPUInstances,
				NumGPUInstanceDescriptors = Layer.InitializationData.NumGPUInstanceDescriptors,
				NumCPUInstanceDescriptors = Layer.InitializationData.NumCPUInstanceDescriptors,
				Instances = MakeArrayView(Layer.Instances),
				InstanceGeometryIndices = MakeArrayView(Layer.InitializationData.InstanceGeometryIndices),
				BaseUploadBufferOffsets = MakeArrayView(Layer.InitializationData.BaseUploadBufferOffsets),
				BaseInstancePrefixSum = MakeArrayView(Layer.InitializationData.BaseInstancePrefixSum),
				InstanceGroupEntryRefs = MakeArrayView(Layer.InitializationData.InstanceGroupEntryRefs),
				RayTracingSceneRHI = Layer.RayTracingSceneRHI,
				InstanceGroupUploadBuffer = Layer.InstanceGroupUploadBuffer,
				InstanceUploadBuffer = Layer.InstanceUploadBuffer,
				TransformUploadBuffer = Layer.TransformUploadBuffer,
				PreViewTranslation = this->PreViewTranslation](FRHICommandList& RHICmdList)
				{
					FTaskTagScope TaskTagScope(ETaskTag::EParallelRenderingThread);

					const uint32 NumInstanceGroups = NumGPUInstanceGroups + NumCPUInstanceGroups;

					const uint32 InstanceGroupUploadBytes = NumInstanceGroups * sizeof(FRayTracingInstanceGroup);
					const uint32 InstanceUploadBytes = NumInstanceDescriptors * sizeof(FRayTracingInstanceDescriptor);
					const uint32 TransformUploadBytes = NumNativeCPUInstances * 3 * sizeof(FVector4f);

					FRayTracingInstanceGroup* InstanceGroupUploadData = (FRayTracingInstanceGroup*)RHICmdList.LockBuffer(InstanceGroupUploadBuffer, 0, InstanceGroupUploadBytes, RLM_WriteOnly);
					FRayTracingInstanceDescriptor* InstanceUploadData = (FRayTracingInstanceDescriptor*)RHICmdList.LockBuffer(InstanceUploadBuffer, 0, InstanceUploadBytes, RLM_WriteOnly);
					FVector4f* TransformUploadData = (NumNativeCPUInstances > 0) ? (FVector4f*)RHICmdList.LockBuffer(TransformUploadBuffer, 0, TransformUploadBytes, RLM_WriteOnly) : nullptr;

					FillRayTracingInstanceUploadBuffer(
						PreViewTranslation,
						Instances,
						InstanceGeometryIndices,
						BaseUploadBufferOffsets,
						BaseInstancePrefixSum,
						InstanceGroupEntryRefs,
						NumGPUInstanceGroups,
						NumCPUInstanceGroups,
						NumGPUInstanceDescriptors,
						NumCPUInstanceDescriptors,
						MakeArrayView(InstanceGroupUploadData, NumInstanceGroups),
						MakeArrayView(InstanceUploadData, NumInstanceDescriptors),
						MakeArrayView(TransformUploadData, NumNativeCPUInstances * 3));

					RHICmdList.UnlockBuffer(InstanceGroupUploadBuffer);
					RHICmdList.UnlockBuffer(InstanceUploadBuffer);

					if (NumNativeCPUInstances > 0)
					{
						RHICmdList.UnlockBuffer(TransformUploadBuffer);
					}
				});

			GraphBuilder.AddCommandListSetupTask([&Layer](FRHICommandList& RHICmdList)
				{
					for (uint32 GPUIndex : RHICmdList.GetGPUMask())
					{
						FRayTracingAccelerationStructureAddress* AddressesPtr = (FRayTracingAccelerationStructureAddress*)RHICmdList.LockBufferMGPU(
							Layer.AccelerationStructureAddressesBuffer.Buffer,
							GPUIndex,
							0,
							Layer.InitializationData.ReferencedGeometries.Num() * sizeof(FRayTracingAccelerationStructureAddress), RLM_WriteOnly);

						const TArrayView<FRHIRayTracingGeometry*> ReferencedGeometries = RHICmdList.AllocArray(MakeConstArrayView(Layer.InitializationData.ReferencedGeometries));

						RHICmdList.EnqueueLambda([AddressesPtr, ReferencedGeometries, GPUIndex](FRHICommandListBase&)
							{
								TRACE_CPUPROFILER_EVENT_SCOPE(GetAccelerationStructuresAddresses);

								for (int32 GeometryIndex = 0; GeometryIndex < ReferencedGeometries.Num(); ++GeometryIndex)
								{
									AddressesPtr[GeometryIndex] = ReferencedGeometries[GeometryIndex]->GetAccelerationStructureAddress(GPUIndex);
								}
							});

						RHICmdList.UnlockBufferMGPU(Layer.AccelerationStructureAddressesBuffer.Buffer, GPUIndex);
					}
				});

			FBuildInstanceBufferPassParams* PassParams = GraphBuilder.AllocParameters<FBuildInstanceBufferPassParams>();
			PassParams->InstanceBuffer = GraphBuilder.CreateUAV(Layer.InstanceBuffer);
			PassParams->DebugInstanceGPUSceneIndexBuffer = DebugInstanceGPUSceneIndexBufferUAV;
			PassParams->Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
			PassParams->OutputStats = STATS ? InstanceStatsBufferUAV : nullptr;

			GraphBuilder.AddPass(
				RDG_EVENT_NAME("RayTracingBuildInstanceBuffer"),
				PassParams,
				ComputePassFlags,
				[PassParams,
				this,
				&Layer,
				LayerIndex,
				GPUScene,
				NumNativeGPUSceneInstances = Layer.InitializationData.NumNativeGPUSceneInstances,
				NumNativeCPUInstances = Layer.InitializationData.NumNativeCPUInstances,
				NumGPUInstanceGroups = Layer.InitializationData.NumGPUInstanceGroups,
				NumCPUInstanceGroups = Layer.InitializationData.NumCPUInstanceGroups,
				NumGPUInstanceDescriptors = Layer.InitializationData.NumGPUInstanceDescriptors,
				NumCPUInstanceDescriptors = Layer.InitializationData.NumCPUInstanceDescriptors,
				CullingParameters = View.RayTracingCullingParameters
				](FRHICommandList& RHICmdList)
				{
					BuildRayTracingInstanceBuffer(
						RHICmdList,
						GPUScene,
						FDFVector3(PreViewTranslation),
						PassParams->InstanceBuffer->GetRHI(),
						Layer.InstanceGroupUploadSRV,
						Layer.InstanceUploadSRV,
						Layer.AccelerationStructureAddressesBuffer.SRV,
						Layer.TransformUploadSRV,
						NumNativeGPUSceneInstances,
						NumNativeCPUInstances,
						NumGPUInstanceGroups,
						NumCPUInstanceGroups,
						NumGPUInstanceDescriptors,
						NumCPUInstanceDescriptors,
						&CullingParameters,
						PassParams->OutputStats ? PassParams->OutputStats->GetRHI() : nullptr,
						LayerIndex,
						PassParams->DebugInstanceGPUSceneIndexBuffer ? PassParams->DebugInstanceGPUSceneIndexBuffer->GetRHI() : nullptr);
				});
		}
	}

#if DO_CHECK
	uint32 LayersTotalNumSegments = 0;
	for (uint32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
	{
		LayersTotalNumSegments += Layers[LayerIndex].InitializationData.TotalNumSegments;
	}
	
	checkf(LayersTotalNumSegments <= NumSegments, TEXT("Ray tracing scene layers use more segments than the number used to create SBTs"));
#endif
}

BEGIN_SHADER_PARAMETER_STRUCT(FRayTracingSceneBuildPassParams, )
	RDG_BUFFER_ACCESS(ScratchBuffer, ERHIAccess::UAVCompute)
	RDG_BUFFER_ACCESS(InstanceBuffer, ERHIAccess::SRVCompute)
	RDG_BUFFER_ACCESS(TLASBuffer, ERHIAccess::BVHWrite)

	RDG_BUFFER_ACCESS(DynamicGeometryScratchBuffer, ERHIAccess::UAVCompute)
END_SHADER_PARAMETER_STRUCT()

void FRayTracingScene::Build(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags, FRDGBufferRef DynamicGeometryScratchBuffer)
{
	const uint8 NumLayers = uint8(ERayTracingSceneLayer::NUM);
	
	for (uint32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
	{
		FLayer& Layer = Layers[LayerIndex];

		FRayTracingSceneBuildPassParams* PassParams = GraphBuilder.AllocParameters<FRayTracingSceneBuildPassParams>();
		PassParams->ScratchBuffer = Layer.BuildScratchBuffer;
		PassParams->InstanceBuffer = Layer.InstanceBuffer;
		PassParams->TLASBuffer = Layer.RayTracingSceneBufferRDG;
		PassParams->DynamicGeometryScratchBuffer = DynamicGeometryScratchBuffer; // TODO: Is this necessary?

		GraphBuilder.AddPass(RDG_EVENT_NAME("RayTracingBuildScene"), PassParams, ComputePassFlags,
			[PassParams, this, &Layer](FRHICommandList& RHICmdList)
			{
				FRayTracingSceneBuildParams BuildParams;
				BuildParams.Scene = Layer.RayTracingSceneRHI;
				BuildParams.ScratchBuffer = PassParams->ScratchBuffer->GetRHI();
				BuildParams.ScratchBufferOffset = 0;
				BuildParams.InstanceBuffer = PassParams->InstanceBuffer->GetRHI();
				BuildParams.InstanceBufferOffset = 0;
				BuildParams.NumInstances = Layer.InitializationData.NumNativeCPUInstances + Layer.InitializationData.NumNativeGPUSceneInstances;
				BuildParams.ReferencedGeometries = Layer.InitializationData.ReferencedGeometries;

				RHICmdList.BindAccelerationStructureMemory(Layer.RayTracingSceneRHI, PassParams->TLASBuffer->GetRHI(), 0);
				RHICmdList.BuildAccelerationStructure(BuildParams);
			});
	}
}

struct FRayTracingProcessFeedbackCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRayTracingProcessFeedbackCS);
	SHADER_USE_PARAMETER_STRUCT(FRayTracingProcessFeedbackCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )		
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, GeometryHitCountBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, RWGeometryHandleBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, AccelerationStructureIndexBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWGeometryHandleAllocator)
		SHADER_PARAMETER(uint32, NumGeometries)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 ThreadGroupSize = 64;

	static inline void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);

		// Force DXC to avoid shader reflection issues.
		OutEnvironment.CompilerFlags.Add(CFLAG_ForceDXC);
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsRayTracingEnabledForProject(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FRayTracingProcessFeedbackCS, "/Engine/Private/Raytracing/RayTracingFeedback.usf", "RayTracingProcessFeedbackCS", SF_Compute);

struct FRayTracingUpdateGeometryHitCountCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRayTracingUpdateGeometryHitCountCS);
	SHADER_USE_PARAMETER_STRUCT(FRayTracingUpdateGeometryHitCountCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, GeometryHandleBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, InstanceHitCountBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, RWGeometryHitCountBuffer)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer, RWGeometryHandleBuffer)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer, AccelerationStructureIndexBuffer)

		SHADER_PARAMETER(uint32, NumInstances)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 ThreadGroupSize = 64;

	static inline void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);

		// Force DXC to avoid shader reflection issues.
		OutEnvironment.CompilerFlags.Add(CFLAG_ForceDXC);
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsRayTracingEnabledForProject(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FRayTracingUpdateGeometryHitCountCS, "/Engine/Private/Raytracing/RayTracingFeedback.usf", "RayTracingUpdateGeometryHitCountCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FFeedbackReadbackPassParameters, )
	RDG_BUFFER_ACCESS(HandleBuffer, ERHIAccess::CopySrc)
	RDG_BUFFER_ACCESS(CountBuffer, ERHIAccess::CopySrc)	
END_SHADER_PARAMETER_STRUCT()

void FRayTracingScene::FinishTracingFeedback(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags)
{
	RDG_EVENT_SCOPE(GraphBuilder, "RayTracingScene::FinishTracingFeedback");
	
	const FLayer& Layer = Layers[0];
	const uint32 NumGeometries = (uint32)Layer.InitializationData.ReferencedGeometries.Num();
	const uint32 NumInstances = Layer.InitializationData.NumNativeCPUInstances + Layer.InitializationData.NumNativeGPUSceneInstances;

	if (NumGeometries == 0 || !bTracingFeedbackEnabled)
	{
		return;
	}

	FRDGBufferRef GeometryHandleBuffer;

	FRDGBufferDesc GeometryHandleBufferDesc;
	GeometryHandleBufferDesc.Usage = EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::StructuredBuffer | EBufferUsageFlags::SourceCopy;
	GeometryHandleBufferDesc.BytesPerElement = sizeof(int32);
	GeometryHandleBufferDesc.NumElements = NumGeometries;

	GeometryHandleBuffer = GraphBuilder.CreateBuffer(GeometryHandleBufferDesc, TEXT("FRayTracingScene::GeometryHandleBuffer"));

	// Update geometry hit count
	FRDGBufferRef GeometryHitCountBuffer;
	{
		FRDGBufferDesc GeometryHitCountBufferDesc;
		GeometryHitCountBufferDesc.Usage = EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource | EBufferUsageFlags::StructuredBuffer;
		GeometryHitCountBufferDesc.BytesPerElement = sizeof(uint32);
		GeometryHitCountBufferDesc.NumElements = NumGeometries;

		GeometryHitCountBuffer = GraphBuilder.CreateBuffer(GeometryHitCountBufferDesc, TEXT("FRayTracingScene::GeometryHitCountBuffer"));
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GeometryHitCountBuffer), 0);

		FRayTracingUpdateGeometryHitCountCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FRayTracingUpdateGeometryHitCountCS::FParameters>();

		PassParameters->GeometryHandleBuffer = GraphBuilder.CreateSRV(Layer.GeometryHandleBuffer);
		PassParameters->AccelerationStructureIndexBuffer = GraphBuilder.CreateSRV(Layer.AccelerationStructureIndexBuffer);
		PassParameters->InstanceHitCountBuffer = GraphBuilder.CreateSRV(Layer.InstanceHitCountBuffer);
		PassParameters->RWGeometryHitCountBuffer = GraphBuilder.CreateUAV(GeometryHitCountBuffer);
		PassParameters->RWGeometryHandleBuffer = GraphBuilder.CreateUAV(GeometryHandleBuffer);
		PassParameters->NumInstances = NumInstances;

		const FIntVector GroupSize = FComputeShaderUtils::GetGroupCountWrapped(NumInstances, FRayTracingUpdateGeometryHitCountCS::ThreadGroupSize);

		TShaderRef<FRayTracingUpdateGeometryHitCountCS> ComputeShader = GetGlobalShaderMap(GMaxRHIFeatureLevel)->GetShader<FRayTracingUpdateGeometryHitCountCS>();
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("FRayTracingScene::RayTracingUpdateGeometryHitCount"),
			ComputePassFlags,
			ComputeShader,
			PassParameters,
			GroupSize);
	}	

	// Fill geometry handle buffer	
	FRDGBufferRef GeometryHandleAllocatorBuffer;
	{
		FRDGBufferDesc GeometryHandleAllocatorBufferDesc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1);
		GeometryHandleAllocatorBufferDesc.Usage = EBufferUsageFlags(GeometryHandleAllocatorBufferDesc.Usage | BUF_SourceCopy);
		GeometryHandleAllocatorBuffer = GraphBuilder.CreateBuffer(GeometryHandleAllocatorBufferDesc, TEXT("FRayTracingScene::GeometryHandleAllocator"));
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(GeometryHandleAllocatorBuffer, PF_R32_UINT), 0);

		FRayTracingProcessFeedbackCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FRayTracingProcessFeedbackCS::FParameters>();
		PassParameters->AccelerationStructureIndexBuffer = GraphBuilder.CreateSRV(Layer.AccelerationStructureIndexBuffer);
		PassParameters->GeometryHitCountBuffer = GraphBuilder.CreateSRV(GeometryHitCountBuffer);
		PassParameters->RWGeometryHandleBuffer = GraphBuilder.CreateUAV(GeometryHandleBuffer);
		PassParameters->RWGeometryHandleAllocator = GraphBuilder.CreateUAV(GeometryHandleAllocatorBuffer, PF_R32_UINT);
		PassParameters->NumGeometries = NumGeometries;

		const FIntVector GroupSize = FComputeShaderUtils::GetGroupCountWrapped(NumGeometries, FRayTracingProcessFeedbackCS::ThreadGroupSize);

		TShaderRef<FRayTracingProcessFeedbackCS> ComputeShader = GetGlobalShaderMap(GMaxRHIFeatureLevel)->GetShader<FRayTracingProcessFeedbackCS>();
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("FRayTracingScene::FinishTracingFeedback"),			
			ComputePassFlags,
			ComputeShader,
			PassParameters,
			GroupSize);
	}	

	// Readback
	//  if necessary create readback buffers
	if (FeedbackReadback.IsEmpty())
	{
		FeedbackReadback.SetNum(MaxReadbackBuffers);

		for (uint32 Index = 0; Index < MaxReadbackBuffers; ++Index)
		{
			FeedbackReadback[Index].GeometryHandleReadbackBuffer = new FRHIGPUBufferReadback(TEXT("FRayTracingScene::FeedbackReadbackBuffer::GeometryHandles"));
			FeedbackReadback[Index].GeometryCountReadbackBuffer = new FRHIGPUBufferReadback(TEXT("FRayTracingScene::FeedbackReadbackBuffer::GeometryCount"));			
		}
	}

	// copy feedback to readback buffer
	{
		FFeedbackReadbackPassParameters* PassParameters = GraphBuilder.AllocParameters<FFeedbackReadbackPassParameters>();
		PassParameters->HandleBuffer = GeometryHandleBuffer;
		PassParameters->CountBuffer = GeometryHandleAllocatorBuffer;

		GraphBuilder.AddPass(RDG_EVENT_NAME("FRayTracingScene::FeedbackReadback"), PassParameters, ERDGPassFlags::Readback,
			[HandleReadbackBuffer = FeedbackReadback[FeedbackReadbackWriteIndex].GeometryHandleReadbackBuffer,
			CountReadbackBuffer = FeedbackReadback[FeedbackReadbackWriteIndex].GeometryCountReadbackBuffer,
			PassParameters]
			(FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				HandleReadbackBuffer->EnqueueCopy(RHICmdList, PassParameters->HandleBuffer->GetRHI(), 0u);
				CountReadbackBuffer->EnqueueCopy(RHICmdList, PassParameters->CountBuffer->GetRHI(), 0u);
			});

		FeedbackReadbackWriteIndex = (FeedbackReadbackWriteIndex + 1u) % MaxReadbackBuffers;
		FeedbackReadbackNumPending = FMath::Min(FeedbackReadbackNumPending + 1u, MaxReadbackBuffers);

		while (FeedbackReadbackNumPending > 0)
		{
			uint32 Index = (FeedbackReadbackWriteIndex + MaxReadbackBuffers - FeedbackReadbackNumPending) % MaxReadbackBuffers;
			FRHIGPUBufferReadback* GeometryHandleReadbackBuffer = FeedbackReadback[Index].GeometryHandleReadbackBuffer;
			FRHIGPUBufferReadback* GeometryCountReadbackBuffer = FeedbackReadback[Index].GeometryCountReadbackBuffer;
			check(GeometryHandleReadbackBuffer->IsReady() == GeometryCountReadbackBuffer->IsReady());
			if (GeometryHandleReadbackBuffer->IsReady() && GeometryCountReadbackBuffer->IsReady())
			{
				FeedbackReadbackNumPending--;
				
				const uint32* GeometryCountPtr = (const uint32*)GeometryCountReadbackBuffer->Lock(sizeof(uint32));
				const uint32 GeometryCount = GeometryCountPtr[0];
				GeometryCountReadbackBuffer->Unlock();

				const int32* GeometryHandlesPtr = (const int32*)GeometryHandleReadbackBuffer->Lock(sizeof(int32) * GeometryCount);

				for (uint32 i = 0; i < GeometryCount; i++)
				{					
					if (ensure(GeometryHandlesPtr[i] != INDEX_NONE))
					{
						GRayTracingGeometryManager->AddVisibleGeometry(GeometryHandlesPtr[i]);
					}				
				}

				GeometryHandleReadbackBuffer->Unlock();
			}
			else
			{
				break;
			}
		}
	}
}

void FRayTracingScene::FinishStats(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags)
{
	//  if necessary create readback buffers
	if (StatsReadbackBuffers.IsEmpty())
	{
		StatsReadbackBuffers.SetNum(MaxReadbackBuffers);

		for (uint32 Index = 0; Index < MaxReadbackBuffers; ++Index)
		{
			StatsReadbackBuffers[Index] = new FRHIGPUBufferReadback(TEXT("FRayTracingScene::StatsReadbackBuffer"));
		}
	}

	// copy stats to readback buffer
	if (InstanceStatsBuffer != nullptr)
	{
		AddReadbackBufferPass(GraphBuilder, RDG_EVENT_NAME("FRayTracingScene::StatsReadback"), InstanceStatsBuffer,
			[ReadbackBuffer = StatsReadbackBuffers[StatsReadbackBuffersWriteIndex], InstanceStatsBuffer = InstanceStatsBuffer](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				ReadbackBuffer->EnqueueCopy(RHICmdList, InstanceStatsBuffer->GetRHI(), 0u);
			});

		StatsReadbackBuffersWriteIndex = (StatsReadbackBuffersWriteIndex + 1u) % MaxReadbackBuffers;
		StatsReadbackBuffersNumPending = FMath::Min(StatsReadbackBuffersNumPending + 1u, MaxReadbackBuffers);
	}

	uint32 TotalNumNativeInstances = 0;
	uint32 TotalNumActiveInstances = 0;

	const uint8 NumLayers = uint8(ERayTracingSceneLayer::NUM);

	// process ready results
	while (StatsReadbackBuffersNumPending > 0)
	{
		uint32 Index = (StatsReadbackBuffersWriteIndex + MaxReadbackBuffers - StatsReadbackBuffersNumPending) % MaxReadbackBuffers;
		FRHIGPUBufferReadback* ReadbackBuffer = StatsReadbackBuffers[Index];
		if (ReadbackBuffer->IsReady())
		{
			StatsReadbackBuffersNumPending--;

			auto ReadbackBufferPtr = (const FInstanceBufferStats*)ReadbackBuffer->Lock(sizeof(FInstanceBufferStats) * NumLayers);

			for (uint32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
			{
				FLayer& Layer = Layers[LayerIndex];

				const uint32 LayerNumNativeInstances = Layer.InitializationData.NumNativeGPUSceneInstances + Layer.InitializationData.NumNativeCPUInstances;

				Layer.NumActiveInstances = FMath::Min(ReadbackBufferPtr[LayerIndex], LayerNumNativeInstances);

				TotalNumNativeInstances += LayerNumNativeInstances;
				TotalNumActiveInstances += Layer.NumActiveInstances;
			}

			ReadbackBuffer->Unlock();
		}
		else
		{
			break;
		}
	}

	SET_DWORD_STAT(STAT_RayTracingTotalInstances, TotalNumNativeInstances);
	SET_DWORD_STAT(STAT_RayTracingActiveInstances, TotalNumActiveInstances);
}

void FRayTracingScene::PostRender(FRDGBuilder& GraphBuilder, ERDGPassFlags ComputePassFlags)
{
	FinishTracingFeedback(GraphBuilder, ComputePassFlags);
	FinishStats(GraphBuilder, ComputePassFlags);
}

bool FRayTracingScene::IsCreated() const
{
	return bUsedThisFrame;
}

FRHIRayTracingScene* FRayTracingScene::GetRHIRayTracingScene(ERayTracingSceneLayer Layer) const
{
	return Layers[uint8(Layer)].RayTracingSceneRHI.GetReference();
}

FRHIRayTracingScene* FRayTracingScene::GetRHIRayTracingSceneChecked(ERayTracingSceneLayer Layer) const
{
	FRHIRayTracingScene* Result = GetRHIRayTracingScene(Layer);
	checkf(Result, TEXT("Ray tracing scene was not created. Perhaps Create() was not called."));
	return Result;
}

FShaderResourceViewRHIRef FRayTracingScene::CreateLayerViewRHI(FRHICommandListBase& RHICmdList, ERayTracingSceneLayer InLayer) const
{
	const FLayer& Layer = Layers[uint8(InLayer)];
	checkf(Layer.RayTracingScenePooledBuffer, TEXT("Ray tracing scene was not created. Perhaps Create() was not called."));
	return RHICmdList.CreateShaderResourceView(FShaderResourceViewInitializer(Layer.RayTracingScenePooledBuffer->GetRHI(), Layer.RayTracingSceneRHI, 0));
}

FRDGBufferSRVRef FRayTracingScene::GetLayerView(ERayTracingSceneLayer Layer) const
{
	checkf(Layers[uint8(Layer)].RayTracingSceneBufferSRV, TEXT("Ray tracing scene SRV was not created. Perhaps Create() was not called."));
	return Layers[uint8(Layer)].RayTracingSceneBufferSRV;
}

FRDGBufferUAVRef FRayTracingScene::GetInstanceHitCountBufferUAV(ERayTracingSceneLayer Layer) const
{
	return bTracingFeedbackEnabled ? Layers[uint8(Layer)].InstanceHitCountBufferUAV : nullptr;
}

uint32 FRayTracingScene::GetNumNativeInstances(ERayTracingSceneLayer InLayer) const
{
	const FLayer& Layer = Layers[uint8(InLayer)];
	checkf(bInitializationDataBuilt, TEXT("Must call BuildInitializationData() or Create() before using GetNumNativeInstances()."));
	return Layer.InitializationData.NumNativeCPUInstances + Layer.InitializationData.NumNativeGPUSceneInstances;
}

FRayTracingScene::FInstanceHandle FRayTracingScene::AddInstance(FRayTracingGeometryInstance Instance, ERayTracingSceneLayer InLayer, const FPrimitiveSceneProxy* Proxy, bool bDynamic, int32 GeometryHandle)
{
	FLayer& Layer = Layers[uint8(InLayer)];

	FRHIRayTracingGeometry* GeometryRHI = Instance.GeometryRHI;

	const uint32 InstanceIndex = Layer.Instances.Add(MoveTemp(Instance));

	if (bTracingFeedbackEnabled)
	{
		Layer.GeometryHandles.Add(GeometryHandle);
		check(Layer.Instances.Num() == Layer.GeometryHandles.Num());
	}

	if (bInstanceDebugDataEnabled)
	{
		FRayTracingInstanceDebugData& InstanceDebugData = Layer.InstancesDebugData.AddDefaulted_GetRef();
		InstanceDebugData.Flags = bDynamic ? 1 : 0;
		InstanceDebugData.GeometryAddress = uint64(GeometryRHI);

		if (Proxy)
		{
			InstanceDebugData.ProxyHash = Proxy->GetTypeHash();
		}

		check(Layer.Instances.Num() == Layer.InstancesDebugData.Num());
	}

	return { InLayer, InstanceIndex };
}

FRayTracingScene::FInstanceRange FRayTracingScene::AllocateInstanceRangeUninitialized(uint32 NumInstances, ERayTracingSceneLayer InLayer)
{
	FLayer& Layer = Layers[uint8(InLayer)];

	const uint32 OldNum = Layer.Instances.AddUninitialized(NumInstances);

	if (bTracingFeedbackEnabled)
	{
		Layer.GeometryHandles.AddUninitialized(NumInstances);
		check(Layer.Instances.Num() == Layer.GeometryHandles.Num());
	}

	if (bInstanceDebugDataEnabled)
	{
		Layer.InstancesDebugData.AddUninitialized(NumInstances);

		check(Layer.Instances.Num() == Layer.InstancesDebugData.Num());
	}

	return { InLayer, OldNum, NumInstances };
}

void FRayTracingScene::SetInstance(FInstanceRange InstanceRange, uint32 InstanceIndexInRange, FRayTracingGeometryInstance InInstance, const FPrimitiveSceneProxy* Proxy, bool bDynamic, int32 GeometryHandle)
{
	checkf(InstanceIndexInRange < InstanceRange.Num, TEXT("InstanceIndexInRange (%d) is out of bounds for the range (%d)"), InstanceIndexInRange, InstanceRange.Num);

	FLayer& Layer = Layers[uint8(InstanceRange.Layer)];

	const uint32 InstanceIndex = InstanceRange.StartIndex + InstanceIndexInRange;

	FRHIRayTracingGeometry* GeometryRHI = InInstance.GeometryRHI;

	FRayTracingGeometryInstance* Instance = &Layer.Instances[InstanceIndex];
	new (Instance) FRayTracingGeometryInstance(MoveTemp(InInstance));

	if (bTracingFeedbackEnabled)
	{
		Layer.GeometryHandles[InstanceIndex] = GeometryHandle;
	}

	if (bInstanceDebugDataEnabled)
	{
		FRayTracingInstanceDebugData InstanceDebugData;
		InstanceDebugData.Flags = bDynamic ? 1 : 0;
		InstanceDebugData.GeometryAddress = uint64(GeometryRHI);

		if (Proxy)
		{
			InstanceDebugData.ProxyHash = Proxy->GetTypeHash();
		}

		Layer.InstancesDebugData[InstanceIndex] = InstanceDebugData;

		check(Layer.Instances.Num() == Layer.InstancesDebugData.Num());
	}
}

void FRayTracingScene::Reset(bool bInInstanceDebugDataEnabled)
{
	const uint8 NumLayers = uint8(ERayTracingSceneLayer::NUM);

	for (uint32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
	{
		FLayer& Layer = Layers[LayerIndex];

		Layer.Instances.Reset();
		Layer.InstancesDebugData.Reset();

		Layer.RayTracingSceneRHI = nullptr;
		Layer.RayTracingSceneBufferRDG = nullptr;
		Layer.RayTracingSceneBufferSRV = nullptr;

		Layer.InstanceBuffer = nullptr;
		Layer.BuildScratchBuffer = nullptr;
		Layer.InstanceDebugBuffer = nullptr;
		Layer.DebugInstanceGPUSceneIndexBuffer = nullptr;

		Layer.InstanceHitCountBuffer = nullptr;
		Layer.AccelerationStructureIndexBuffer = nullptr;
		Layer.GeometryHandleBuffer = nullptr;
		Layer.GeometryHandles.Reset();		
	}

	InstanceStatsBuffer = nullptr;

	CallableCommands.Reset();
	UniformBuffers.Reset();
	GeometriesToBuild.Reset();

	NumSegments = 0;
	NumMissShaderSlots = 1;
	NumCallableShaderSlots = 0;

	Allocator.Flush();

	bInstanceDebugDataEnabled = bInInstanceDebugDataEnabled;
}

void FRayTracingScene::EndFrame()
{
	Reset(false);

	// Release the resources if ray tracing wasn't used
	if (!bUsedThisFrame)
	{
		const uint8 NumLayers = uint8(ERayTracingSceneLayer::NUM);

		for (uint32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
		{
			Layers[LayerIndex] = {};
		}

		CallableCommands.Empty();
		UniformBuffers.Empty();
		GeometriesToBuild.Empty();

		ReleaseFeedbackReadbackBuffers();
		ReleaseReadbackBuffers();
	}

	bUsedThisFrame = false;
	bInitializationDataBuilt = false;
}

void FRayTracingScene::ReleaseReadbackBuffers()
{
	for (auto& ReadbackBuffer : StatsReadbackBuffers)
	{
		delete ReadbackBuffer;
	}

	StatsReadbackBuffers.Empty();

	StatsReadbackBuffersWriteIndex = 0;
	StatsReadbackBuffersNumPending = 0;
}

void FRayTracingScene::ReleaseFeedbackReadbackBuffers()
{
	for (auto& ReadbackBuffer : FeedbackReadback)
	{
		delete ReadbackBuffer.GeometryHandleReadbackBuffer;
		delete ReadbackBuffer.GeometryCountReadbackBuffer;
	}
	FeedbackReadback.Empty();

	FeedbackReadbackWriteIndex = 0;
	FeedbackReadbackNumPending = 0;
}

#endif // RHI_RAYTRACING
