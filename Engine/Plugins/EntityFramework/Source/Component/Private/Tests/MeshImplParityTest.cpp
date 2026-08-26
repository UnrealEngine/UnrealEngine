// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshComponentTestFixtures.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_Mass.h"
#include "MeshEntityComponentImpl_Static.h"
#include "PhysicsEngine/BodySetup.h"
#include "SceneTypes.h"
#include "UObject/Package.h"

#define MESH_IMPL_PARITY_TEST_ROOT "System.Engine.EntityFramework.Component.Mesh.ImplParity"

/**
 * Parity suite for mesh_component implementations.
 *
 * FMeshEntityComponentImpl_Mass and FMeshEntityComponentImpl_Static answer the same
 * FMeshEntityComponentBaseImpl contract through different backends (Mass fragments vs
 * a render proxy). mesh_component call sites (material cache, slot mapping, bounds)
 * assume the answers agree, so every base-interface function both impls support gets
 * asserted equal here, against the same component state.
 *
 * Covered so far: material slot queries, body setup and bounds. Extend this fixture
 * as more of the Mass impl reaches parity.
 */
namespace MeshEntityComponentImplParityTests
{

struct FParityFixture
{
	verse::mesh_component* Component = nullptr;
	TUniquePtr<FMeshEntityComponentImpl_Mass> MassImpl;
	TUniquePtr<FMeshEntityComponentImpl_Static> StaticImpl;

