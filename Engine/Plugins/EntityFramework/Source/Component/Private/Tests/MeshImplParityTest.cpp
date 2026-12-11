// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshComponentTestFixtures.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl_Mass.h"
#include "MeshEntityComponentImpl_Static.h"
#include "MeshEntityComponentImplementations.h"
#include "PhysicsEngine/BodySetup.h"
#include "SceneTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectIterator.h"

#if WITH_EDITORONLY_DATA
#include "MetaData/MeshMaterialSlots.h"
#endif // WITH_EDITORONLY_DATA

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
 * as more of the Mass impl reaches parity. Material slot queries are also checked
 * against the slot readers of every implementation (MaterialSlotResolvers).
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

#if WITH_EDITORONLY_DATA
/** The slot names an asset lists itself, in slot order, for the asset classes whose API this module sees; empty for the others. */
static TArray<FName> ListSlotNames(const UObject& InAsset)
{
	TArray<FName> SlotNames;
	if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(&InAsset))
	{
		for (const FStaticMaterial& Material : StaticMesh->GetStaticMaterials())
		{
			SlotNames.Add(Material.MaterialSlotName);
		}
	}
	else if (const USkinnedAsset* SkinnedAsset = Cast<USkinnedAsset>(&InAsset))
	{
		for (const FSkeletalMaterial& Material : SkinnedAsset->GetMaterials())
		{
			SlotNames.Add(Material.MaterialSlotName);
		}
	}
	return SlotNames;
}

/**
 * Checks one implementation, whose owner draws InAsset, against the slot reader of InAsset's class: same slot count, and the same index for
 * every slot name of the asset, for no name and for a name the asset does not have.
 */
static void TestImplAgainstSlotReader(FAutomationTestBase& InTest, const FString& InWhat, const FMeshEntityComponentBaseImpl& InImpl, const UObject& InAsset)
{
	using namespace UE::SceneGraph;

	InTest.TestEqual(InWhat + TEXT(": slot count"), InImpl.GetNumMaterials(), MeshMaterialSlots::GetNumSlots(InAsset));

	TArray<FName> SlotNames = ListSlotNames(InAsset);
	SlotNames.Add(NAME_None);
	SlotNames.Add(TEXT("__NoSuchMaterialSlot__"));
	for (const FName SlotName : SlotNames)
	{
		InTest.TestEqual(FString::Printf(TEXT("%s: slot '%s' index"), *InWhat, *SlotName.ToString()), InImpl.GetMaterialSlotIndex(SlotName), MeshMaterialSlots::GetSlotIndex(InAsset, SlotName));
	}
}
#endif // WITH_EDITORONLY_DATA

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

#if WITH_EDITORONLY_DATA
	// A slot name listed twice maps to its first slot, in both implementations and in the slot reader.
	UStaticMesh* RepeatedNameMesh = CreateStaticMeshWithSlotNames({"SlotA", "SlotB", "SlotA"});
	FParityFixture RepeatedNameFixture(RepeatedNameMesh);
	TestEqual(TEXT("GetMaterialSlotIndex maps a repeated name to its first slot"), RepeatedNameFixture.MassImpl->GetMaterialSlotIndex("SlotA"), 0);
	TestImplAgainstSlotReader(*this, TEXT("Repeated slot name (Mass implementation)"), *RepeatedNameFixture.MassImpl, *RepeatedNameMesh);
	TestImplAgainstSlotReader(*this, TEXT("Repeated slot name (Static implementation)"), *RepeatedNameFixture.StaticImpl, *RepeatedNameMesh);
#endif // WITH_EDITORONLY_DATA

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

