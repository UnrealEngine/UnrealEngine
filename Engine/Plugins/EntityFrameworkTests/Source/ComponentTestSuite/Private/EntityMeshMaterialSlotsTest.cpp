// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Materials/MaterialInterface.h"
#include "MetaData/MeshMaterialSlots.h"
#include "Modules/ModuleManager.h"
#include "UObject/SoftObjectPath.h"

namespace UE::SceneGraph::MeshMaterialSlotsTest
{

/** Checks the slot reader of one asset against the slots the asset lists itself, given as (slot name, material) in slot order. */
static void CheckAgainstAsset(FAutomationTestBase& InTest, const UObject& InAsset, const TArray<TPair<FName, UMaterialInterface*>>& InExpectedSlots)
{
	using namespace UE::SceneGraph::MeshMaterialSlots;

	const FString Where = InAsset.GetPathName();
	InTest.TestEqual(FString::Printf(TEXT("'%s' slot count"), *Where), GetNumSlots(InAsset), InExpectedSlots.Num());

	for (int32 SlotIndex = 0; SlotIndex < InExpectedSlots.Num(); ++SlotIndex)
	{
		const FName SlotName = InExpectedSlots[SlotIndex].Key;

		// A name listed twice resolves to its first slot, as every runtime lookup does.
		const int32 FirstIndex = InExpectedSlots.IndexOfByPredicate([SlotName](const TPair<FName, UMaterialInterface*>& Slot) { return Slot.Key == SlotName; });
		InTest.TestEqual(FString::Printf(TEXT("'%s' slot '%s' index"), *Where, *SlotName.ToString()), GetSlotIndex(InAsset, SlotName), FirstIndex);
		InTest.TestEqual(FString::Printf(TEXT("'%s' slot %d material"), *Where, SlotIndex), GetPathNameSafe(GetSlotMaterial(InAsset, SlotIndex)), GetPathNameSafe(InExpectedSlots[SlotIndex].Value));
	}

	InTest.TestEqual(FString::Printf(TEXT("'%s' unknown slot name"), *Where), GetSlotIndex(InAsset, TEXT("__NoSuchMaterialSlot__")), int32(INDEX_NONE));
	InTest.TestNull(FString::Printf(TEXT("'%s' material past the last slot"), *Where), GetSlotMaterial(InAsset, InExpectedSlots.Num()));
}

} // namespace UE::SceneGraph::MeshMaterialSlotsTest

/**
 * The material slot readers agree with the asset APIs they stand for: same slot count, slot name to index, and the
 * material the asset assigns to each slot. The entity metadata's material rebuild reads slots through these
 * slot readers, so a slot reader that drifted from its asset class would misplace overrides. The implementations read their
 * asset directly; System.Engine.EntityFramework.Component.Mesh.ImplParity.MaterialSlotResolvers checks them against
 * the slot readers.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityMeshMaterialSlotsTest, "SceneGraph.Entity.Component.MeshComponent.MaterialSlots", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEntityMeshMaterialSlotsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneGraph::MeshMaterialSlots;
	using namespace UE::SceneGraph::MeshMaterialSlotsTest;

	// Static meshes: one with a single slot, one with several.
	for (const TCHAR* Path : { TEXT("/Engine/BasicShapes/Cube.Cube"), TEXT("/Engine/EngineMeshes/SM_MatPreviewMesh_01.SM_MatPreviewMesh_01") })
	{
		const UStaticMesh* Mesh = Cast<UStaticMesh>(FSoftObjectPath(Path).TryLoad());
		UTEST_NOT_NULL(FString::Printf(TEXT("'%s' loads"), Path), Mesh);
		UTEST_TRUE(FString::Printf(TEXT("'%s' has a slot reader"), Path), FindSlotReader(*Mesh) != nullptr);

		TArray<TPair<FName, UMaterialInterface*>> Slots;
		for (const FStaticMaterial& Material : Mesh->GetStaticMaterials())
		{
			Slots.Emplace(Material.MaterialSlotName, Material.MaterialInterface);
		}
		CheckAgainstAsset(*this, *Mesh, Slots);
	}

	// Skeletal meshes.
	{
		const TCHAR* Path = TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube");
		const USkeletalMesh* Mesh = Cast<USkeletalMesh>(FSoftObjectPath(Path).TryLoad());
		UTEST_NOT_NULL(FString::Printf(TEXT("'%s' loads"), Path), Mesh);
		UTEST_TRUE(FString::Printf(TEXT("'%s' has a slot reader"), Path), FindSlotReader(*Mesh) != nullptr);

		TArray<TPair<FName, UMaterialInterface*>> Slots;
		for (const FSkeletalMaterial& Material : Mesh->GetMaterials())
		{
			Slots.Emplace(Material.MaterialSlotName, Material.MaterialInterface);
		}
		CheckAgainstAsset(*this, *Mesh, Slots);
	}

	// Landscape: covered, with no slots.
	{
		const ULandscapeHeightfieldCollisionComponent& Landscape = *GetDefault<ULandscapeHeightfieldCollisionComponent>();
		UTEST_TRUE(TEXT("The landscape has a slot reader"), FindSlotReader(Landscape) != nullptr);
		CheckAgainstAsset(*this, Landscape, {});
	}

	// Groom: the groom slot reader is registered by the VerseGroom plugin, which is off by default; the hair plugin alone does not register
	// the groom slot reader. This module depends on neither plugin, so only the registration and the one-slot minimum are checked here.
	const UClass* GroomClass = FindObject<UClass>(FTopLevelAssetPath(TEXT("/Script/HairStrandsCore"), TEXT("GroomAsset")));
	if (GroomClass != nullptr && FModuleManager::Get().IsModuleLoaded(TEXT("VerseGroom")))
	{
		const UObject& Groom = *GroomClass->GetDefaultObject();
		UTEST_TRUE(TEXT("The groom asset has a slot reader"), FindSlotReader(Groom) != nullptr);
		TestTrue(TEXT("A groom has at least one slot"), GetNumSlots(Groom) >= 1);
	}
	else
	{
		AddInfo(TEXT("The VerseGroom plugin is not loaded, so the groom slot reader is not checked."));
	}

	// An asset class nobody registered is not covered, rather than covered with no slots.
	UTEST_FALSE(TEXT("A material has no slot reader"), FindSlotReader(*GetDefault<UMaterialInterface>()) != nullptr);

	return true;
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
