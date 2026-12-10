// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "CanvasTypes.h"
#include "Components/ActorTestSpawner.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "CQTest.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureCube.h"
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
#include "SceneViewStateReference.h"
#include "ShaderCompiler.h"
#include "StereoRendering.h"
#include "StereoRenderUtils.h"
#include "Tests/GroomGPUTestHooks.h"
#include "TextureCompiler.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"
#include "ShowFlags/PostProcessShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"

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

		struct FTestView
		{
			FIntRect Rect;
			FVector Origin;
			FRotator Rotation;
			EStereoscopicPass StereoPass = EStereoscopicPass::eSSP_FULL;
			/** Lumen needs one, persistent across frames (radiance cache). */
			FSceneViewStateInterface* ViewState = nullptr;
		};

		static void RenderViews(UWorld& World, UTextureRenderTarget2D& Target, const FEngineShowFlags& ShowFlags, TConstArrayView<FTestView> Views)
		{
			World.SendAllEndOfFrameUpdates();

			FTextureRenderTargetResource* Resource = Target.GameThread_GetRenderTargetResource();
			FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(Resource, World.Scene, ShowFlags).SetTime(World.GetTime()).SetRealtimeUpdate(true));
			ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(ViewFamily, 1.0f));

			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				const FTestView& TestView = Views[ViewIndex];
				FSceneViewInitOptions ViewInitOptions;
				ViewInitOptions.SetViewRectangle(TestView.Rect);
				ViewInitOptions.ViewFamily = &ViewFamily;
				ViewInitOptions.ViewOrigin = TestView.Origin;
				ViewInitOptions.ViewLocation = TestView.Origin;
				ViewInitOptions.ViewRotation = TestView.Rotation;
				ViewInitOptions.ViewRotationMatrix = FInverseRotationMatrix(TestView.Rotation) * FMatrix(
					FPlane(0, 0, 1, 0),
					FPlane(1, 0, 0, 0),
					FPlane(0, 1, 0, 0),
					FPlane(0, 0, 0, 1));
				ViewInitOptions.ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(45.0f), float(TestView.Rect.Width()), float(TestView.Rect.Height()), 1.0f);
				ViewInitOptions.FOV = 90.0f;
				ViewInitOptions.StereoPass = TestView.StereoPass;
				ViewInitOptions.StereoViewIndex = TestView.StereoPass == EStereoscopicPass::eSSP_FULL ? INDEX_NONE : ViewIndex;
				ViewInitOptions.SceneViewStateInterface = TestView.ViewState;

				// FSceneView finds its primary view among the views already in the family: add each before constructing the next
				FSceneView* View = new FSceneView(ViewInitOptions);
				ViewFamily.Views.Add(View);
				View->StartFinalPostprocessSettings(TestView.Origin);
				View->EndFinalPostprocessSettings(ViewInitOptions);
			}

			FCanvas Canvas(Resource, nullptr, &World, World.GetShaderPlatform(), FCanvas::CDM_DeferDrawing, 1.0f);
			GetRendererModule().BeginRenderingViewFamily(&Canvas, &ViewFamily);
		}

		static void RenderTopDown(UWorld& World, UTextureRenderTarget2D& Target, double ViewHeight = 50.0)
		{
			FEngineShowFlags ShowFlags(ESFIM_Game);
			ShowFlags.AsMutable<FPrimitiveShowFlags>().SetHair(true);
			const FTestView View{ FIntRect(0, 0, Target.SizeX, Target.SizeY), FVector(0.0, 0.0, ViewHeight), FRotator(-90.0f, 0.0f, 0.0f) };
			RenderViews(World, Target, ShowFlags, MakeArrayView(&View, 1));
		}

		// FPackedVirtualVoxelNodeDesc (HairStrandsVoxelPageCommonStruct.ush): float3 Min, uint PackedPageIndexResolution, float3 Max, uint
		static constexpr uint32 NodeDescSize = 32;

		static void TickAndRender(UWorld& World, UTextureRenderTarget2D& Target, double ViewHeight)
		{
			World.Tick(LEVELTICK_All, 1.0f / 30.0f);
			RenderTopDown(World, Target, ViewHeight);
		}

		/** Spawns a groom stretched to Size cm (0 keeps the asset size on that axis), with its bounds centered on Center. */
		UGroomComponent* SpawnGroom(FActorTestSpawner& Spawner, const FVector& Size, const FVector& Center)
		{
			AActor& Actor = Spawner.SpawnActor<AActor>();
			UGroomComponent* GroomComponent = NewObject<UGroomComponent>(&Actor);
			Actor.SetRootComponent(GroomComponent);
			GroomComponent->SetGroomAsset(Groom.Get());
			GroomComponent->RegisterComponent();
			const FVector UnitSize = 2.0 * GroomComponent->Bounds.BoxExtent;
			GroomComponent->SetWorldScale3D(FVector(Size.X > 0.0 ? Size.X / UnitSize.X : 1.0, Size.Y > 0.0 ? Size.Y / UnitSize.Y : 1.0, Size.Z > 0.0 ? Size.Z / UnitSize.Z : 1.0));
			GroomComponent->SetWorldLocation(GroomComponent->GetComponentLocation() - GroomComponent->Bounds.Origin + Center);
			return GroomComponent;
		}

		/**
		 * Voxelizes the grooms of World seen top-down from ViewHeight and checks ExpectedMacroGroupCount reached page allocation.
		 * Optionally reads back the voxel node descs and the page indirect args (global, then one per macro group).
		 */
		void RenderAndCaptureVoxelization(UWorld& World, int32 GPUDriven, double ViewHeight, uint32 ExpectedMacroGroupCount, TArray<uint8>* OutNodeDescs, TArray<FRHIDispatchIndirectParameters>* OutIndirectArgs)
		{
			TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>());
			Target->InitCustomFormat(64, 64, PF_FloatRGBA, false);
			Target->UpdateResourceImmediate(true);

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
			TickAndRender(World, *Target, ViewHeight);
			FlushRenderingCommands();
			GShaderCompilingManager->FinishAllCompilation();
			TickAndRender(World, *Target, ViewHeight);
			TickAndRender(World, *Target, ViewHeight);

			using UE::HairStrands::Test::GVoxelAllocationCapture;
			ENQUEUE_RENDER_COMMAND(GroomVoxelAllocationRequest)([](FRHICommandListImmediate&) { GVoxelAllocationCapture.bRequested = true; });
			TickAndRender(World, *Target, ViewHeight);
			UE::HairStrands::Test::FVoxelAllocationCapture Capture;
			// Reset even if unconsumed, so a later voxelization does not capture
			ENQUEUE_RENDER_COMMAND(GroomVoxelAllocationTake)([&Capture](FRHICommandListImmediate&)
			{
				Capture = MoveTemp(GVoxelAllocationCapture);
				GVoxelAllocationCapture = {};
			});
			FlushRenderingCommands();
			ASSERT_THAT(IsTrue(Capture.MacroGroupCount == ExpectedMacroGroupCount, FString::Printf(TEXT("%u macro groups voxelized, expected %u"), Capture.MacroGroupCount, ExpectedMacroGroupCount)));
			if (OutNodeDescs)
			{
				ASSERT_THAT(IsTrue(ReadBackBuffer(MoveTemp(Capture.NodeDescBuffer), NodeDescSize * ExpectedMacroGroupCount, *OutNodeDescs), TEXT("Node descs read back")));
			}
			if (OutIndirectArgs)
			{
				TArray<uint8> Bytes;
				const uint32 ArgsCount = ExpectedMacroGroupCount + 1;
				const uint32 NumBytes = ArgsCount * sizeof(FRHIDispatchIndirectParameters);
				ASSERT_THAT(IsTrue(ReadBackBuffer(MoveTemp(Capture.IndirectArgsBuffer), NumBytes, Bytes), TEXT("Indirect args read back")));
				OutIndirectArgs->SetNumUninitialized(ArgsCount);
				FMemory::Memcpy(OutIndirectArgs->GetData(), Bytes.GetData(), NumBytes);
			}
		}

		/** Voxelizes one groom stretched to Size cm (0 keeps the asset size on that axis) and centered under the view. */
		void RenderStretchedGroom(const FVector& Size, int32 GPUDriven, TArray<uint8>* OutNodeDesc, TArray<FRHIDispatchIndirectParameters>* OutIndirectArgs = nullptr)
		{
			FActorTestSpawner Spawner;
			UWorld& World = Spawner.GetWorld();
			World.BeginPlay();

			// Centered: the top-down view culls far off-center hair
			const UGroomComponent* GroomComponent = SpawnGroom(Spawner, Size, FVector::ZeroVector);
			// Bounds carry a fixed padding that does not scale
			const FVector StretchedSize = 2.0 * GroomComponent->Bounds.BoxExtent;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				ASSERT_THAT(IsTrue(Size[Axis] <= 0.0 || FMath::IsNearlyEqual(StretchedSize[Axis], Size[Axis], Size[Axis] * 1.0e-2), TEXT("Groom stretched to ") + StretchedSize.ToString()));
			}
			RenderAndCaptureVoxelization(World, GPUDriven, 50.0, 1, OutNodeDesc, OutIndirectArgs);
		}

		/**
		 * Binding built for a one-LOD mesh, attached mesh rendering its LOD 2 (binding validation, which checks LOD counts, is off by default).
		 * Root allocation skips a mesh LOD without root data silently, so LOD selection accepted it and strands interpolation asserted on the missing deformed roots.
		 */
		TEST_METHOD(MeshLODWithoutBindingRootData)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			ASSERT_THAT(IsTrue(IsHairStrandsBindingEnable(), TEXT("Hair binding enabled (r.HairStrands.Binding)")));
			UGroomBindingAsset* BindingAsset = CreateBinding(Groom.Get(), Mesh.Get());
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Succeeded));
			TStrongObjectPtr<USkeletalMesh> MeshWithLODs(CreateSkeletalMesh(3));
			ASSERT_THAT(IsNotNull(MeshWithLODs.Get()));
			FlushRenderingCommands();
			const FScopedCVar<int32> ValidationCVar(TEXT("r.HairStrands.BindingValidation"), 0, CVarTag);
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.BindingValidation"), 0), TEXT("Binding validation off")));

			FActorTestSpawner Spawner;
			UWorld& World = Spawner.GetWorld();
			World.BeginPlay();
			AActor& Actor = Spawner.SpawnActor<AActor>();
			USkeletalMeshComponent* MeshComponent = NewObject<USkeletalMeshComponent>(&Actor);
			Actor.SetRootComponent(MeshComponent);
			MeshComponent->SetSkeletalMesh(MeshWithLODs.Get());
			MeshComponent->RegisterComponent();
			UGroomComponent* GroomComponent = NewObject<UGroomComponent>(&Actor);
			GroomComponent->SetupAttachment(MeshComponent);
			GroomComponent->SetGroomAsset(Groom.Get());
			GroomComponent->SetBindingAsset(BindingAsset);
			GroomComponent->RegisterComponent();

			TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>());
			Target->InitCustomFormat(64, 64, PF_FloatRGBA, false);
			Target->UpdateResourceImmediate(true);
			// Hair is not processed until the groom material shaders are compiled
			TickAndRender(World, *Target, 50.0);
			FlushRenderingCommands();
			GShaderCompilingManager->FinishAllCompilation();
			TickAndRender(World, *Target, 50.0);

			MeshComponent->SetForcedLOD(3);
			// The test world does not tick components
			MeshComponent->UpdateLODStatus();
			MeshComponent->MarkRenderDynamicDataDirty();
			ASSERT_THAT(IsTrue(MeshComponent->GetPredictedLODLevel() == 2, TEXT("Mesh renders LOD 2")));
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				TickAndRender(World, *Target, 50.0);
			}
			FlushRenderingCommands();
		}

		struct FVoxelNode
		{
			FVector3f Min;
			FVector3f Max;
			FVector3f Resolution;
			uint32 PageIndexOffset = 0;
		};

		// Mirrors UnpackVoxelNode (HairStrandsVoxelPageCommon.ush)
		static FVoxelNode DecodeNodeDesc(const TArray<uint8>& NodeDescs, int32 Index)
		{
			const float* Floats = reinterpret_cast<const float*>(NodeDescs.GetData() + Index * NodeDescSize);
			const uint32* Uints = reinterpret_cast<const uint32*>(Floats);
			FVoxelNode Node;
			Node.Min = FVector3f(Floats[0], Floats[1], Floats[2]);
			Node.Max = FVector3f(Floats[4], Floats[5], Floats[6]);
			Node.Resolution = FVector3f(Uints[3] & 0xFF, (Uints[3] >> 8) & 0xFF, (Uints[3] >> 16) & 0xFF);
			Node.PageIndexOffset = Uints[7] & 0x1FFFFF;
			return Node;
		}

		/** The bounds are snapped to Resolution * PageWorldSize, so a wrapped resolution gives a different page size per axis. */
		void CheckNodeConsistent(const FVoxelNode& Node, int32 Index)
		{
			const FVector3f PageSize = (Node.Max - Node.Min) / Node.Resolution;
			const FString Description = FString::Printf(TEXT("node %d: resolution %s, page size %s"), Index, *Node.Resolution.ToString(), *PageSize.ToString());
			ASSERT_THAT(IsTrue(Node.Resolution.GetMin() >= 1.0f, TEXT("Node valid: ") + Description));
			ASSERT_THAT(IsTrue(FMath::IsNearlyEqual(PageSize.X, PageSize.Y, PageSize.Y * 1.0e-3f) && FMath::IsNearlyEqual(PageSize.X, PageSize.Z, PageSize.Z * 1.0e-3f), TEXT("Resolution matches bounds: ") + Description));
		}

		void CheckNodeDescCapped(const TArray<uint8>& NodeDesc)
		{
			ASSERT_THAT(IsTrue(NodeDesc.Num() == NodeDescSize, TEXT("Node desc captured")));
			const FVoxelNode Node = DecodeNodeDesc(NodeDesc, 0);
			CheckNodeConsistent(Node, 0);
			ASSERT_THAT(IsTrue(Node.Resolution.X == 255.0f, TEXT("X resolution capped: ") + Node.Resolution.ToString()));
		}

		/** Every node valid and consistent, and the page index ranges of the macro groups do not overlap. */
		void CheckNodeDescsDisjoint(const TArray<uint8>& NodeDescs, int32 NodeCount)
		{
			ASSERT_THAT(IsTrue(NodeDescs.Num() == NodeCount * int32(NodeDescSize), TEXT("Node descs captured")));
			TArray<FVoxelNode> Nodes;
			for (int32 Index = 0; Index < NodeCount; ++Index)
			{
				Nodes.Add(DecodeNodeDesc(NodeDescs, Index));
				CheckNodeConsistent(Nodes.Last(), Index);
			}
			Nodes.Sort([](const FVoxelNode& A, const FVoxelNode& B) { return A.PageIndexOffset < B.PageIndexOffset; });
			for (int32 Index = 1; Index < NodeCount; ++Index)
			{
				const FVoxelNode& Previous = Nodes[Index - 1];
				const uint32 PreviousEnd = Previous.PageIndexOffset + uint32(Previous.Resolution.X * Previous.Resolution.Y * Previous.Resolution.Z);
				ASSERT_THAT(IsTrue(PreviousEnd <= Nodes[Index].PageIndexOffset, FString::Printf(TEXT("Page index ranges overlap: [%u, %u) and offset %u"), Previous.PageIndexOffset, PreviousEnd, Nodes[Index].PageIndexOffset)));
			}
		}

		/**
		 * Voxelizes CountX * CountY grooms on a grid, centered under a view high enough to see them all. Grooms are spaced so that no two
		 * macro group candidates merge: the renderer merges when bounding spheres grown by half the longest strand intersect (HairStrandsMacroGroup.cpp).
		 */
		void RenderGroomGrid(int32 CountX, int32 CountY, int32 GPUDriven, uint32 ExpectedMacroGroupCount)
		{
			FActorTestSpawner Spawner;
			UWorld& World = Spawner.GetWorld();
			World.BeginPlay();

			float MaxCurveLength = 0.0f;
			for (const FHairGroupInfoWithVisibility& Info : Groom->GetHairGroupsInfo())
			{
				MaxCurveLength = FMath::Max(MaxCurveLength, Info.MaxCurveLength);
			}
			TArray<UGroomComponent*> GroomComponents;
			for (int32 Index = 0; Index < CountX * CountY; ++Index)
			{
				GroomComponents.Add(SpawnGroom(Spawner, FVector::ZeroVector, FVector::ZeroVector));
			}
			const double MergeRadius = GroomComponents[0]->Bounds.SphereRadius + 0.5 * MaxCurveLength;
			const double Spacing = 1.5 * 2.0 * MergeRadius;
			ASSERT_THAT(IsTrue(MaxCurveLength > 0.0f && MergeRadius > 0.0, FString::Printf(TEXT("Merge radius %f"), MergeRadius)));
			for (int32 Y = 0; Y < CountY; ++Y)
			{
				for (int32 X = 0; X < CountX; ++X)
				{
					UGroomComponent* GroomComponent = GroomComponents[Y * CountX + X];
					const FVector Center((X - 0.5 * (CountX - 1)) * Spacing, (Y - 0.5 * (CountY - 1)) * Spacing, 0.0);
					GroomComponent->SetWorldLocation(GroomComponent->GetComponentLocation() - GroomComponent->Bounds.Origin + Center);
				}
			}
			// 45 degree FOV: the grid half diagonal must fit within ViewHeight * tan(22.5 degrees), with margin
			const double ViewHeight = 2.0 * FVector2D(CountX, CountY).Size() * Spacing;
			TArray<uint8> NodeDescs;
			TArray<FRHIDispatchIndirectParameters> Args;
			RenderAndCaptureVoxelization(World, GPUDriven, ViewHeight, ExpectedMacroGroupCount, &NodeDescs, &Args);
			CheckNodeDescsDisjoint(NodeDescs, ExpectedMacroGroupCount);

			// Args[0] is the global page count, then one entry per macro group
			for (uint32 MacroGroupIndex = 0; MacroGroupIndex < ExpectedMacroGroupCount; ++MacroGroupIndex)
			{
				ASSERT_THAT(IsTrue(Args[1 + MacroGroupIndex].ThreadGroupCountZ > 0, FString::Printf(TEXT("Macro group %u allocated no voxel page"), MacroGroupIndex)));
			}

			// Node bounds are in translated world space (world + PreViewTranslation, i.e. minus the view origin). Grooms past the cap must be merged, not dropped.
			const FVector3f ViewOrigin(0.0f, 0.0f, float(ViewHeight));
			for (const UGroomComponent* GroomComponent : GroomComponents)
			{
				const FVector3f Center = FVector3f(GroomComponent->Bounds.Origin) - ViewOrigin;
				bool bCovered = false;
				for (uint32 MacroGroupIndex = 0; MacroGroupIndex < ExpectedMacroGroupCount && !bCovered; ++MacroGroupIndex)
				{
					const FVoxelNode Node = DecodeNodeDesc(NodeDescs, MacroGroupIndex);
					bCovered = FBox3f(Node.Min, Node.Max).IsInsideOrOn(Center);
				}
				ASSERT_THAT(IsTrue(bCovered, TEXT("Groom not covered by any macro group: ") + GroomComponent->Bounds.Origin.ToString()));
			}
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

		TEST_METHOD(VoxelizationMacroGroupsCPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			RenderGroomGrid(2, 2, 0, 4);
		}

		TEST_METHOD(VoxelizationMacroGroupsGPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			RenderGroomGrid(2, 2, 1, 4);
		}

		/** Past MAX_HAIR_MACROGROUP_COUNT, grooms merge into the closest macro group. */
		TEST_METHOD(VoxelizationMacroGroupsOverCapCPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			RenderGroomGrid(5, 4, 0, MAX_HAIR_MACROGROUP_COUNT);
		}

		TEST_METHOD(VoxelizationMacroGroupsOverCapGPUDriven)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			RenderGroomGrid(5, 4, 1, MAX_HAIR_MACROGROUP_COUNT);
		}

		static void TickAndRenderViews(UWorld& World, UTextureRenderTarget2D& Target, const FEngineShowFlags& ShowFlags, TConstArrayView<FTestView> Views)
		{
			World.Tick(LEVELTICK_All, 1.0f / 30.0f);
			RenderViews(World, Target, ShowFlags, Views);
		}

		/** Hair is not drawn until its shaders are compiled, and each frame can request new ones (groom material, then hair pass permutations). */
		static bool RenderUntilShadersSettled(UWorld& World, UTextureRenderTarget2D& Target, const FEngineShowFlags& ShowFlags, TConstArrayView<FTestView> Views)
		{
			int32 IdleFrames = 0;
			for (int32 Frame = 0; Frame < 60 && IdleFrames < 2; ++Frame)
			{
				TickAndRenderViews(World, Target, ShowFlags, Views);
				FlushRenderingCommands();
				IdleFrames = GShaderCompilingManager->IsCompiling() ? 0 : IdleFrames + 1;
				GShaderCompilingManager->FinishAllCompilation();
			}
			return IdleFrames >= 2;
		}

		static UTextureRenderTarget2D* CreateFloatTarget(int32 SizeX, int32 SizeY)
		{
			UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
			Target->InitCustomFormat(SizeX, SizeY, PF_FloatRGBA, true);
			Target->UpdateResourceImmediate(true);
			return Target;
		}

		/** 64 strands, 20 x 20 cm, centered on the origin and facing LookAtGroomOrigin. */
		void SpawnFacingGroom(FActorTestSpawner& Spawner)
		{
			TArray<int32> VertexCounts;
			VertexCounts.Init(8, 64);
			Groom.Reset(CreateGroomAsset(MakeHairDescription(VertexCounts, MakeDDCSalt())));
			SpawnGroom(Spawner, FVector(20.0, 0.0, 20.0), FVector::ZeroVector);
		}

		// Looking at the groom along +Y
		static inline const FVector LookAtGroomOrigin = FVector(0.0, -40.0, 0.0);
		static inline const FRotator LookAtGroomRotation = FRotator(0.0f, 90.0f, 0.0f);

		/** Raw scene color: no tonemapper dithering, exposure or temporal jitter; the empty world leaves the background black. */
		static FEngineShowFlags MakeRawSceneColorShowFlags()
		{
			FEngineShowFlags ShowFlags(ESFIM_Game);
			ShowFlags.AsMutable<FPrimitiveShowFlags>().SetHair(true);
			ShowFlags.AsMutable<FPostProcessShowFlags>().SetPostProcessing(false);
			ShowFlags.AsMutable<FPostProcessShowFlags>().SetEyeAdaptation(false);
			ShowFlags.AsMutable<FPostProcessShowFlags>().SetAntiAliasing(false);
			ShowFlags.AsMutable<FPostProcessShowFlags>().SetTemporalAA(false);
			return ShowFlags;
		}

		static double SumRadiance(TConstArrayView<FFloat16Color> Pixels, int32 TargetWidth, const FIntRect& Rect)
		{
			double Sum = 0.0;
			for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
			{
				for (int32 X = Rect.Min.X; X < Rect.Max.X; ++X)
				{
					const FLinearColor Color = Pixels[Y * TargetWidth + X].GetFloats();
					Sum += double(Color.R) + double(Color.G) + double(Color.B);
				}
			}
			return Sum;
		}

		/** Lumen screen probes are temporally jittered. */
		bool MatchesMono(const TCHAR* Name, double Radiance, double MonoRadiance)
		{
			TestRunner->AddInfo(FString::Printf(TEXT("%s radiance %f, mono %f"), Name, Radiance, MonoRadiance));
			return Radiance >= 0.8 * MonoRadiance && Radiance <= 1.25 * MonoRadiance;
		}

		/** Renders Views until shaders settle, then enough frames for Lumen to converge, and returns each view's summed radiance. */
		bool RenderLumenViews(UWorld& World, int32 SizeX, int32 SizeY, TConstArrayView<FTestView> Views, TArray<double>& OutRadiance)
		{
			TStrongObjectPtr<UTextureRenderTarget2D> Target(CreateFloatTarget(SizeX, SizeY));
			const FEngineShowFlags ShowFlags = MakeRawSceneColorShowFlags();
			if (!RenderUntilShadersSettled(World, *Target, ShowFlags, Views))
			{
				return false;
			}
			for (int32 Frame = 0; Frame < 32; ++Frame)
			{
				TickAndRenderViews(World, *Target, ShowFlags, Views);
			}
			TArray<FFloat16Color> Pixels;
			if (!Target->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(Pixels) || Pixels.Num() != SizeX * SizeY)
			{
				return false;
			}
			for (const FTestView& View : Views)
			{
				OutRadiance.Add(SumRadiance(Pixels, SizeX, View.Rect));
			}
			return true;
		}

		/**
		 * Hair lit by the sky through Lumen only: a view offset in the family's buffer (second split-screen view, secondary stereo eye) must match a mono view
		 * of the same camera. Hair radiance cache probes are marked from view-relative tiles; marking them at buffer-relative positions leaves the offset view dark.
		 */
		TEST_METHOD(OffsetViewsMatchMonoLumenHairLighting)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}
			// The probe marking under test only runs for Lumen screen probe gather with its radiance cache
			FlushRenderingCommands();
			const FScopedCVar<int32> GICVar(TEXT("r.DynamicGlobalIlluminationMethod"), 1, CVarTag);
			const FScopedCVar<int32> AllowCVar(TEXT("r.Lumen.DiffuseIndirect.Allow"), 1, CVarTag);
			const FScopedCVar<int32> RadianceCacheCVar(TEXT("r.Lumen.ScreenProbeGather.RadianceCache"), 1, CVarTag);
			const FScopedCVar<int32> FinalGatherCVar(TEXT("r.Lumen.FinalGatherMethod"), 1, CVarTag);
			const FScopedCVar<int32> ScreenProbeCVar(TEXT("r.Lumen.ScreenProbeGather"), 1, CVarTag);
			const FScopedCVar<int32> ReferenceModeCVar(TEXT("r.Lumen.ScreenProbeGather.ReferenceMode"), 0, CVarTag);
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.DynamicGlobalIlluminationMethod"), 1) && HasCVarValue(TEXT("r.Lumen.DiffuseIndirect.Allow"), 1)
				&& HasCVarValue(TEXT("r.Lumen.ScreenProbeGather.RadianceCache"), 1) && HasCVarValue(TEXT("r.Lumen.FinalGatherMethod"), 1)
				&& HasCVarValue(TEXT("r.Lumen.ScreenProbeGather"), 1) && HasCVarValue(TEXT("r.Lumen.ScreenProbeGather.ReferenceMode"), 0), TEXT("Lumen overrides applied")));

			FActorTestSpawner Spawner;
			UWorld& World = Spawner.GetWorld();
			World.BeginPlay();
			SpawnFacingGroom(Spawner);
			ASSERT_THAT(IsNotNull(Groom.Get()));
			UTextureCube* Cubemap = LoadObject<UTextureCube>(nullptr, TEXT("/Engine/MapTemplates/Sky/DaylightAmbientCubemap.DaylightAmbientCubemap"));
			ASSERT_THAT(IsNotNull(Cubemap));
			// The capture would otherwise use the stand-in texture of a cubemap still compiling, and is not redone during the test
			FTextureCompilingManager::Get().FinishCompilation({ Cubemap });
			ASSERT_THAT(IsFalse(Cubemap->IsDefaultTexture(), TEXT("Cubemap compiled")));
			AActor& SkyActor = Spawner.SpawnActor<AActor>();
			USkyLightComponent* SkyLight = NewObject<USkyLightComponent>(&SkyActor);
			SkyActor.SetRootComponent(SkyLight);
			SkyLight->SetMobility(EComponentMobility::Movable);
			SkyLight->SourceType = SLS_SpecifiedCubemap;
			SkyLight->Cubemap = Cubemap;
			SkyLight->RegisterComponent();
			World.UpdateAllSkyCaptures();

			FSceneViewStateReference ViewStates[5];

			constexpr int32 Size = 128;
			const FIntRect First(0, 0, Size, Size);
			TArray<double> Mono;
			{
				const FTestView View{ First, LookAtGroomOrigin, LookAtGroomRotation, EStereoscopicPass::eSSP_FULL, ViewStates[0].GetForWorld(&World) };
				ASSERT_THAT(IsTrue(RenderLumenViews(World, Size, Size, MakeArrayView(&View, 1), Mono), TEXT("Mono rendered")));
			}
			ASSERT_THAT(IsTrue(Mono[0] > 0.0, TEXT("Sky lights the mono hair")));

			TArray<double> Split;
			{
				const FTestView Views[] =
				{
					{ First, LookAtGroomOrigin, LookAtGroomRotation, EStereoscopicPass::eSSP_FULL, ViewStates[1].GetForWorld(&World) },
					{ FIntRect(0, Size, Size, 2 * Size), LookAtGroomOrigin, LookAtGroomRotation, EStereoscopicPass::eSSP_FULL, ViewStates[2].GetForWorld(&World) },
				};
				ASSERT_THAT(IsTrue(RenderLumenViews(World, Size, 2 * Size, Views, Split), TEXT("Split-screen rendered")));
			}
			ASSERT_THAT(IsTrue(MatchesMono(TEXT("Split-screen top"), Split[0], Mono[0]), TEXT("Split-screen top matches mono")));
			ASSERT_THAT(IsTrue(MatchesMono(TEXT("Split-screen bottom"), Split[1], Mono[0]), TEXT("Split-screen bottom matches mono")));

			// Unsupported: the instanced secondary eye has no dynamic primitives for the primary eye's hair batches, and no radiance cache of its own
			if (UE::StereoRenderUtils::FStereoShaderAspects(GMaxRHIShaderPlatform).IsInstancedStereoEnabled())
			{
				TestRunner->AddWarning(TEXT("Stereo skipped: hair strands do not support instanced stereo (vr.InstancedStereo)"));
				return;
			}
			TArray<double> Stereo;
			{
				const FTestView Views[] =
				{
					{ First, LookAtGroomOrigin, LookAtGroomRotation, EStereoscopicPass::eSSP_PRIMARY, ViewStates[3].GetForWorld(&World) },
					{ FIntRect(Size, 0, 2 * Size, Size), LookAtGroomOrigin, LookAtGroomRotation, EStereoscopicPass::eSSP_SECONDARY, ViewStates[4].GetForWorld(&World) },
				};
				ASSERT_THAT(IsTrue(RenderLumenViews(World, 2 * Size, Size, Views, Stereo), TEXT("Stereo rendered")));
			}
			ASSERT_THAT(IsTrue(MatchesMono(TEXT("Stereo primary"), Stereo[0], Mono[0]), TEXT("Stereo primary matches mono")));
			ASSERT_THAT(IsTrue(MatchesMono(TEXT("Stereo secondary"), Stereo[1], Mono[0]), TEXT("Stereo secondary matches mono")));
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
