// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Engine/World.h"
#include "EntityEQSTestUtils.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "Items/EnvQueryItemType_Entity.h"
#include "Misc/AutomationTest.h"
#include "Tag.h"
#include "TagKey.h"
#include "Tests/EnvQueryTest_EntityTags.h"
#include "UObject/Package.h"
#include "VerseContentScope.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseTagsTestUtil.h"

namespace UE::EntityEQS::Tests
{
	FVerseTagTypeInfoContainer MakeTagContainer(TConstArrayView<FVerseTagTypeInfo> TagTypes)
	{
		FVerseTagTypeInfoContainer Container;
		for (const FVerseTagTypeInfo& TagType : TagTypes)
		{
			Container.AddTag(TagType);
		}
		return Container;
	}

	/** One character per item, '1' when the item passed the filter and '0' when it was discarded. */
	FString DescribeKeptItems(const FEnvQueryInstance& Instance)
	{
		FString Kept;
		for (const FEnvQueryItem& Item : Instance.Items)
		{
			Kept.AppendChar(Item.IsValid() ? TEXT('1') : TEXT('0'));
		}
		return Kept;
	}

	/**
	 * Runs TagTest as a filter on one item per object of Items, with Owner as the querier.
	 * @return The kept items as DescribeKeptItems gives them, or an empty string when the instance could not be built.
	 */
	FString RunEntityTagsFilter(UObject& Owner, const UEnvQueryTest& TagTest, const TArray<UObject*>& Items)
	{
		FEnvQueryInstance Instance;
		if (!InitInstance(Instance, &Owner, UEnvQueryItemType_Entity::StaticClass(), Items))
		{
			return FString();
		}

		TagTest.RunTest(Instance);
		return DescribeKeptItems(Instance);
	}

	UEnvQueryTest_EntityTags* MakeEntityTagsFilter()
	{
		UEnvQueryTest_EntityTags* TagTest = NewObject<UEnvQueryTest_EntityTags>(GetTransientPackage(), NAME_None, RF_Transient);
		TagTest->TestPurpose = EEnvTestPurpose::Filter;
		TagTest->FilterType = EEnvTestFilterType::Match;
		return TagTest;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSEntityTagsAllAndAnyTest, "System.AI.EQS.Entity.Tests.EntityTags.AllAndAny", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSEntityTagsAllAndAnyTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	// Entity tags need a content scope
	const TSharedRef<verse::FContentScope> ContentScope = verse::MakeContentScope(World);
	const verse::FContentScopeGuard ContentScopeGuard(ContentScope);

	verse::entity* BikerEntity = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/false);
	verse::entity* CarEntity = SpawnEntity(World, FTransform(FVector(100.0, 0.0, 0.0)), /*bWithCollision=*/false);
	verse::entity* UntaggedEntity = SpawnEntity(World, FTransform(FVector(200.0, 0.0, 0.0)), /*bWithCollision=*/false);
	if (!BikerEntity || !CarEntity || !UntaggedEntity)
	{
		AddError(TEXT("Failed to spawn the test entities"));
		return false;
	}

	verse::tag* TagDucati = NewObject<verse::verse_tags_test_tag_vehicle_bike_ducati>();
	verse::tag* TagSaab = NewObject<verse::verse_tags_test_tag_vehicle_car_saab>();
	verse::tag* TagHuman = NewObject<verse::verse_tags_test_tag_animal_mammal_human>();
	if (!TagDucati || !TagSaab || !TagHuman)
	{
		AddError(TEXT("Failed to create the test tags"));
		return false;
	}

	FVerseTagKey TagKey;
	BikerEntity->AddTag(TagDucati, TagKey);
	BikerEntity->AddTag(TagHuman, TagKey);
	CarEntity->AddTag(TagSaab, TagKey);