#if WITH_EDITORONLY_DATA
/**
 * The material slot readers (UE::SceneGraph::MeshMaterialSlots) agree with the mesh_component implementations: for every asset class
 * with a slot reader, the implementation the component creates for that class (its registered factory) answers the same slot count and the
 * same slot name to index, on real assets of the class.
 *
 * Why: the implementations read slots from their asset directly, on every material refresh, while the slot readers answer the callers that
 * have no implementation (the entity metadata). That makes two definitions of "slot" per asset class: this test keeps the two the same. A
 * class with a slot reader but no asset listed here fails, so a new slot reader gets its check.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshEntityComponentImplParityMaterialSlotResolversTest, MESH_IMPL_PARITY_TEST_ROOT ".MaterialSlotResolvers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshEntityComponentImplParityMaterialSlotResolversTest::RunTest(const FString& Parameters)
{
	using namespace MeshEntityComponentImplParityTests;
	using namespace UE::SceneGraph;

	// Real assets per asset class. A class with no asset in the engine content is checked on its default object: a landscape
	// collision component has no slots, a groom without material groups has one, whatever the object, a packed mesh without unique
	// materials has none, and a geometry collection with no materials has none.
	TMap<FName, TArray<const TCHAR*>> AssetPaths;
	AssetPaths.Add(UStaticMesh::StaticClass()->GetFName(), { TEXT("/Engine/BasicShapes/Cube.Cube"), TEXT("/Engine/EngineMeshes/SM_MatPreviewMesh_01.SM_MatPreviewMesh_01") });
	AssetPaths.Add(USkeletalMesh::StaticClass()->GetFName(), { TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube") });
	const TSet<FName> DefaultObjectClasses = { TEXT("LandscapeHeightfieldCollisionComponent"), TEXT("GroomAsset"), TEXT("PackedMesh"), TEXT("GeometryCollection") };

	// Every asset class with a slot reader: the slot reader is found from an object of the class, its default object. A slot reader's key is
	// the name of a native asset class (the key of a mesh_component implementation factory), so a native class's default object is made when
	// it does not exist yet. A loaded class has a slot reader exactly when it has an implementation factory; a slot reader registered under
	// a name no loaded class has is not found here.
	TArray<UClass*> ResolvedClasses;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		const UObject* Default = It->HasAnyClassFlags(CLASS_Native) ? It->GetDefaultObject() : It->GetDefaultObject(/*bCreateIfNeeded*/ false);
		const bool bHasSlotReader = Default != nullptr && MeshMaterialSlots::FindSlotReader(*Default) != nullptr;
		if (bHasSlotReader != (verse::FindDefaultImplementationFactory(It->GetFName()) != nullptr))
		{
			AddError(FString::Printf(TEXT("'%s' has %s"), *It->GetName(), bHasSlotReader ? TEXT("a slot reader but no mesh_component implementation") : TEXT("a mesh_component implementation but no slot reader")));
		}
		if (bHasSlotReader)
		{
			ResolvedClasses.Add(*It);
		}
	}
	UTEST_TRUE(TEXT("UStaticMesh has a slot reader"), ResolvedClasses.Contains(UStaticMesh::StaticClass()));

	for (UClass* Class : ResolvedClasses)
	{
		const FName ClassName = Class->GetFName();
		const verse::mesh_component::FImplementationFactory* Factory = verse::FindDefaultImplementationFactory(ClassName);
		if (!TestNotNull(FString::Printf(TEXT("'%s' has a mesh_component implementation"), *ClassName.ToString()), Factory))
		{
			continue;
		}

		TArray<UObject*> Assets;
		if (const TArray<const TCHAR*>* Paths = AssetPaths.Find(ClassName))
		{
			for (const TCHAR* Path : *Paths)
			{
				UObject* Asset = FSoftObjectPath(Path).TryLoad();
				if (TestTrue(FString::Printf(TEXT("'%s' loads as a %s"), Path, *ClassName.ToString()), Asset != nullptr && Asset->GetClass() == Class))
				{
					Assets.Add(Asset);
				}
			}
		}
		else if (DefaultObjectClasses.Contains(ClassName))
		{
			Assets.Add(Class->GetDefaultObject());
		}
		else
		{
			AddError(FString::Printf(TEXT("No asset to check the '%s' slot reader on: list real assets of the class in this test"), *ClassName.ToString()));
		}

		AddInfo(FString::Printf(TEXT("'%s' slot reader checked on %d object(s)"), *ClassName.ToString(), Assets.Num()));
		for (UObject* Asset : Assets)
		{
			FParityFixture Fixture(Asset);
			const FString What = FString::Printf(TEXT("'%s' (%s implementation)"), *Asset->GetPathName(), *ClassName.ToString());
			TestEqual(What + TEXT(": the component draws the asset"), Fixture.Component->GetUEAsset(), Asset);

			const TUniquePtr<FMeshEntityComponentBaseImpl> Impl = (*Factory)(*Fixture.Component);
			if (TestTrue(What + TEXT(": the factory creates an implementation"), Impl.IsValid()))
			{
				TestImplAgainstSlotReader(*this, What, *Impl, *Asset);
			}

			// A static mesh has two implementations, the factory creating one of them depending on the Mass rendering setting.
			if (Class == UStaticMesh::StaticClass())
			{
				TestImplAgainstSlotReader(*this, FString::Printf(TEXT("'%s' (Mass implementation)"), *Asset->GetPathName()), *Fixture.MassImpl, *Asset);
				TestImplAgainstSlotReader(*this, FString::Printf(TEXT("'%s' (Static implementation)"), *Asset->GetPathName()), *Fixture.StaticImpl, *Asset);
			}
		}
	}

	return true;
}
#endif // WITH_EDITORONLY_DATA

#undef MESH_IMPL_PARITY_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