	// A "no asset" fixture is intentionally not offered: verse::mesh defaults to the engine cube, so a mesh_component always resolves some asset.
	// The degenerate case worth pinning is a non-UStaticMesh asset (see the NonStaticMeshAsset test).
	explicit FParityFixture(TNotNull<UObject*> Asset)
	{
		Component = NewObject<verse::mesh_component>(GetTransientPackage(), NAME_None, RF_Transient);

		verse::mesh* MeshAsset = NewObject<verse::mesh>(Component, NAME_None, RF_Transient);
		MeshAsset->SetAssetPath(Asset->GetPathName());
		Component->Mesh.Init(MeshAsset, Component);

		MassImpl = MakeUnique<FMeshEntityComponentImpl_Mass>(*Component);
		StaticImpl = MakeUnique<FMeshEntityComponentImpl_Static>(*Component);
	}
};

using UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames;

static void TestBoundsEqual(FAutomationTestBase& Test, const FString& What, const FBoxSphereBounds& Actual, const FBoxSphereBounds& Expected)
{
	Test.TestEqual(What + TEXT(" (origin)"), Actual.Origin, Expected.Origin);
	Test.TestEqual(What + TEXT(" (extent)"), Actual.BoxExtent, Expected.BoxExtent);
	Test.TestEqual(What + TEXT(" (radius)"), Actual.SphereRadius, Expected.SphereRadius);
}

} // namespace MeshEntityComponentImplParityTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityMaterialSlotsTest, MESH_IMPL_PARITY_TEST_ROOT ".MaterialSlots", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityMaterialSlotsTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	const TArray<FName> SlotNames = {"SlotA", "SlotB", "SlotC"};
	UStaticMesh* StaticMesh = CreateStaticMeshWithSlotNames(SlotNames);
	FParityFixture Fixture(StaticMesh);

	TestEqual(TEXT("Component resolves the static mesh asset"), Fixture.Component->GetUEAsset(), Cast<UObject>(StaticMesh));

	TestEqual(TEXT("GetNumMaterials parity"), Fixture.MassImpl->GetNumMaterials(), Fixture.StaticImpl->GetNumMaterials());
	TestEqual(TEXT("GetNumMaterials matches slot count"), Fixture.MassImpl->GetNumMaterials(), SlotNames.Num());

	for (int32 SlotIndex = 0; SlotIndex < SlotNames.Num(); ++SlotIndex)
	{
		const FName SlotName = SlotNames[SlotIndex];
		TestEqual(FString::Printf(TEXT("GetMaterialSlotIndex parity for %s"), *SlotName.ToString()),
			Fixture.MassImpl->GetMaterialSlotIndex(SlotName), Fixture.StaticImpl->GetMaterialSlotIndex(SlotName));
		TestEqual(FString::Printf(TEXT("GetMaterialSlotIndex maps %s"), *SlotName.ToString()),
			Fixture.MassImpl->GetMaterialSlotIndex(SlotName), SlotIndex);
	}

	const FName UnknownSlotName("NoSuchSlot");
	TestEqual(TEXT("GetMaterialSlotIndex parity for unknown slot"),
		Fixture.MassImpl->GetMaterialSlotIndex(UnknownSlotName), Fixture.StaticImpl->GetMaterialSlotIndex(UnknownSlotName));
	TestEqual(TEXT("GetMaterialSlotIndex rejects unknown slot"), Fixture.MassImpl->GetMaterialSlotIndex(UnknownSlotName), INDEX_NONE);

	TestEqual(TEXT("GetBodySetup parity"), Fixture.MassImpl->GetBodySetup(), Fixture.StaticImpl->GetBodySetup());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityBoundsTest, MESH_IMPL_PARITY_TEST_ROOT ".Bounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityBoundsTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	UStaticMesh* StaticMesh = CreateStaticMeshWithSlotNames({"SlotA"});
	FParityFixture Fixture(StaticMesh);

	// The Static impl only serves GetBounds/GetLocalBounds once its scene proxy exists, so local-space
	// parity is asserted against its ComputeBounds, which both of its accessors are built on.
	TestBoundsEqual(*this, TEXT("GetLocalBounds parity"), Fixture.MassImpl->GetLocalBounds(), Fixture.StaticImpl->ComputeBounds(FTransform::Identity));
	TestBoundsEqual(*this, TEXT("GetLocalBounds matches the mesh bounds"), Fixture.MassImpl->GetLocalBounds(), StaticMesh->GetBounds());

	// The fixture component has no transform component, so its transform is identity and world == local.
	TestBoundsEqual(*this, TEXT("GetBounds at identity transform"), Fixture.MassImpl->GetBounds(), Fixture.MassImpl->GetLocalBounds());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityCustomPrimitiveDataTest, MESH_IMPL_PARITY_TEST_ROOT ".CustomPrimitiveData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityCustomPrimitiveDataTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	FParityFixture Fixture(CreateStaticMeshWithSlotNames({"SlotA"}));

	// The store lives on the component, shared by both impls, so it must be writable regardless of which impl is installed.
	FCustomPrimitiveData* Data = Fixture.Component->GetCustomPrimitiveDataForWrite();
	if (!TestNotNull(TEXT("mesh_component exposes a custom primitive data store"), Data))
	{
		return false;
	}

	Data->Data = {1.0f, 2.0f, 3.0f};
	TestEqual(TEXT("Writes read back through the accessor"), Fixture.Component->GetCustomPrimitiveData().Data, Data->Data);

	// Both fixtures live outside a scene; the flush must tolerate that.
	Fixture.MassImpl->FlushCustomPrimitiveDataToScene();
	Fixture.StaticImpl->FlushCustomPrimitiveDataToScene();

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityUnassignedMaterialDefaultsTest, MESH_IMPL_PARITY_TEST_ROOT ".UnassignedMaterialDefaults", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityUnassignedMaterialDefaultsTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	// Verse mesh reflection defaults unauthored slot fields to the default surface material. The legacy impl
	// never promotes untouched fields to component overrides (the asset's slot materials render), so the Mass
	// snapshot must emit no override for them either.
	UMaterialInterface* UnassignedDefault = UMaterial::GetDefaultMaterial(MD_Surface);

	TArray<TObjectPtr<UMaterialInterface>> Materials = {UnassignedDefault, UnassignedDefault};
	TestFalse(TEXT("Untouched default fields leave no explicit override"), FMeshEntityComponentImpl_Mass::NullOutUnassignedDefaultMaterials(Materials));
	TestNull(TEXT("Untouched default slot 0 falls through to the asset material"), Materials[0].Get());
	TestNull(TEXT("Untouched default slot 1 falls through to the asset material"), Materials[1].Get());

	// A slot with no cached verse material snapshots as null and is not an override either.
	TArray<TObjectPtr<UMaterialInterface>> SparseMaterials = {nullptr, UnassignedDefault};
	TestFalse(TEXT("Null and default-only slots leave no explicit override"), FMeshEntityComponentImpl_Mass::NullOutUnassignedDefaultMaterials(SparseMaterials));

	TArray<TObjectPtr<UMaterialInterface>> EmptyMaterials;
	TestFalse(TEXT("An empty snapshot leaves no explicit override"), FMeshEntityComponentImpl_Mass::NullOutUnassignedDefaultMaterials(EmptyMaterials));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityPartialMaterialAssignmentTest, MESH_IMPL_PARITY_TEST_ROOT ".PartialMaterialAssignment", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityPartialMaterialAssignmentTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	// A component with slot 0 assigned and slot 1 untouched must override slot 0 alone: the untouched entry
	// becomes null so the render-state helpers fall through to the asset material for that slot only.
	UMaterialInterface* UnassignedDefault = UMaterial::GetDefaultMaterial(MD_Surface);
	UMaterial* AssignedMaterial = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);

	TArray<TObjectPtr<UMaterialInterface>> Materials = {AssignedMaterial, UnassignedDefault};
	TestTrue(TEXT("A partially assigned snapshot keeps its explicit override"), FMeshEntityComponentImpl_Mass::NullOutUnassignedDefaultMaterials(Materials));
	TestEqual(TEXT("Assigned slot 0 stays an override"), Materials[0].Get(), static_cast<UMaterialInterface*>(AssignedMaterial));
	TestNull(TEXT("Untouched default slot 1 falls through to the asset material"), Materials[1].Get());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityNonStaticMeshAssetTest, MESH_IMPL_PARITY_TEST_ROOT ".NonStaticMeshAsset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityNonStaticMeshAssetTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	UMaterial* NonMeshAsset = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	FParityFixture Fixture(NonMeshAsset);

	TestEqual(TEXT("GetNumMaterials parity for non-static-mesh asset"), Fixture.MassImpl->GetNumMaterials(), Fixture.StaticImpl->GetNumMaterials());
	TestEqual(TEXT("GetNumMaterials for non-static-mesh asset"), Fixture.MassImpl->GetNumMaterials(), 0);

	const FName SlotName("SlotA");
	TestEqual(TEXT("GetMaterialSlotIndex parity for non-static-mesh asset"),
		Fixture.MassImpl->GetMaterialSlotIndex(SlotName), Fixture.StaticImpl->GetMaterialSlotIndex(SlotName));
	TestEqual(TEXT("GetMaterialSlotIndex for non-static-mesh asset"), Fixture.MassImpl->GetMaterialSlotIndex(SlotName), INDEX_NONE);

	TestEqual(TEXT("GetBodySetup parity for non-static-mesh asset"), Fixture.MassImpl->GetBodySetup(), Fixture.StaticImpl->GetBodySetup());

	TestBoundsEqual(*this, TEXT("GetLocalBounds parity for non-static-mesh asset"), Fixture.MassImpl->GetLocalBounds(), Fixture.StaticImpl->ComputeBounds(FTransform::Identity));

	return true;
}

#undef MESH_IMPL_PARITY_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