	const FVerseTagTypeInfo BikeType(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
	const FVerseTagTypeInfo VehicleType(verse::verse_tags_test_tag_vehicle::StaticClass());
	const TArray<UObject*> Items = { BikerEntity, CarEntity, UntaggedEntity };

	UEnvQueryTest_EntityTags* TagTest = MakeEntityTagsFilter();

	TagTest->MatchMode = EEnvQueryEntityTagsMatch::All;
	TagTest->Tags = MakeTagContainer({ BikeType, TagHuman->GetTagTypeInfo() });
	TestEqual(TEXT("All {bike, Human} keeps only the Ducati and Human entity"), RunEntityTagsFilter(*BikerEntity, *TagTest, Items), FString(TEXT("100")));

	TagTest->MatchMode = EEnvQueryEntityTagsMatch::All;
	TagTest->Tags = MakeTagContainer({ BikeType, TagSaab->GetTagTypeInfo() });
	TestEqual(TEXT("All {bike, Saab} keeps no entity: none has both"), RunEntityTagsFilter(*BikerEntity, *TagTest, Items), FString(TEXT("000")));

	TagTest->MatchMode = EEnvQueryEntityTagsMatch::Any;
	TagTest->Tags = MakeTagContainer({ BikeType, TagSaab->GetTagTypeInfo() });
	TestEqual(TEXT("Any {bike, Saab} keeps the Ducati and the Saab entities"), RunEntityTagsFilter(*BikerEntity, *TagTest, Items), FString(TEXT("110")));

	TagTest->MatchMode = EEnvQueryEntityTagsMatch::Any;
	TagTest->Tags = MakeTagContainer({ VehicleType });
	TestEqual(TEXT("Any {vehicle} keeps the entities with a child tag of vehicle"), RunEntityTagsFilter(*BikerEntity, *TagTest, Items), FString(TEXT("110")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSEntityTagsEmptyInvalidAndGoneTest, "System.AI.EQS.Entity.Tests.EntityTags.EmptyInvalidAndGone", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSEntityTagsEmptyInvalidAndGoneTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	// Entity tags need a content scope
	const TSharedRef<verse::FContentScope> ContentScope = verse::MakeContentScope(World);
	const verse::FContentScopeGuard ContentScopeGuard(ContentScope);

	verse::entity* BikerEntity = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/false);
	verse::entity* CarEntity = SpawnEntity(World, FTransform(FVector(100.0, 0.0, 0.0)), /*bWithCollision=*/false);
	verse::entity* UntaggedEntity = SpawnEntity(World, FTransform(FVector(200.0, 0.0, 0.0)), /*bWithCollision=*/false);
	if (!BikerEntity || !CarEntity || !UntaggedEntity)
	{
		AddError(TEXT("Failed to spawn the test entities"));
		return false;
	}

	verse::tag* TagDucati = NewObject<verse::verse_tags_test_tag_vehicle_bike_ducati>();
	verse::tag* TagSaab = NewObject<verse::verse_tags_test_tag_vehicle_car_saab>();
	verse::tag* TagHuman = NewObject<verse::verse_tags_test_tag_animal_mammal_human>();
	if (!TagDucati || !TagSaab || !TagHuman)
	{
		AddError(TEXT("Failed to create the test tags"));
		return false;
	}

	FVerseTagKey TagKey;
	BikerEntity->AddTag(TagDucati, TagKey);
	BikerEntity->AddTag(TagHuman, TagKey);
	CarEntity->AddTag(TagSaab, TagKey);

	const TArray<UObject*> Items = { BikerEntity, CarEntity, UntaggedEntity };
	UEnvQueryTest_EntityTags* TagTest = MakeEntityTagsFilter();

	TagTest->Tags = FVerseTagTypeInfoContainer();
	TagTest->MatchMode = EEnvQueryEntityTagsMatch::All;
	TestEqual(TEXT("All with an empty container keeps every entity, untagged included"), RunEntityTagsFilter(*BikerEntity, *TagTest, Items), FString(TEXT("111")));
	TagTest->MatchMode = EEnvQueryEntityTagsMatch::Any;
	TestEqual(TEXT("Any with an empty container keeps no entity"), RunEntityTagsFilter(*BikerEntity, *TagTest, Items), FString(TEXT("000")));

	// A blank entry, as an authored container can hold, never matches
	const FVerseTagTypeInfo BlankType;
	TagTest->Tags = MakeTagContainer({ BlankType });
	TagTest->MatchMode = EEnvQueryEntityTagsMatch::All;
	TestEqual(TEXT("All {blank} keeps no entity"), RunEntityTagsFilter(*BikerEntity, *TagTest, Items), FString(TEXT("000")));
	TagTest->Tags = MakeTagContainer({ BlankType, TagHuman->GetTagTypeInfo() });
	TagTest->MatchMode = EEnvQueryEntityTagsMatch::Any;
	TestEqual(TEXT("Any {blank, Human} keeps the Human entity"), RunEntityTagsFilter(*BikerEntity, *TagTest, Items), FString(TEXT("100")));

	verse::simulation_entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (!RootEntity)
	{
		AddError(TEXT("The test world has no root simulation entity"));
		return false;
	}

	// Never added to the simulation, then marked as garbage: its items read as null, like those of a destroyed entity
	verse::entity* GoneEntity = NewObject<verse::entity>(RootEntity, NAME_None, RF_Transient);
	GoneEntity->MarkAsGarbage();
	TestNull(TEXT("A weak pointer to the gone entity reads as null"), FWeakObjectPtr(GoneEntity).Get());
	const TArray<UObject*> ItemsWithGone = { BikerEntity, GoneEntity };

	TagTest->Tags = MakeTagContainer({ TagHuman->GetTagTypeInfo() });
	TagTest->MatchMode = EEnvQueryEntityTagsMatch::All;
	TestEqual(TEXT("All {Human} discards the gone entity"), RunEntityTagsFilter(*BikerEntity, *TagTest, ItemsWithGone), FString(TEXT("10")));
	TagTest->MatchMode = EEnvQueryEntityTagsMatch::Any;
	TestEqual(TEXT("Any {Human} discards the gone entity"), RunEntityTagsFilter(*BikerEntity, *TagTest, ItemsWithGone), FString(TEXT("10")));

	TagTest->Tags = FVerseTagTypeInfoContainer();
	TagTest->MatchMode = EEnvQueryEntityTagsMatch::All;
	TestEqual(TEXT("All with an empty container keeps the gone entity, as an untagged one"), RunEntityTagsFilter(*BikerEntity, *TagTest, ItemsWithGone), FString(TEXT("11")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
