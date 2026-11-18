// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/GroomGPUTestHooks.h"

#include "GlobalShader.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomResources.h"
#include "HairCardsDatas.h"
#include "HairStrandsMeshProjection.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"

namespace UE::Groom::Test
{
	static constexpr int32 GroupIndex = 0;
	static constexpr int32 HairLODIndex = 0;

	// Deformed buffers lack BUF_SourceCopy, which staging copies require
	static void EnqueueReadback(FRDGBuilder& GraphBuilder, FRHIGPUBufferReadback* Readback, FRDGBufferRef Buffer, uint32 NumBytes)
	{
		FRDGBufferDesc Desc = Buffer->Desc;
		Desc.Usage |= BUF_SourceCopy;
		FRDGBufferRef Copy = GraphBuilder.CreateBuffer(Desc, TEXT("GroomGPUTest.Readback"));
		AddCopyBufferPass(GraphBuilder, Copy, Buffer);
		AddEnqueueCopyPass(GraphBuilder, Readback, Copy, NumBytes);
	}

	static void ReadBack(FRHIGPUBufferReadback& Readback, uint32 NumBytes, TArray<uint8>& Out)
	{
		Out.SetNumUninitialized(NumBytes);
		FMemory::Memcpy(Out.GetData(), Readback.Lock(NumBytes), NumBytes);
		Readback.Unlock();
	}

	static FHairStrandsRestRootResource* GetSimRootResource(UGroomBindingAsset* Binding)
	{
		const UGroomBindingAsset::FHairGroupResources& BindingResources = Binding->GetHairGroupResources();
		return BindingResources.IsValidIndex(GroupIndex) ? BindingResources[GroupIndex].SimRootResources : nullptr;
	}

	// Deformed resources are owned here rather than by a component, so no world or frame is needed
	template<typename TDeformedResource, typename TRestResource, typename TBulkData, typename TAddPass>
	static bool RunRBFPass(TRestResource* RestResource, const TBulkData& BulkData, FHairStrandsRestRootResource* RestRootResource, int32 MeshLODIndex, TAddPass AddPass, TArray<uint8>& OutPrevious, TArray<uint8>& OutCurrent)
	{
		// An invalid mesh LOD makes the pass a silent no-op, which would read back as a held pose
		if (!RestResource || !RestRootResource || !RestRootResource->IsDataValid(MeshLODIndex))
		{
			return false;
		}

		const FHairResourceName ResourceName(TEXT("GroomGPUTest"));
		TDeformedResource* DeformedResource = new TDeformedResource(BulkData, true, ResourceName, NAME_None);
		FHairStrandsDeformedRootResource* DeformedRootResource = new FHairStrandsDeformedRootResource(RestRootResource, EHairStrandsResourcesType::Guides, ResourceName, NAME_None);

		ENQUEUE_RENDER_COMMAND(GroomRBFTest)([&](FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			EHairResourceStatus Status;
			RestRootResource->Allocate(GraphBuilder, EHairResourceLoadingType::Sync, Status, MeshLODIndex);
			DeformedRootResource->Allocate(GraphBuilder, EHairResourceLoadingType::Sync, Status, MeshLODIndex);
			DeformedResource->Allocate(GraphBuilder, EHairResourceLoadingType::Sync, Status);

			const FRDGExternalBuffer& Current = DeformedResource->GetBuffer(TDeformedResource::Current);
			const uint32 NumBytes = GetBufferTotalNumBytes(Current);
			FRDGBufferRef PreviousBuffer = GraphBuilder.RegisterExternalBuffer(DeformedResource->GetBuffer(TDeformedResource::Previous).Buffer);
			FRDGBufferRef CurrentBuffer = GraphBuilder.RegisterExternalBuffer(Current.Buffer);

			// Both buffers start at rest, so without a non-rest seed a pass that resets to rest would still read back as held
			GraphBuilder.UseInternalAccessMode(CurrentBuffer);
			AddClearUAVFloatPass(GraphBuilder, GraphBuilder.CreateUAV(CurrentBuffer, FHairCardsPositionFormat::Format), RBFTestSeedValue);
			GraphBuilder.UseExternalAccessMode(CurrentBuffer, ERHIAccess::SRVMask, ERHIPipeline::All);

			AddPass(GraphBuilder, GetGlobalShaderMap(GMaxRHIShaderPlatform), MeshLODIndex, RestResource, DeformedResource, RestRootResource, DeformedRootResource);

			// The pass leaves both in external SRV access
			GraphBuilder.UseInternalAccessMode({ PreviousBuffer, CurrentBuffer });

			FRHIGPUBufferReadback PreviousReadback(TEXT("GroomGPUTest.Previous"));
			FRHIGPUBufferReadback CurrentReadback(TEXT("GroomGPUTest.Current"));
			EnqueueReadback(GraphBuilder, &PreviousReadback, PreviousBuffer, NumBytes);
			EnqueueReadback(GraphBuilder, &CurrentReadback, CurrentBuffer, NumBytes);
			GraphBuilder.Execute();

			RHICmdList.SubmitAndBlockUntilGPUIdle();
			ReadBack(PreviousReadback, NumBytes, OutPrevious);
			ReadBack(CurrentReadback, NumBytes, OutCurrent);

			DeformedResource->ReleaseResource();
			DeformedRootResource->ReleaseResource();
			delete DeformedResource;
			delete DeformedRootResource;
		});
		FlushRenderingCommands();
		return OutCurrent.Num() > 0;
	}

