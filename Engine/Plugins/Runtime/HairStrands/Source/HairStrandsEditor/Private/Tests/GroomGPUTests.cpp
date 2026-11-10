// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/AllOf.h"
#include "CQTest.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GroomAsset.h"
#include "GroomAssetCards.h"
#include "GroomAssetMeshes.h"
#include "GroomBindingAsset.h"
#include "GroomResources.h"
#include "HairStrandsInterface.h"
#include "RHIGlobals.h"
#include "Tests/GroomGPUTestHooks.h"
#include "Tests/GroomTestUtils.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Groom::Test
{
	/**
	 * Without the SampleCount guard in InternalAddHairRBFInterpolationPass, a binding with no RBF samples binds an unallocated sample buffer (fatal).
	 * Needs a GPU RHI: run without -nullrhi.
	 */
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
			if (!IsHairStrandsEnabled(Type))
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
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
