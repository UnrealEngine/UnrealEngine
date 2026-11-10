// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/GroomGPUTestHooks.h"

#include "GlobalShader.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomResources.h"
#include "HairStrandsMeshProjection.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"

namespace UE::Groom::Test
{
	static constexpr int32 GroupIndex = 0;
	static constexpr int32 HairLODIndex = 0;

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
		if (!RestResource || !RestRootResource || !RestRootResource->LODs.IsValidIndex(MeshLODIndex))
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

			AddPass(GraphBuilder, GetGlobalShaderMap(GMaxRHIShaderPlatform), MeshLODIndex, RestResource, DeformedResource, RestRootResource, DeformedRootResource);

			const FRDGExternalBuffer& Previous = DeformedResource->GetBuffer(TDeformedResource::Previous);
			const FRDGExternalBuffer& Current = DeformedResource->GetBuffer(TDeformedResource::Current);
			const uint32 NumBytes = GetBufferTotalNumBytes(Current);
			FRDGBufferRef PreviousBuffer = GraphBuilder.RegisterExternalBuffer(Previous.Buffer);
			FRDGBufferRef CurrentBuffer = GraphBuilder.RegisterExternalBuffer(Current.Buffer);
			// The pass leaves both in external SRV access
			GraphBuilder.UseInternalAccessMode({ PreviousBuffer, CurrentBuffer });

			FRHIGPUBufferReadback PreviousReadback(TEXT("GroomGPUTest.Previous"));
			FRHIGPUBufferReadback CurrentReadback(TEXT("GroomGPUTest.Current"));
			AddEnqueueCopyPass(GraphBuilder, &PreviousReadback, PreviousBuffer, NumBytes);
			AddEnqueueCopyPass(GraphBuilder, &CurrentReadback, CurrentBuffer, NumBytes);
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
