// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "CanvasTypes.h"
#include "Components/ActorTestSpawner.h"
#include "CQTest.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineModule.h"
#include "GameFramework/Actor.h"
#include "GroomAsset.h"
#include "GroomAssetCards.h"
#include "GroomAssetMeshes.h"
#include "GroomBindingAsset.h"
#include "GroomComponent.h"
#include "GroomResources.h"
#include "GroomTestUtils.h"
#include "HAL/IConsoleManager.h"
#include "HairStrandsInterface.h"
#include "HairStrandsTestHooks.h"
#include "LegacyScreenPercentageDriver.h"
#include "Misc/ScopedCVar.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RHIShaderPlatform.h"
#include "SceneView.h"
#include "ShaderCompiler.h"
#include "Tests/GroomGPUTestHooks.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Groom::Test
{
	/** Needs a GPU RHI: run without -nullrhi. */
	TEST_CLASS_WITH_FLAGS(GPU, "Editor.Groom", GroomTestFlags)
	{
		TStrongObjectPtr<UGroomAsset> Groom;
		TStrongObjectPtr<USkeletalMesh> Mesh;
		TStrongObjectPtr<UStaticMesh> HairMesh;

		BEFORE_EACH()
		{
			if (GUsingNullRHI)
			{
				return;
			}

			Groom.Reset(CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt())));
			Mesh.Reset(CreateSkeletalMesh(1));
			HairMesh.Reset(CreateStaticMesh());
			ASSERT_THAT(IsNotNull(Groom.Get()));
			ASSERT_THAT(IsNotNull(Mesh.Get()));
			ASSERT_THAT(IsNotNull(HairMesh.Get()));
		}

		// Skip rather than fail, so -nullrhi Stress runs stay green
		bool SkipWithoutGPU(EHairStrandsShaderType Type)
		{
			if (GUsingNullRHI)
			{
				TestRunner->AddWarning(TEXT("Skipped: needs a GPU RHI"));
				return true;
			}
			// Disabled geometry types never create their GPU resources
			if (!IsHairStrandsEnabled(Type, GMaxRHIShaderPlatform))
			{
				TestRunner->AddWarning(TEXT("Skipped: geometry type disabled by r.HairStrands.Meshes/Cards"));
				return true;
			}
			return false;
		}

		static bool IsFilledWith(const TArray<uint8>& Bytes, float Value)
		{
			const TConstArrayView<float> Floats(reinterpret_cast<const float*>(Bytes.GetData()), Bytes.Num() / sizeof(float));
			return Floats.Num() > 0 && Algo::AllOf(Floats, [Value](float X) { return X == Value; });
		}

		/** Without the SampleCount guard in InternalAddHairRBFInterpolationPass, a binding with no RBF samples binds an unallocated sample buffer (fatal). */
		UGroomBindingAsset* BuildZeroSampleBinding()
		{
			UGroomBindingAsset* BindingAsset = CreateBinding(Groom.Get(), Mesh.Get());
			BindingAsset->SetNumInterpolationPoints(0);
			if (BuildBinding(BindingAsset) != EBuildOutcome::Succeeded || BindingAsset->GetHairGroupResources()[0].SimRootResources->HasAnyRBFSamples())
			{
				return nullptr;
			}
			return BindingAsset;
		}

		TEST_METHOD(MeshesRBFHoldsPoseWithoutSamples)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Meshes))
			{
				return;
			}
			Groom->GetHairGroupsLOD()[0].LODs[0].GeometryType = EGroomGeometryType::Meshes;
			FHairGroupsMeshesSourceDescription& Desc = Groom->GetHairGroupsMeshes().AddDefaulted_GetRef();
			Desc.GroupIndex = 0;
			Desc.LODIndex = 0;
			Desc.ImportedMesh = HairMesh.Get();
			Groom->BuildMeshesData();

			UGroomBindingAsset* BindingAsset = BuildZeroSampleBinding();
			ASSERT_THAT(IsNotNull(BindingAsset, TEXT("Binding without RBF samples")));

			TArray<uint8> Previous;
			TArray<uint8> Current;
			ASSERT_THAT(IsTrue(RunMeshesRBFPass(Groom.Get(), BindingAsset, 0, Previous, Current), TEXT("Meshes LOD built")));
			ASSERT_THAT(IsTrue(IsFilledWith(Current, RBFTestSeedValue), TEXT("Pose held")));
			ASSERT_THAT(IsTrue(Previous == Current, TEXT("Previous pose updated")));
		}

		TEST_METHOD(CardsRBFHoldsPoseWithoutSamples)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Cards))
			{
				return;
			}
			Groom->GetHairGroupsLOD()[0].LODs[0].GeometryType = EGroomGeometryType::Cards;
			FHairGroupsCardsSourceDescription& Desc = Groom->GetHairGroupsCards().AddDefaulted_GetRef();
			Desc.GroupIndex = 0;
			Desc.LODIndex = 0;
			Desc.ImportedMesh = HairMesh.Get();
			Groom->BuildCardsData();

			UGroomBindingAsset* BindingAsset = BuildZeroSampleBinding();
			ASSERT_THAT(IsNotNull(BindingAsset, TEXT("Binding without RBF samples")));

			TArray<uint8> Previous;
			TArray<uint8> Current;
			ASSERT_THAT(IsTrue(RunCardsRBFPass(Groom.Get(), BindingAsset, 0, Previous, Current), TEXT("Cards LOD built")));
			ASSERT_THAT(IsTrue(IsFilledWith(Current, RBFTestSeedValue), TEXT("Pose held")));
			ASSERT_THAT(IsTrue(Previous == Current, TEXT("Previous pose updated")));
		}

		static void RenderTopDown(UWorld& World, UTextureRenderTarget2D& Target)
		{
			World.SendAllEndOfFrameUpdates();

			FTextureRenderTargetResource* Resource = Target.GameThread_GetRenderTargetResource();
			FEngineShowFlags ShowFlags(ESFIM_Game);
			ShowFlags.SetHair(true);
			FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(Resource, World.Scene, ShowFlags).SetTime(World.GetTime()).SetRealtimeUpdate(true));
			ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(ViewFamily, 1.0f));

			const FIntPoint Size(Target.SizeX, Target.SizeY);
			const FVector ViewOrigin(0.0, 0.0, 50.0);
			FSceneViewInitOptions ViewInitOptions;
			ViewInitOptions.SetViewRectangle(FIntRect(FIntPoint::ZeroValue, Size));
			ViewInitOptions.ViewFamily = &ViewFamily;
			ViewInitOptions.ViewOrigin = ViewOrigin;
			ViewInitOptions.ViewRotationMatrix = FInverseRotationMatrix(FRotator(-90.0f, 0.0f, 0.0f)) * FMatrix(
				FPlane(0, 0, 1, 0),
				FPlane(1, 0, 0, 0),
				FPlane(0, 1, 0, 0),
				FPlane(0, 0, 0, 1));
			ViewInitOptions.ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(45.0f), float(Size.X), float(Size.Y), 1.0f);
			ViewInitOptions.FOV = 90.0f;

			FSceneView* View = new FSceneView(ViewInitOptions);
			ViewFamily.Views.Add(View);
			View->StartFinalPostprocessSettings(ViewOrigin);
			View->EndFinalPostprocessSettings(ViewInitOptions);

			FCanvas Canvas(Resource, nullptr, &World, World.GetShaderPlatform(), FCanvas::CDM_DeferDrawing, 1.0f);
			GetRendererModule().BeginRenderingViewFamily(&Canvas, &ViewFamily);
		}

		// FPackedVirtualVoxelNodeDesc (HairStrandsVoxelPageCommonStruct.ush): float3 Min, uint PackedPageIndexResolution, float3 Max, uint
		static constexpr uint32 NodeDescSize = 32;

		static void TickAndRender(UWorld& World, UTextureRenderTarget2D& Target)
		{
			World.Tick(LEVELTICK_All, 1.0f / 30.0f);
			RenderTopDown(World, Target);
		}

		/**
		 * Voxelizes a groom stretched to Size cm (0 keeps the asset size on that axis) and checks it reached page allocation.
		 * Optionally reads back its voxel node desc and page indirect args (global, then the macro group).
		 */
		void RenderStretchedGroom(const FVector& Size, int32 GPUDriven, TArray<uint8>* OutNodeDesc, TArray<FRHIDispatchIndirectParameters>* OutIndirectArgs = nullptr)
		{
			FActorTestSpawner Spawner;
			UWorld& World = Spawner.GetWorld();
			World.BeginPlay();

			TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>());
			Target->InitCustomFormat(64, 64, PF_FloatRGBA, false);
			Target->UpdateResourceImmediate(true);

			AActor& Actor = Spawner.SpawnActor<AActor>();
			UGroomComponent* GroomComponent = NewObject<UGroomComponent>(&Actor);
			Actor.SetRootComponent(GroomComponent);
			GroomComponent->SetGroomAsset(Groom.Get());
			GroomComponent->RegisterComponent();
			const FVector UnitSize = 2.0 * GroomComponent->Bounds.BoxExtent;
			GroomComponent->SetWorldScale3D(FVector(Size.X > 0.0 ? Size.X / UnitSize.X : 1.0, Size.Y > 0.0 ? Size.Y / UnitSize.Y : 1.0, Size.Z > 0.0 ? Size.Z / UnitSize.Z : 1.0));
			// The top-down view culls far off-center hair
			GroomComponent->SetWorldLocation(GroomComponent->GetComponentLocation() - GroomComponent->Bounds.Origin);
			// Bounds carry a fixed padding that does not scale
			const FVector StretchedSize = 2.0 * GroomComponent->Bounds.BoxExtent;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				ASSERT_THAT(IsTrue(Size[Axis] <= 0.0 || FMath::IsNearlyEqual(StretchedSize[Axis], Size[Axis], Size[Axis] * 1.0e-2), TEXT("Groom stretched to ") + StretchedSize.ToString()));
			}

			// These CVars are read on the render thread without ECVF_RenderThreadSafe
			FlushRenderingCommands();
			const FScopedCVar<int32> VoxelizationCVar(TEXT("r.HairStrands.Voxelization"), 1, CVarTag);
			const FScopedCVar<int32> GPUDrivenCVar(TEXT("r.HairStrands.Voxelization.GPUDriven"), GPUDriven, CVarTag);
			const FScopedCVar<float> AABBScaleCVar(TEXT("r.HairStrands.Voxelization.AABBScale"), 1.0f, CVarTag);
			// Adaptive allocation picks the voxel size per macro group, so the page count would not follow WidthX
			const FScopedCVar<int32> AdaptiveCVar(TEXT("r.HairStrands.Voxelization.Virtual.Adaptive"), 0, CVarTag);
			const FScopedCVar<float> VoxelWorldSizeCVar(TEXT("r.HairStrands.Voxelization.Virtual.VoxelWorldSize"), VoxelWorldSize, CVarTag);
			const FScopedCVar<int32> PageResolutionCVar(TEXT("r.HairStrands.Voxelization.Virtual.VoxelPageResolution"), PageResolution, CVarTag);
			const IConsoleVariable* VoxelWorldSizeVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.HairStrands.Voxelization.Virtual.VoxelWorldSize"));
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Voxelization"), 1) && HasCVarValue(TEXT("r.HairStrands.Voxelization.GPUDriven"), GPUDriven)
				&& HasCVarValue(TEXT("r.HairStrands.Voxelization.Virtual.Adaptive"), 0) && HasCVarValue(TEXT("r.HairStrands.Voxelization.Virtual.VoxelPageResolution"), PageResolution)
				&& VoxelWorldSizeVar && VoxelWorldSizeVar->GetFloat() == VoxelWorldSize, TEXT("Voxelization overrides applied")));

			// The first frame requests the groom material shaders; hair is not drawn (nor voxelized) until they are compiled
			TickAndRender(World, *Target);
			FlushRenderingCommands();
			GShaderCompilingManager->FinishAllCompilation();
			TickAndRender(World, *Target);
			TickAndRender(World, *Target);

			using UE::HairStrands::Test::GVoxelAllocationCapture;
			ENQUEUE_RENDER_COMMAND(GroomVoxelAllocationRequest)([](FRHICommandListImmediate&) { GVoxelAllocationCapture.bRequested = true; });
			TickAndRender(World, *Target);
			UE::HairStrands::Test::FVoxelAllocationCapture Capture;
			// Reset even if unconsumed, so a later voxelization does not capture
			ENQUEUE_RENDER_COMMAND(GroomVoxelAllocationTake)([&Capture](FRHICommandListImmediate&)
			{
				Capture = MoveTemp(GVoxelAllocationCapture);
				GVoxelAllocationCapture = {};
			});
			FlushRenderingCommands();
			ASSERT_THAT(IsTrue(Capture.MacroGroupCount == 1, TEXT("One macro group voxelized")));
			if (OutNodeDesc)
			{
				ASSERT_THAT(IsTrue(ReadBackBuffer(MoveTemp(Capture.NodeDescBuffer), NodeDescSize, *OutNodeDesc), TEXT("Node desc read back")));
			}
			if (OutIndirectArgs)
			{
				TArray<uint8> Bytes;
				const uint32 NumBytes = 2 * sizeof(FRHIDispatchIndirectParameters);
				ASSERT_THAT(IsTrue(ReadBackBuffer(MoveTemp(Capture.IndirectArgsBuffer), NumBytes, Bytes), TEXT("Indirect args read back")));
				OutIndirectArgs->SetNumUninitialized(2);
				FMemory::Memcpy(OutIndirectArgs->GetData(), Bytes.GetData(), NumBytes);
			}
		}

		/** The bounds are snapped to Resolution * PageWorldSize, so a wrapped resolution gives a different page size per axis. */
		void CheckNodeDescCapped(const TArray<uint8>& NodeDesc)
		{
			ASSERT_THAT(IsTrue(NodeDesc.Num() == NodeDescSize, TEXT("Node desc captured")));
			const float* Floats = reinterpret_cast<const float*>(NodeDesc.GetData());
			const uint32 PackedResolution = reinterpret_cast<const uint32*>(NodeDesc.GetData())[3];
			const FVector3f Resolution(PackedResolution & 0xFF, (PackedResolution >> 8) & 0xFF, (PackedResolution >> 16) & 0xFF);
			const FVector3f PageSize = (FVector3f(Floats[4], Floats[5], Floats[6]) - FVector3f(Floats[0], Floats[1], Floats[2])) / Resolution;
			const FString Description = FString::Printf(TEXT("resolution %s, page size %s"), *Resolution.ToString(), *PageSize.ToString());
			ASSERT_THAT(IsTrue(Resolution.GetMin() >= 1.0f, TEXT("Node valid: ") + Description));
			ASSERT_THAT(IsTrue(Resolution.X == 255.0f, TEXT("X resolution capped: ") + Description));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(PageSize.X, PageSize.Y, PageSize.Y * 1.0e-3f) && FMath::IsNearlyEqual(PageSize.X, PageSize.Z, PageSize.Z * 1.0e-3f), TEXT("Resolution matches bounds: ") + Description));
		}

		// Defaults, pinned so the page counts below hold
		static constexpr float VoxelWorldSize = 0.3f;
		static constexpr int32 PageResolution = 32;
		static constexpr double PageWorldSize = double(VoxelWorldSize) * PageResolution;
		// Past the MarkValidPageIndex dispatch limit (65535 groups * 8 pages = 50 km, UE-412820)
		static constexpr double HugeWidth = 6.0e6;
		// Past the 8 bits per axis of PackVoxelNode, within the +-21 km of the GPU int AABBs
		static constexpr double WideWidth = 600.0 * PageWorldSize;
		// Capped to 255^3 = 16.6M pages, all valid with CPU-driven bounds: 16.6M / 16 pages per group in Z is past the 65535 dispatch limit
		static constexpr double CubeWidth = 260.0 * PageWorldSize;
		// Physical page pool per axis (default)
		static constexpr int32 PageCountPerDim = 14;

		void RenderWideGroom(int32 GPUDriven)
		{
			TArray<uint8> NodeDesc;
			RenderStretchedGroom(FVector(WideWidth, 0.0, 0.0), GPUDriven, &NodeDesc);
			CheckNodeDescCapped(NodeDesc);
		}

		TEST_METHOD(VoxelizationHugeBoundsCPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			TArray<uint8> NodeDesc;
			RenderStretchedGroom(FVector(HugeWidth, 0.0, 0.0), 0, &NodeDesc);
			CheckNodeDescCapped(NodeDesc);
		}

		/** No node desc check: the GPU macro group AABB is stored as int(cm * 1000), which overflows past ~21 km. */
		TEST_METHOD(VoxelizationHugeBoundsGPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			RenderStretchedGroom(FVector(HugeWidth, 0.0, 0.0), 1, nullptr);
		}

		/** Page indirect args stay within the dispatch limit, and the global ones (indexed by physical page) within the page pool. */
		TEST_METHOD(VoxelizationHugeCubeCPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			// Opaque injection consumes the group args: 65535 * 512 groups of 1024 threads per frame. The args are checked, not dispatched.
			FlushRenderingCommands();
			const FScopedCVar<int32> InjectOpaqueCVar(TEXT("r.HairStrands.Voxelization.InjectOpaqueDepth"), 0, CVarTag);
			const FScopedCVar<int32> PageCountPerDimCVar(TEXT("r.HairStrands.Voxelization.Virtual.VoxelPageCountPerDim"), PageCountPerDim, CVarTag);
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Voxelization.InjectOpaqueDepth"), 0) && HasCVarValue(TEXT("r.HairStrands.Voxelization.Virtual.VoxelPageCountPerDim"), PageCountPerDim), TEXT("Overrides applied")));
			TArray<FRHIDispatchIndirectParameters> Args;
			RenderStretchedGroom(FVector(CubeWidth), 0, nullptr, &Args);
			ASSERT_THAT(IsTrue(Args.Num() == 2, TEXT("Indirect args captured")));
			// FVirtualVoxelInjectOpaqueCS::GetGroupSize().Z
			const uint32 PagesPerGroupZ = 16;
			const uint32 ExpectedGlobalZ = FMath::DivideAndRoundUp(uint32(PageCountPerDim * PageCountPerDim * PageCountPerDim), PagesPerGroupZ);
			const uint32 ExpectedGroupZ = FMath::Min(FMath::DivideAndRoundUp(255u * 255u * 255u, PagesPerGroupZ), uint32(GRHIMaxDispatchThreadGroupsPerDimension.Z));
			const FString Description = FString::Printf(TEXT("global Z %u (expected %u), group Z %u (expected %u)"), Args[0].ThreadGroupCountZ, ExpectedGlobalZ, Args[1].ThreadGroupCountZ, ExpectedGroupZ);
			ASSERT_THAT(IsTrue(Args[0].ThreadGroupCountZ == ExpectedGlobalZ, TEXT("Global args capped to the page pool: ") + Description));
			ASSERT_THAT(IsTrue(Args[1].ThreadGroupCountZ == ExpectedGroupZ, TEXT("Group args clamped to the dispatch limit: ") + Description));
		}

		TEST_METHOD(VoxelizationWideBoundsCPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			RenderWideGroom(0);
		}

		TEST_METHOD(VoxelizationWideBoundsGPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			RenderWideGroom(1);
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
