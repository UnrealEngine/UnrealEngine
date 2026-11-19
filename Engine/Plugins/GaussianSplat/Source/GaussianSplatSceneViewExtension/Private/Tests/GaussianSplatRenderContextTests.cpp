// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "GaussianSplatRenderContext.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderingThread.h"
#include "RHI.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGaussianSplatRenderContextMemoryTest, "GaussianSplat.RenderContext.BufferMemory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGaussianSplatRenderContextMemoryTest::RunTest(const FString& Parameters)
{
	uint64 EmptyBytes = MAX_uint64;
	uint64 ClusterBytes = 0;
	uint64 ShadingBytes = 0;
	uint64 HardwareBytes = 0;
	uint64 LargeBytes = 0;
	ENQUEUE_RENDER_COMMAND(GaussianSplatRenderContextMemory)(
		[&](FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			GaussianSplat::FRenderBuffers Buffers;
			EmptyBytes = Buffers.GetSizeInBytes();
			Buffers.ClusterIndices = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 3), TEXT("Test.ClusterIndices"));
			Buffers.ClusterCount = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1), TEXT("Test.ClusterCount"));
			ClusterBytes = Buffers.GetSizeInBytes();
			Buffers.ShadedSplats = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(24, 7), TEXT("Test.Shaded"));
			Buffers.SplatCount = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1), TEXT("Test.Count"));
			Buffers.ShadeIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(1), TEXT("Test.ShadeArgs"));
			ShadingBytes = Buffers.GetSizeInBytes();
			Buffers.GatheredSplats = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(24, 7), TEXT("Test.Gathered"));
			Buffers.DrawIndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndirectParameters>(1), TEXT("Test.DrawArgs"));
			for (int32 Index = 0; Index < 2; ++Index)
			{
				Buffers.SortKeys[Index] = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 7), TEXT("Test.Keys"));
				Buffers.SortValues[Index] = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 7), TEXT("Test.Values"));
			}

			HardwareBytes = Buffers.GetSizeInBytes();
			for (int32 Index = 0; Index < 2; ++Index)
			{
				Buffers.SortKeys[Index] = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1u << 28), TEXT("Test.LargeKeys"));
				Buffers.SortValues[Index] = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1u << 28), TEXT("Test.LargeValues"));
			}

			LargeBytes = Buffers.GetSizeInBytes();
			// No passes consume these descriptors, so the test never allocates the large buffers on the GPU.
			GraphBuilder.Execute();
		}
	);
	FlushRenderingCommands();

	TestEqual(TEXT("Absent optional buffers cost no bytes"), EmptyBytes, uint64(0));
	TestEqual(TEXT("Cluster selection includes indices and count"), ClusterBytes, uint64(16));
	TestEqual(TEXT("Shading includes cluster buffers, shaded splats, count, and dispatch arguments"), ShadingBytes, uint64(200));
	TestEqual(TEXT("Hardware buffers include both sort pairs, gathered data, and draw arguments"), HardwareBytes, uint64(496));
	TestEqual(TEXT("Aggregate accounting remains valid above 4 GiB"), LargeBytes, (uint64(1) << 32) + 384);
	return true;
}

#endif
