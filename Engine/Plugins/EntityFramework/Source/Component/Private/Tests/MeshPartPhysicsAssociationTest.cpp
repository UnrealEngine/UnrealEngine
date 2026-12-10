// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/MeshPartAssetUserData.h"
#include "MeshPartPhysicsAssociation.h"

// Verse. prefix so that the presubmit-verse job (-RunTest=Verse. on VersePrototypes) runs these
#define UE_MESH_PART_PHYSICS_ASSOCIATION_TEST_ROOT "Verse.EntityFramework.Component.MeshPartPhysicsAssociation"

/**
 * World-free coverage of FMeshPartPhysicsAssociation, the runtime form of a mesh part's body and shape claims.
 * mesh_part::OnInitializedInternal builds it from the FMeshPartAssetAssociation of the part, as these tests do.
 *
 * FBodyIterator does not look up a body by BodyIndex. It returns the one FVerseRigidBody of the mesh component for
 * every entry, with the entry's bBodyAssociated and ShapeIndices. So an entry that has bBodyAssociated set makes
 * has_dynamics drive the real body of the mesh, whatever its BodyIndex is. The tests check the entries directly,
 * because that is what the has_dynamics and has_collision code reads through the iterator.
 */
namespace MeshPartPhysicsAssociationTests
{

constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

FMeshPartAssetPhysicsBodyAssociation MakeBodyAssociation(const FName BodyName, const int32 BodyIndex)
{
	FMeshPartAssetPhysicsBodyAssociation Association;
	Association.BodyName = BodyName;
	Association.BodyIndex = BodyIndex;
	return Association;
}

FMeshPartAssetPhysicsShapeAssociation MakeShapeAssociation(const FName BodyName, const FName ShapeName, const int32 BodyIndex, const int32 ShapeIndex)
{
	FMeshPartAssetPhysicsShapeAssociation Association;
	Association.BodyName = BodyName;
	Association.ShapeName = ShapeName;
	Association.BodyIndex = BodyIndex;
	Association.ShapeIndex = ShapeIndex;
	return Association;
}

/** Builds the runtime association the way mesh_part::OnInitializedInternal does */
verse::FMeshPartPhysicsAssociation MakeRuntimeAssociation(const FMeshPartAssetAssociation& AssetAssociation)
{
	return verse::FMeshPartPhysicsAssociation(AssetAssociation.PhysicsBodyAssociations, AssetAssociation.PhysicsShapeAssociations);
}

/** Number of entries that claim their body, which is the number of times has_dynamics acts on the mesh's body */
int32 CountBodyClaims(const verse::FMeshPartPhysicsAssociation& Association)
{
	int32 Count = 0;
	for (const verse::FMeshPartPhysicsAssociation::FPerBody& PerBody : Association.PerBodyData)
	{
		Count += PerBody.bBodyAssociated ? 1 : 0;
	}
	return Count;
}

bool ClaimsBodyIndex(const verse::FMeshPartPhysicsAssociation& Association, const int32 BodyIndex)
{
	for (const verse::FMeshPartPhysicsAssociation::FPerBody& PerBody : Association.PerBodyData)
	{
		if (PerBody.bBodyAssociated && PerBody.BodyIndex == BodyIndex)
		{
			return true;
		}
	}
	return false;
}

bool ClaimsShapeIndex(const verse::FMeshPartPhysicsAssociation& Association, const int32 ShapeIndex)
{
	for (const verse::FMeshPartPhysicsAssociation::FPerBody& PerBody : Association.PerBodyData)
	{
		if (PerBody.ShapeIndices.Contains(ShapeIndex))
		{
			return true;
		}
	}
	return false;
}

} // namespace MeshPartPhysicsAssociationTests

/**
 * A stale association is one whose body or shape no longer exists on the mesh. The editor keeps it, by name, with
 * BodyIndex or ShapeIndex INDEX_NONE, and the rule is that it claims nothing. The validator ignores it, so the runtime
 * must too.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPartPhysicsAssociationStaleClaimsTest, UE_MESH_PART_PHYSICS_ASSOCIATION_TEST_ROOT ".StaleAssociationsClaimNothing", MeshPartPhysicsAssociationTests::TestFlags)
bool FMeshPartPhysicsAssociationStaleClaimsTest::RunTest(const FString& Parameters)
{
	using namespace MeshPartPhysicsAssociationTests;

	const FName LiveBody(TEXT("Body"));
	const FName MissingBody(TEXT("MissingBody"));

	// A part whose only body claim is stale must claim no body, or has_dynamics would drive the mesh's real body
	{
		FMeshPartAssetAssociation AssetAssociation;
		AssetAssociation.Name = TEXT("StaleBodyPart");
		AssetAssociation.PhysicsBodyAssociations.Add(MakeBodyAssociation(MissingBody, INDEX_NONE));

		const verse::FMeshPartPhysicsAssociation Association = MakeRuntimeAssociation(AssetAssociation);
		UTEST_EQUAL("A stale body association claims no body", CountBodyClaims(Association), 0);
	}

	// A stale body claim next to a live one must not add a second claim on the mesh's body
	{
		FMeshPartAssetAssociation AssetAssociation;
		AssetAssociation.Name = TEXT("MixedBodyPart");
		AssetAssociation.PhysicsBodyAssociations.Add(MakeBodyAssociation(LiveBody, 0));
		AssetAssociation.PhysicsBodyAssociations.Add(MakeBodyAssociation(MissingBody, INDEX_NONE));

		const verse::FMeshPartPhysicsAssociation Association = MakeRuntimeAssociation(AssetAssociation);
		UTEST_TRUE("The live body association still claims its body", ClaimsBodyIndex(Association, 0));
		UTEST_EQUAL("Only the live body association claims a body", CountBodyClaims(Association), 1);
	}

	// A part whose only shape claim is stale must claim no shape and no body
	{
		FMeshPartAssetAssociation AssetAssociation;
		AssetAssociation.Name = TEXT("StaleShapePart");
		AssetAssociation.PhysicsShapeAssociations.Add(MakeShapeAssociation(LiveBody, TEXT("MissingShape"), 0, INDEX_NONE));

		const verse::FMeshPartPhysicsAssociation Association = MakeRuntimeAssociation(AssetAssociation);
		UTEST_FALSE("A stale shape association claims no shape", ClaimsShapeIndex(Association, INDEX_NONE));
		UTEST_EQUAL("A stale shape association claims no body", CountBodyClaims(Association), 0);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
