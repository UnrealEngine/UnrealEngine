// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Materials/Material.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "MeshComponentTestFixtures.h"

#define ISM_MATERIAL_TEST_ROOT "System.Engine.EntityFramework.Component.Mesh.ISMMaterial"

/**
 * Decision table for the auto-ISM material usage opt-out.
 *
 * A material without the InstancedStaticMeshes usage flag draws the default material when rendered through
 * an instanced static mesh proxy in a game session, so the batching processor must send such meshes back to
 * the per-mesh path. This pins DoMeshMaterialsSupportISMRendering's slot resolution (override slot when set,
 * asset slot otherwise) and its exemptions (null slots, special engine materials).
 */
namespace MeshISMMaterialUsageOptOutTests
{

using UE::MeshComponentTestFixtures::CreateTransientMaterial;

static FMassStaticMeshFragment CreateMeshFragmentWithSlotMaterials(const TArray<UMaterialInterface*>& SlotMaterials)
{
	return FMassStaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotMaterials(SlotMaterials));
}

static FMassOverrideMaterialsFragment CreateOverridesFragment(const TArray<UMaterialInterface*>& OverrideMaterials)
{
	FMassOverrideMaterialsFragment Fragment;
	Fragment.OverrideMaterials.Append(OverrideMaterials);
	return Fragment;
}

} // namespace MeshISMMaterialUsageOptOutTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshISMMaterialUsageOptOutTest, ISM_MATERIAL_TEST_ROOT ".OptOutDecision", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshISMMaterialUsageOptOutTest::RunTest(const FString& Parameters)
{
	using namespace MeshISMMaterialUsageOptOutTests;
	using UE::MassEngine::Mesh::DoMeshMaterialsSupportISMRendering;

	UMaterial* FlaggedMaterial = CreateTransientMaterial(true);
	UMaterial* UnflaggedMaterial = CreateTransientMaterial(false);

	{
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({FlaggedMaterial});
		TestTrue(TEXT("A flagged asset slot batches"), DoMeshMaterialsSupportISMRendering(MeshFragment, nullptr));
	}

	{
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({UnflaggedMaterial});
		const UMaterialInterface* UnsupportedMaterial = nullptr;
		TestFalse(TEXT("An unflagged asset slot opts out"), DoMeshMaterialsSupportISMRendering(MeshFragment, nullptr, &UnsupportedMaterial));
		TestEqual(TEXT("The unflagged asset slot material is reported"), UnsupportedMaterial, static_cast<const UMaterialInterface*>(UnflaggedMaterial));
	}

	{
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({FlaggedMaterial, UnflaggedMaterial});
		const UMaterialInterface* UnsupportedMaterial = nullptr;
		TestFalse(TEXT("One unflagged slot among flagged ones opts out"), DoMeshMaterialsSupportISMRendering(MeshFragment, nullptr, &UnsupportedMaterial));
		TestEqual(TEXT("The failing slot's material is reported"), UnsupportedMaterial, static_cast<const UMaterialInterface*>(UnflaggedMaterial));
	}

	{
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({UnflaggedMaterial});
		const FMassOverrideMaterialsFragment Overrides = CreateOverridesFragment({FlaggedMaterial});
		TestTrue(TEXT("A flagged override on an unflagged asset slot batches"), DoMeshMaterialsSupportISMRendering(MeshFragment, &Overrides));
	}

	{
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({FlaggedMaterial});
		const FMassOverrideMaterialsFragment Overrides = CreateOverridesFragment({UnflaggedMaterial});
		const UMaterialInterface* UnsupportedMaterial = nullptr;
		TestFalse(TEXT("An unflagged override on a flagged asset slot opts out"), DoMeshMaterialsSupportISMRendering(MeshFragment, &Overrides, &UnsupportedMaterial));
		TestEqual(TEXT("The unflagged override material is reported"), UnsupportedMaterial, static_cast<const UMaterialInterface*>(UnflaggedMaterial));
	}

	{
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({FlaggedMaterial});
		const FMassOverrideMaterialsFragment Overrides = CreateOverridesFragment({nullptr});
		TestTrue(TEXT("A null override falls through to the flagged asset slot"), DoMeshMaterialsSupportISMRendering(MeshFragment, &Overrides));
	}

	{
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({nullptr});
		TestTrue(TEXT("A null slot batches: it renders the default material on every path"), DoMeshMaterialsSupportISMRendering(MeshFragment, nullptr));
	}

#if WITH_EDITORONLY_DATA
	{
		// The Nanite audit validates the resolved override material, so the slot material's flag alone must not admit the mesh.
		UMaterial* FlaggedWithUnflaggedNaniteOverride = CreateTransientMaterial(true);
		FlaggedWithUnflaggedNaniteOverride->NaniteOverrideMaterial.OverrideMaterialEditor = UnflaggedMaterial;
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({FlaggedWithUnflaggedNaniteOverride});
		const UMaterialInterface* UnsupportedMaterial = nullptr;
		TestFalse(TEXT("An unflagged Nanite override on a flagged slot opts out"), DoMeshMaterialsSupportISMRendering(MeshFragment, nullptr, &UnsupportedMaterial));
		TestEqual(TEXT("The unflagged Nanite override is reported"), UnsupportedMaterial, static_cast<const UMaterialInterface*>(UnflaggedMaterial));
	}

	{
		UMaterial* FlaggedWithFlaggedNaniteOverride = CreateTransientMaterial(true);
		FlaggedWithFlaggedNaniteOverride->NaniteOverrideMaterial.OverrideMaterialEditor = FlaggedMaterial;
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({FlaggedWithFlaggedNaniteOverride});
		TestTrue(TEXT("A flagged Nanite override on a flagged slot batches"), DoMeshMaterialsSupportISMRendering(MeshFragment, nullptr));
	}
#endif // WITH_EDITORONLY_DATA

	{
		// Authored rather than UMaterial::GetDefaultMaterial: a shipped engine material can pass through the exemption
		// or through its own usage flags, so only a material carrying the exemption bit alone proves the exemption is consulted.
		UMaterial* SpecialEngineMaterial = CreateTransientMaterial(false);
		SpecialEngineMaterial->bUsedAsSpecialEngineMaterial = true;
		const FMassStaticMeshFragment MeshFragment = CreateMeshFragmentWithSlotMaterials({SpecialEngineMaterial});
		TestTrue(TEXT("A special engine material batches without the flag"), DoMeshMaterialsSupportISMRendering(MeshFragment, nullptr));
	}

	{
		const FMassStaticMeshFragment EmptyMeshFragment;
		TestTrue(TEXT("A fragment without a mesh batches: there is nothing to resolve slots against"), DoMeshMaterialsSupportISMRendering(EmptyMeshFragment, nullptr));
	}

	return true;
}

#undef ISM_MATERIAL_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
