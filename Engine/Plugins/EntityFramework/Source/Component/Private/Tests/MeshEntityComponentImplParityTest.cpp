// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_Mass.h"
#include "MeshEntityComponentImpl_Static.h"
#include "PhysicsEngine/BodySetup.h"
#include "SceneTypes.h"
#include "UObject/Package.h"

#define TEST_NAME_ROOT "System.Engine.EntityFramework.Component.MeshImplParity"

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

static UStaticMesh* CreateStaticMeshWithSlots(const TArray<FName>& SlotNames)
{
	UStaticMesh* StaticMesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);

	TArray<FStaticMaterial> Materials;
	Materials.Reserve(SlotNames.Num());
	for (const FName& SlotName : SlotNames)
	{
		Materials.Emplace(nullptr, SlotName);
	}
	StaticMesh->SetStaticMaterials(Materials);

	// A transient mesh has no render data, so UStaticMesh::GetBounds() reads whatever ExtendedBounds holds.
	// Keep the sphere radius below BoxExtent.Size() (~374): FBoxSphereBounds::TransformBy clamps to it, even under an identity transform.
	StaticMesh->SetExtendedBounds(FBoxSphereBounds(FVector(10.0, 20.0, 30.0), FVector(100.0, 200.0, 300.0), 350.0f));

	return StaticMesh;
}

static void TestBoundsEqual(FAutomationTestBase& Test, const FString& What, const FBoxSphereBounds& Actual, const FBoxSphereBounds& Expected)
{
	Test.TestEqual(What + TEXT(" (origin)"), Actual.Origin, Expected.Origin);
	Test.TestEqual(What + TEXT(" (extent)"), Actual.BoxExtent, Expected.BoxExtent);
	Test.TestEqual(What + TEXT(" (radius)"), Actual.SphereRadius, Expected.SphereRadius);
}

} // namespace MeshEntityComponentImplParityTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityMaterialSlotsTest, TEST_NAME_ROOT ".MaterialSlots", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityMaterialSlotsTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	const TArray<FName> SlotNames = {"SlotA", "SlotB", "SlotC"};
	UStaticMesh* StaticMesh = CreateStaticMeshWithSlots(SlotNames);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityBoundsTest, TEST_NAME_ROOT ".Bounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityBoundsTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	UStaticMesh* StaticMesh = CreateStaticMeshWithSlots({"SlotA"});
	FParityFixture Fixture(StaticMesh);

	// The Static impl only serves GetBounds/GetLocalBounds once its scene proxy exists, so local-space
	// parity is asserted against its ComputeBounds, which both of its accessors are built on.
	TestBoundsEqual(*this, TEXT("GetLocalBounds parity"), Fixture.MassImpl->GetLocalBounds(), Fixture.StaticImpl->ComputeBounds(FTransform::Identity));
	TestBoundsEqual(*this, TEXT("GetLocalBounds matches the mesh bounds"), Fixture.MassImpl->GetLocalBounds(), StaticMesh->GetBounds());

	// The fixture component has no transform component, so its transform is identity and world == local.
	TestBoundsEqual(*this, TEXT("GetBounds at identity transform"), Fixture.MassImpl->GetBounds(), Fixture.MassImpl->GetLocalBounds());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityCustomPrimitiveDataTest, TEST_NAME_ROOT ".CustomPrimitiveData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityCustomPrimitiveDataTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;

	FParityFixture Fixture(CreateStaticMeshWithSlots({"SlotA"}));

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityNonStaticMeshAssetTest, TEST_NAME_ROOT ".NonStaticMeshAsset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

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

#endif // WITH_DEV_AUTOMATION_TESTS