	bool ReadBackBuffer(TRefCountPtr<FRDGPooledBuffer>&& Buffer, uint32 NumBytes, TArray<uint8>& Out)
	{
		if (!Buffer)
		{
			return false;
		}
		ENQUEUE_RENDER_COMMAND(GroomReadBackBuffer)([&Out, NumBytes, Buffer = MoveTemp(Buffer)](FRHICommandListImmediate& RHICmdList) mutable
		{
			FRDGBuilder GraphBuilder(RHICmdList);
			FRHIGPUBufferReadback Readback(TEXT("GroomGPUTest.Buffer"));
			EnqueueReadback(GraphBuilder, &Readback, GraphBuilder.RegisterExternalBuffer(Buffer), NumBytes);
			GraphBuilder.Execute();
			RHICmdList.SubmitAndBlockUntilGPUIdle();
			ReadBack(Readback, NumBytes, Out);
			Buffer.SafeRelease();
		});
		FlushRenderingCommands();
		return true;
	}

	bool RunMeshesRBFPass(UGroomAsset* Groom, UGroomBindingAsset* Binding, int32 MeshLODIndex, TArray<uint8>& OutPrevious, TArray<uint8>& OutCurrent)
	{
		if (!Groom->GetHairGroupsResources().IsValidIndex(GroupIndex))
		{
			return false;
		}
		const TArray<FHairGroupResources::FMeshes::FLOD>& LODs = Groom->GetHairGroupsResources()[GroupIndex].Meshes.LODs;
		FHairMeshesRestResource* RestResource = LODs.IsValidIndex(HairLODIndex) ? LODs[HairLODIndex].RestResource : nullptr;
		return RestResource && RunRBFPass<FHairMeshesDeformedResource>(RestResource, Groom->GetHairGroupsPlatformData()[GroupIndex].Meshes.LODs[HairLODIndex].BulkData, GetSimRootResource(Binding), MeshLODIndex, &AddHairMeshesRBFInterpolationPass, OutPrevious, OutCurrent);
	}

	bool RunCardsRBFPass(UGroomAsset* Groom, UGroomBindingAsset* Binding, int32 MeshLODIndex, TArray<uint8>& OutPrevious, TArray<uint8>& OutCurrent)
	{
		if (!Groom->GetHairGroupsResources().IsValidIndex(GroupIndex))
		{
			return false;
		}
		const TArray<FHairGroupResources::FCards::FLOD>& LODs = Groom->GetHairGroupsResources()[GroupIndex].Cards.LODs;
		FHairCardsRestResource* RestResource = LODs.IsValidIndex(HairLODIndex) ? LODs[HairLODIndex].RestResource : nullptr;
		return RestResource && RunRBFPass<FHairCardsDeformedResource>(RestResource, Groom->GetHairGroupsPlatformData()[GroupIndex].Cards.LODs[HairLODIndex].BulkData, GetSimRootResource(Binding), MeshLODIndex, &AddHairCardsRBFInterpolationPass, OutPrevious, OutCurrent);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
