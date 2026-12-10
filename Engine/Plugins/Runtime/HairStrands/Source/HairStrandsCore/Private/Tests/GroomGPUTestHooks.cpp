// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/GroomGPUTestHooks.h"
#include "Tests/GroomGoldenTestHooks.h"

#include "GlobalShader.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomInstance.h"
#include "GroomInstanceDeformationState.h"
#include "GroomResources.h"
#include "HairCardsDatas.h"
#include "HairStrandsInterpolation.h"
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

	bool RunStrandsInterpolation(UGroomAsset* Groom, FStrandsInterpolationRun& InOut)
	{
		if (!Groom->GetHairGroupsResources().IsValidIndex(GroupIndex))
		{
			return false;
		}
		FHairGroupPlatformData& GroupData = Groom->GetHairGroupsPlatformData()[GroupIndex];
		FHairStrandsRestResource* StrandsRestResource = Groom->GetHairGroupsResources()[GroupIndex].Strands.RestResource;
		// Compressed positions are transcoded only on the streaming path, which this hook does not take
		if (!StrandsRestResource || !GroupData.Guides.HasValidData() || !GroupData.Strands.InterpolationBulkData.Header.PointCount
			|| GroupData.Strands.BulkData.HasFlags(FHairStrandsBulkData::DataFlags_HasTranscodedPosition)
			|| InOut.DeformedGuides.Num() != int32(GroupData.Guides.BulkData.GetNumPoints()))
		{
			return false;
		}

		// Rest attributes (coord U, radius, type) kept, positions replaced
		FGroomGoldenBulkWords Words;
		FString Error;
		if (!LoadAssetBulkWords(Groom, GroupIndex, Words, Error) || Words.GuidePositions.Num() * sizeof(uint32) != InOut.DeformedGuides.Num() * sizeof(FPackedHairVertex))
		{
			return false;
		}
		TArray<FPackedHairVertex> DeformedGuides;
		DeformedGuides.SetNumUninitialized(InOut.DeformedGuides.Num());
		FMemory::Memcpy(DeformedGuides.GetData(), Words.GuidePositions.GetData(), DeformedGuides.Num() * sizeof(FPackedHairVertex));
		for (int32 PointIndex = 0; PointIndex < DeformedGuides.Num(); ++PointIndex)
		{
			const FVector3f Local = InOut.DeformedGuides[PointIndex] - InOut.DeformedGuidesOffset;
			DeformedGuides[PointIndex].X = Local.X;
			DeformedGuides[PointIndex].Y = Local.Y;
			DeformedGuides[PointIndex].Z = Local.Z;
		}

		// Guides and interpolation resources are allocated by components on demand: owned here to leave the asset untouched
		const FHairResourceName ResourceName(TEXT("GroomGPUTest"));
		TRefCountPtr<FHairGroupInstance> Instance = new FHairGroupInstance();
		Instance->BindingType = EHairBindingType::NoneBinding;
		Instance->GeometryType = EHairGeometryType::Strands;
		Instance->Strands.HairInterpolationType = EHairInterpolationType::NoneSkinning;
		Instance->Strands.RestResource = StrandsRestResource;
		Instance->Strands.DeformedResource = new FHairStrandsDeformedResource(GroupData.Strands.BulkData, EHairStrandsResourcesType::Strands, ResourceName, NAME_None);
		Instance->Strands.InterpolationResource = new FHairStrandsInterpolationResource(GroupData.Strands.InterpolationBulkData, ResourceName, NAME_None);
		Instance->Guides.RestResource = new FHairStrandsRestResource(GroupData.Guides.BulkData, EHairStrandsResourcesType::Guides, ResourceName, NAME_None);
		Instance->Guides.DeformedResource = new FHairStrandsDeformedResource(GroupData.Guides.BulkData, EHairStrandsResourcesType::Guides, ResourceName, NAME_None);
		// Guides moved by a deformer: no mesh, no simulation solver
		Instance->Guides.bIsDeformationEnable = true;
		Instance->HairGroupPublicData = new FHairGroupPublicData(GroupIndex, NAME_None);
		Instance->HairGroupPublicData->LODIndex = HairLODIndex;
		Instance->HairGroupPublicData->bIsDeformationEnable = true;

		ENQUEUE_RENDER_COMMAND(GroomStrandsInterpolationTest)([&InOut, &DeformedGuides, Instance = MoveTemp(Instance)](FRHICommandListImmediate& RHICmdList) mutable
		{
			FHairGroupInstance& I = *Instance;
			FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
			// Own graph: allocation uploads the default offsets, and a buffer takes one upload per graph.
			// Sync as GroomManager in editor (GetHairResourceLoadingType): built data is in memory.
			{
				FRDGBuilder AllocationGraph(RHICmdList);
				I.Strands.RestResource->Allocate(AllocationGraph, EHairResourceLoadingType::Sync);
				I.Strands.InterpolationResource->Allocate(AllocationGraph, EHairResourceLoadingType::Sync);
				I.Guides.RestResource->Allocate(AllocationGraph, EHairResourceLoadingType::Sync);
				I.Strands.DeformedResource->Allocate(AllocationGraph, EHairResourceLoadingType::Sync);
				I.Guides.DeformedResource->Allocate(AllocationGraph, EHairResourceLoadingType::Sync);
				AllocationGraph.Execute();
			}
			FRDGBuilder GraphBuilder(RHICmdList);

			FHairInstanceDeformationState State;
			InitHairInstanceDeformationState(State, I);
			const FHairMeshLODData NoMesh;
			AddGuideMeshTrianglesPass(GraphBuilder, ShaderMap, I, State, NoMesh);
			AddGuideInitRBFSamplesPass(GraphBuilder, ShaderMap, I, State, NoMesh);
			AddGuideUpdateRBFSamplesPass(GraphBuilder, ShaderMap, I, State, NoMesh);
			AddGuideGPUPositionOffsetPass(GraphBuilder, ShaderMap, I, State);
			AddGuideCPUPositionOffsetPass(GraphBuilder, ShaderMap, I, State);

			// Stands in for the simulation, which writes the guides between guide interpolation and guide deformation
			auto Upload = [&GraphBuilder](const FRDGExternalBuffer& Buffer, const void* Data, uint32 NumBytes)
			{
				FRDGBufferRef Out = Register(GraphBuilder, Buffer, ERDGImportedBufferFlags::None).Buffer;
				GraphBuilder.QueueBufferUpload(Out, Data, NumBytes);
				return Out;
			};
			// Deformed offsets differ from the rest ones (as a mesh moves them), so a shader reading the wrong offset fails
			const FVector4f GuidesOffset(InOut.DeformedGuidesOffset, 0.0f);
			const FVector4f StrandsOffsetValue(InOut.StrandsPositionOffset, 0.0f);
			Upload(I.Guides.DeformedResource->GetBuffer(FHairStrandsDeformedResource::Current), DeformedGuides.GetData(), DeformedGuides.Num() * DeformedGuides.GetTypeSize());
			Upload(I.Guides.DeformedResource->GetPositionOffsetBuffer(FHairStrandsDeformedResource::Current), &GuidesOffset, sizeof(GuidesOffset));
			FRDGBufferRef StrandsOffset = Upload(I.Strands.DeformedResource->GetPositionOffsetBuffer(FHairStrandsDeformedResource::Current), &StrandsOffsetValue, sizeof(StrandsOffsetValue));
			AddGuideRBFDeformationPass(GraphBuilder, ShaderMap, I, State);

			TArray<FRDGBufferSRVRef> Transitions;
			AddStrandsMeshTrianglesPass(GraphBuilder, ShaderMap, I, State, NoMesh, Transitions);
			AddStrandsGPUPositionOffsetPass(GraphBuilder, ShaderMap, I, State, Transitions);
			AddStrandsCPUPositionOffsetPass(GraphBuilder, ShaderMap, I, State, Transitions);
			AddTransitionPass(GraphBuilder, ShaderMap, GMaxRHIShaderPlatform, Transitions);

			// Unwritten points read back as NaN
			FRDGImportedBuffer Strands = Register(GraphBuilder, I.Strands.DeformedResource->GetBuffer(FHairStrandsDeformedResource::Current), ERDGImportedBufferFlags::CreateViews);
			AddClearUAVPass(GraphBuilder, Strands.UAV, ~0u);
			const uint32 PointCount = I.Strands.GetData().GetNumPoints();
			AddStrandsInterpolationPass(
				GraphBuilder,
				ShaderMap,
				GMaxRHIShaderPlatform,
				nullptr,
				I,
				State,
				GetStrandsInterpolationGuides(I, State, true /*bNeedDeformation*/),
				PointCount,
				I.Strands.GetData().GetNumCurves(),
				FRDGHairStrandsCullingData(),
				GraphBuilder.CreateSRV(StrandsOffset, PF_A32B32G32R32F),
				nullptr,
				Strands.UAV);

			const uint32 StrandsBytes = PointCount * sizeof(FPackedHairVertex);
			FRHIGPUBufferReadback StrandsReadback(TEXT("GroomGPUTest.Strands"));
			EnqueueReadback(GraphBuilder, &StrandsReadback, Strands.Buffer, StrandsBytes);
			GraphBuilder.Execute();

			RHICmdList.SubmitAndBlockUntilGPUIdle();
			TArray<uint8> Bytes;
			ReadBack(StrandsReadback, StrandsBytes, Bytes);
			const FPackedHairVertex* Packed = reinterpret_cast<const FPackedHairVertex*>(Bytes.GetData());
			InOut.Strands.SetNumUninitialized(PointCount);
			for (uint32 PointIndex = 0; PointIndex < PointCount; ++PointIndex)
			{
				InOut.Strands[PointIndex] = FVector3f(Packed[PointIndex].X.GetFloat(), Packed[PointIndex].Y.GetFloat(), Packed[PointIndex].Z.GetFloat()) + InOut.StrandsPositionOffset;
			}

			// The instance releases the deformed resources only while it still has rest resources; the rest resources owned here go after
			FHairStrandsRestResource* GuidesRestResource = I.Guides.RestResource;
			FHairStrandsInterpolationResource* InterpolationResource = I.Strands.InterpolationResource;
			Instance.SafeRelease();
			GuidesRestResource->ReleaseResource();
			InterpolationResource->ReleaseResource();
			delete GuidesRestResource;
			delete InterpolationResource;
		});
		FlushRenderingCommands();
		return InOut.Strands.Num() > 0;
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

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
