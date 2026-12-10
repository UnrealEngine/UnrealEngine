// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

#include "Entity.h"
#include "Mass/TestableEnsures.h"
#include "MeshEntityComponent.h"
#include "MetaData/MeshComponentMetaData.h"
#include "MetaData/MeshComponentMetaDataInternal.h"
#include "MetaData/MeshComponentMetaDataReaders.h"
#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "MetaData/Rules/EntityMetaDataPayloadMapping.h"
#include "SceneGraphTestFixtures.h"

#define TEST_NAME_ROOT "System.Engine.EntityFramework.Component.Mesh.CollisionMetaData"

// The collision settings a mesh component records in its entity's metadata (FEntityMetaDataMeshComponentCollision): the payload mapping
// fits the component and its record rules, a reader is registered for the struct, and the live read follows the component.
namespace MeshCollisionMetaDataTests
{

using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshCollisionMetaDataMappingTest, TEST_NAME_ROOT ".Mapping", WorldTestFlags)
bool FMeshCollisionMetaDataMappingTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityMetaData;

	const Rules::FPayloadMapping* Mapping = Rules::FindPayloadMapping(Rules::GetMeshCollisionMappingName());
	UTEST_NOT_NULL(TEXT("The collision mapping is registered"), Mapping);

	// Every field has a source on mesh_component that its record rules record, with a type the field can take
	TArray<FString> Errors;
	Mapping->Validate(Errors);
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	UTEST_TRUE(TEXT("The collision mapping fits mesh_component and its record rules"), Errors.IsEmpty());
	UTEST_TRUE(TEXT("The collision mapping is usable by the readers"), Rules::IsMeshCollisionMappingUsable());

	TArray<FName> Sources;
	Mapping->GetSourceProperties(Sources);
	UTEST_EQUAL(TEXT("Collidable, Queryable and CanAffectNavigation are recorded"), Sources.Num(), 3);

	bool bHasReader = false;
	Read::ForEachComponentReader([&bHasReader](const Read::FComponentReader& Reader)
	{
		bHasReader |= Reader.GetValuesStruct && Reader.GetValuesStruct() == FEntityMetaDataMeshComponentCollision::StaticStruct();
	});
	UTEST_TRUE(TEXT("A component reader fills FEntityMetaDataMeshComponentCollision"), bHasReader);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshCollisionMetaDataLiveReadTest, TEST_NAME_ROOT ".LiveRead", WorldTestFlags)
bool FMeshCollisionMetaDataLiveReadTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}

	FEntityMetaDataMeshComponentCollision Collision;
	UE::EntityMetaData::Read::ReadLiveMeshComponentCollision(*MeshComponent, Collision);
	UTEST_TRUE(TEXT("A mesh component collides, is queryable and affects navigation by default"), Collision.IsCollidable() && Collision.IsQueryable() && Collision.CanAffectNavigation());

	MeshComponent->SetCollidable(Eaccessor{}, false);
	UE::EntityMetaData::Read::ReadLiveMeshComponentCollision(*MeshComponent, Collision);
	UTEST_FALSE(TEXT("Collidable follows the component"), Collision.IsCollidable());
	UTEST_TRUE(TEXT("Queryable is left as it was"), Collision.IsQueryable());

#if WITH_SERVER_CODE
	// The setter only writes where navigation is generated
	MeshComponent->SetCanAffectNavigation(Eaccessor{}, false);
	UE::EntityMetaData::Read::ReadLiveMeshComponentCollision(*MeshComponent, Collision);
	UTEST_FALSE(TEXT("CanAffectNavigation follows the component"), Collision.CanAffectNavigation());
#endif // WITH_SERVER_CODE

	return true;
}

} // namespace MeshCollisionMetaDataTests

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
