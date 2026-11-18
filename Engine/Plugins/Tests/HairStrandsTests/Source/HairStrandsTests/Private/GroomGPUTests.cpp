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
#include "HairStrandsInterface.h"
#include "LegacyScreenPercentageDriver.h"
#include "Misc/ScopedCVar.h"
#include "RendererInterface.h"
#include "RenderingThread.h"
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

		/** Macro group bounds wider than the MarkValidPageIndex dispatch limit (~50 km at default page size) must not assert (UE-412820). */
		TEST_METHOD(VoxelizationHugeBounds)
		{
			if (SkipWithoutGPU(EHairStrandsShaderType::Strands))
			{
				return;
			}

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
			// Only X exceeds the limit, so the clamped page index buffer stays small. Centered: at 1e7 scale the view culls the groom.
			GroomComponent->SetWorldScale3D(FVector(2.0e6, 1.0, 1.0));
			GroomComponent->SetWorldLocation(FVector(-3.0e6, 0.0, 0.0));
			GroomComponent->RegisterComponent();
			ASSERT_THAT(IsTrue(GroomComponent->Bounds.BoxExtent.X > 2.6e6, TEXT("Bounds wider than the dispatch limit")));

			// These CVars are read on the render thread without ECVF_RenderThreadSafe
			FlushRenderingCommands();
			const FScopedCVar<int32> VoxelizationCVar(TEXT("r.HairStrands.Voxelization"), 1, CVarTag);
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Voxelization"), 1), TEXT("Voxelization override applied")));
			const FScopedCVar<float> AABBScaleCVar(TEXT("r.HairStrands.Voxelization.AABBScale"), 1.0f, CVarTag);

			// The first frame requests the groom material shaders; hair is not drawn (nor voxelized) until they are compiled
			World.Tick(LEVELTICK_All, 1.0f / 30.0f);
			RenderTopDown(World, *Target);
			FlushRenderingCommands();
			GShaderCompilingManager->FinishAllCompilation();

			for (const int32 GPUDriven : { 1, 0 })
			{
				const FScopedCVar<int32> GPUDrivenCVar(TEXT("r.HairStrands.Voxelization.GPUDriven"), GPUDriven, CVarTag);
				ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Voxelization.GPUDriven"), GPUDriven), TEXT("GPUDriven override applied")));
				for (int32 Frame = 0; Frame < 3; ++Frame)
				{
					World.Tick(LEVELTICK_All, 1.0f / 30.0f);
					RenderTopDown(World, *Target);
				}
				FlushRenderingCommands();
			}
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
