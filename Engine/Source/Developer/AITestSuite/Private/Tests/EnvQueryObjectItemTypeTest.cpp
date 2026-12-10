// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MockEnvQueryObjectItemType.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "AI/Navigation/NavigationTypes.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Object.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/Contexts/EnvQueryContext_Querier.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_OnCircle.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Actor.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Point.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_GameplayTags.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Overlap.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Trace.h"

// Coverage for UEnvQueryItemType_ObjectBase and the querier item type registry on UEnvQueryManager:
// EQS hooks that used to be actor-only now go through the item type, so non-actor objects can be
// items and queriers while actor behavior stays the same.

namespace UE::AITestSuite::EnvQueryObjectItems
{
	constexpr int32 WeakPtrSize = static_cast<int32>(sizeof(FWeakObjectPtr));
}

struct FAITest_EnvQueryObjectItems : public FAITestBase
{
	TArray<TWeakObjectPtr<AActor>> SpawnedActors;

	virtual bool SetUp() override
	{
		UMockEnvQueryItemType_Object::ResetRecordedCalls();
		return true;
	}

	virtual void TearDown() override
	{
		UEnvQueryManager::UnregisterQuerierItemType(UMockEnvQueryObject::StaticClass());
		UEnvQueryManager::UnregisterQuerierItemType(UMockEnvQueryObjectChild::StaticClass());
		UMockEnvQueryItemType_Object::ResetRecordedCalls();

		for (const TWeakObjectPtr<AActor>& WeakActor : SpawnedActors)
		{
			if (AActor* Actor = WeakActor.Get())
			{
				Actor->Destroy();
			}
		}
		SpawnedActors.Reset();

		FAITestBase::TearDown();
	}

	AActor* SpawnTestActor()
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient;
		AActor* Actor = GetWorld().SpawnActor<AActor>(SpawnParameters);
		SpawnedActors.Add(Actor);
		return Actor;
	}

	/** Builds an instance holding one item per object, ready to run a test on. */
	static void InitInstance(FEnvQueryInstance& Instance, UObject* Owner, TSubclassOf<UEnvQueryItemType> ItemType, const TArray<UObject*>& ItemObjects)
	{
		Instance.Owner = Owner;
		Instance.ItemType = ItemType;
		using UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize;
		Instance.ValueSize = static_cast<uint16>(WeakPtrSize);
		Instance.RawData.SetNumZeroed(WeakPtrSize * ItemObjects.Num());
		for (int32 ItemIndex = 0; ItemIndex < ItemObjects.Num(); ItemIndex++)
		{
			const int32 DataOffset = ItemIndex * WeakPtrSize;
			*reinterpret_cast<FWeakObjectPtr*>(Instance.RawData.GetData() + DataOffset) = ItemObjects[ItemIndex];
			Instance.Items.Add(FEnvQueryItem(DataOffset));
			Instance.ItemDetails.Add(FEnvQueryItemDetails(/*NumTests=*/1, ItemIndex));
		}
		Instance.NumValidItems = ItemObjects.Num();
		Instance.CurrentTest = 0;

		Instance.ItemTypeVectorCDO = ItemType->GetDefaultObject<UEnvQueryItemType_VectorBase>();
		Instance.ItemTypeActorCDO = ItemType->IsChildOf(UEnvQueryItemType_ActorBase::StaticClass()) ? ItemType->GetDefaultObject<UEnvQueryItemType_ActorBase>() : nullptr;
		Instance.ItemTypeObjectCDO = ItemType->GetDefaultObject<UEnvQueryItemType_ObjectBase>();
	}

	/** Fills the instance context cache so PrepareContext needs no world or query manager. */
	static void CacheContext(FEnvQueryInstance& Instance, UClass* ContextClass, TSubclassOf<UEnvQueryItemType> ValueType, const TArray<UObject*>& Objects)
	{
		FEnvQueryContextData ContextData;
		ContextData.ValueType = ValueType;
		ContextData.NumValues = Objects.Num();
		using UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize;
		ContextData.RawData.SetNumZeroed(WeakPtrSize * Objects.Num());
		for (int32 ValueIndex = 0; ValueIndex < Objects.Num(); ValueIndex++)
		{
			*reinterpret_cast<FWeakObjectPtr*>(ContextData.RawData.GetData() + ValueIndex * WeakPtrSize) = Objects[ValueIndex];
		}
		Instance.ContextCache.Add({ ContextClass, ContextData });
	}
};

//----------------------------------------------------------------------//
// Querier registry
//----------------------------------------------------------------------//
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", RegistryHierarchyLookup)
{
	AITEST_NULL("Null querier has no item type", UEnvQueryManager::FindQuerierItemType(nullptr));
	AITEST_TRUE("Actors use UEnvQueryItemType_Actor by default", UEnvQueryManager::FindQuerierItemType(GetDefault<AActor>()) == GetDefault<UEnvQueryItemType_Actor>());

	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();
	UMockEnvQueryObjectChild* ChildObject = NewAutoDestroyObject<UMockEnvQueryObjectChild>();
	AITEST_NULL("Unregistered object class has no item type", UEnvQueryManager::FindQuerierItemType(Object));

	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObject::StaticClass(), UMockEnvQueryItemType_Object::StaticClass());
	AITEST_TRUE("Registered class finds its item type", UEnvQueryManager::FindQuerierItemType(Object) == GetDefault<UMockEnvQueryItemType_Object>());
	AITEST_TRUE("Subclass of a registered class finds the item type", UEnvQueryManager::FindQuerierItemType(ChildObject) == GetDefault<UMockEnvQueryItemType_Object>());
	AITEST_NULL("Unrelated class still has no item type", UEnvQueryManager::FindQuerierItemType(GetTransientPackage()));
	AITEST_TRUE("Actors are not affected", UEnvQueryManager::FindQuerierItemType(GetDefault<AActor>()) == GetDefault<UEnvQueryItemType_Actor>());
	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", RegistryMostDerivedWins)
{
	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();
	UMockEnvQueryObjectChild* ChildObject = NewAutoDestroyObject<UMockEnvQueryObjectChild>();

	// Register the derived class first so the result cannot depend on registration order.
	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObjectChild::StaticClass(), UMockEnvQueryItemType_ObjectChild::StaticClass());
	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObject::StaticClass(), UMockEnvQueryItemType_Object::StaticClass());

	AITEST_TRUE("Most derived registration wins for the child", UEnvQueryManager::FindQuerierItemType(ChildObject) == GetDefault<UMockEnvQueryItemType_ObjectChild>());
	AITEST_TRUE("Base registration applies to the base", UEnvQueryManager::FindQuerierItemType(Object) == GetDefault<UMockEnvQueryItemType_Object>());
	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", RegistryReplaceAndUnregister)
{
	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();

	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObject::StaticClass(), UMockEnvQueryItemType_Object::StaticClass());
	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObject::StaticClass(), UMockEnvQueryItemType_ObjectChild::StaticClass());
	AITEST_TRUE("Registering a class again replaces its item type", UEnvQueryManager::FindQuerierItemType(Object) == GetDefault<UMockEnvQueryItemType_ObjectChild>());

	UEnvQueryManager::UnregisterQuerierItemType(UMockEnvQueryObject::StaticClass());
	AITEST_NULL("Unregistered class has no item type", UEnvQueryManager::FindQuerierItemType(Object));
	AITEST_TRUE("Unregistering another class keeps the actor default", UEnvQueryManager::FindQuerierItemType(GetDefault<AActor>()) == GetDefault<UEnvQueryItemType_Actor>());
	return true;
}

//----------------------------------------------------------------------//
// Querier context
//----------------------------------------------------------------------//
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", QuerierContextActorOwner)
{
	AActor* Actor = SpawnTestActor();
	if (Actor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the querier actor"));
		return false;
	}

	FEnvQueryInstance Instance;
	Instance.Owner = Actor;
	FEnvQueryContextData ContextData;
	GetDefault<UEnvQueryContext_Querier>()->ProvideContext(Instance, ContextData);

	AITEST_TRUE("Actor querier context uses the actor item type", ContextData.ValueType == UEnvQueryItemType_Actor::StaticClass());
	AITEST_EQUAL("Actor querier context has one value", ContextData.NumValues, 1);
	AITEST_EQUAL("Actor querier context raw size", ContextData.RawData.Num(), UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize);
	AITEST_TRUE("Actor querier context holds the actor", UEnvQueryItemType_Actor::GetValue(ContextData.RawData.GetData()) == Actor);
	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", QuerierContextUnregisteredOwner)
{
	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();

	FEnvQueryInstance Instance;
	Instance.Owner = Object;
	FEnvQueryContextData ContextData;
	GetDefault<UEnvQueryContext_Querier>()->ProvideContext(Instance, ContextData);

	// Same result as before the registry existed: a single null actor.
	AITEST_TRUE("Fallback uses the actor item type", ContextData.ValueType == UEnvQueryItemType_Actor::StaticClass());
	AITEST_EQUAL("Fallback has one value", ContextData.NumValues, 1);
	AITEST_NULL("Fallback value is a null actor", UEnvQueryItemType_Actor::GetValue(ContextData.RawData.GetData()));
	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", QuerierContextRegisteredObjectOwner)
{
	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();
	Object->Location = FVector(10.0, 20.0, 30.0);
	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObject::StaticClass(), UMockEnvQueryItemType_Object::StaticClass());

	FEnvQueryInstance Instance;
	Instance.Owner = Object;
	FEnvQueryContextData ContextData;
	GetDefault<UEnvQueryContext_Querier>()->ProvideContext(Instance, ContextData);

	AITEST_TRUE("Registered owner uses its item type", ContextData.ValueType == UMockEnvQueryItemType_Object::StaticClass());
	AITEST_EQUAL("Registered owner context has one value", ContextData.NumValues, 1);
	AITEST_TRUE("Registered owner context holds the object", UMockEnvQueryItemType_Object::GetValue(ContextData.RawData.GetData()) == Object);
	AITEST_EQUAL("Context location comes from the object", GetDefault<UMockEnvQueryItemType_Object>()->GetItemLocation(ContextData.RawData.GetData()), Object->Location);
	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", QuerierContextEmptyObjectContextFallback)
{
	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();
	// This item type keeps the base SetObjectContext, which writes nothing.
	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObject::StaticClass(), UMockEnvQueryItemType_BaseObject::StaticClass());

	FEnvQueryInstance Instance;
	Instance.Owner = Object;
	FEnvQueryContextData ContextData;
	GetDefault<UEnvQueryContext_Querier>()->ProvideContext(Instance, ContextData);

	// Same result as an unregistered owner: a single null actor.
	AITEST_TRUE("Empty object context falls back to the actor item type", ContextData.ValueType == UEnvQueryItemType_Actor::StaticClass());
	AITEST_EQUAL("Fallback has one value", ContextData.NumValues, 1);
	AITEST_EQUAL("Fallback raw size", ContextData.RawData.Num(), UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize);
	AITEST_NULL("Fallback value is a null actor", UEnvQueryItemType_Actor::GetValue(ContextData.RawData.GetData()));
	return true;
}

//----------------------------------------------------------------------//
// Result accessors
//----------------------------------------------------------------------//
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", ResultObjectAccessors)
{
	AActor* Actor = SpawnTestActor();
	if (Actor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the item actor"));
		return false;
	}

	FEnvQueryResult ActorResult(EEnvQueryStatus::Success);
	ActorResult.ItemType = UEnvQueryItemType_Actor::StaticClass();
	ActorResult.RawData.SetNumZeroed(UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize * 2);
	UEnvQueryItemType_Actor::SetValue(ActorResult.RawData.GetData(), Actor);
	ActorResult.Items.Add(FEnvQueryItem(0));
	ActorResult.Items.Add(FEnvQueryItem(UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize));

	AITEST_TRUE("GetItemAsObject on an actor item returns the actor", ActorResult.GetItemAsObject(0) == Actor);
	AITEST_TRUE("GetItemAsObject matches GetItemAsActor", ActorResult.GetItemAsObject(0) == ActorResult.GetItemAsActor(0));
	AITEST_NULL("GetItemAsObject on an empty actor item is null", ActorResult.GetItemAsObject(1));
	AITEST_NULL("GetItemAsObject on an invalid index is null", ActorResult.GetItemAsObject(2));

	TArray<UObject*> AllObjects;
	ActorResult.GetAllAsObjects(AllObjects);
	AITEST_EQUAL("GetAllAsObjects keeps null items", AllObjects.Num(), 2);
	AITEST_TRUE("GetAllAsObjects first item", AllObjects[0] == Actor);
	AITEST_NULL("GetAllAsObjects second item", AllObjects[1]);

	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();
	FEnvQueryResult ObjectResult(EEnvQueryStatus::Success);
	ObjectResult.ItemType = UMockEnvQueryItemType_Object::StaticClass();
	ObjectResult.RawData.SetNumZeroed(UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize);
	UMockEnvQueryItemType_Object::SetValue(ObjectResult.RawData.GetData(), Object);
	ObjectResult.Items.Add(FEnvQueryItem(0));
	AITEST_TRUE("GetItemAsObject on a non-actor object item", ObjectResult.GetItemAsObject(0) == Object);
	AITEST_NULL("GetItemAsActor on a non-actor object item stays null", ObjectResult.GetItemAsActor(0));

	FEnvQueryResult PointResult(EEnvQueryStatus::Success);
	PointResult.ItemType = UEnvQueryItemType_Point::StaticClass();
	PointResult.RawData.SetNumZeroed(sizeof(FNavLocation));
	PointResult.Items.Add(FEnvQueryItem(0));
	AITEST_NULL("GetItemAsObject on a point item is null", PointResult.GetItemAsObject(0));
	TArray<UObject*> NoObjects;
	PointResult.GetAllAsObjects(NoObjects);
	AITEST_EQUAL("GetAllAsObjects on point items adds nothing", NoObjects.Num(), 0);
	return true;
}

//----------------------------------------------------------------------//
// GameplayTags test
//----------------------------------------------------------------------//

// Before the item type hooks, a destroyed item actor with bSearchComponentsForTags set made
// UEnvQueryTest_GameplayTags::RunTest call FindComponentByInterface on a null actor.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", GameplayTagsDestroyedItemActor)
{
	AActor* Actor = SpawnTestActor();
	if (Actor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the item actor"));
		return false;
	}

	UMockEnvQueryObject* Owner = NewAutoDestroyObject<UMockEnvQueryObject>();
	UEnvQueryTest_GameplayTags* Test = NewAutoDestroyObject<UEnvQueryTest_GameplayTags>();

	FBoolProperty* SearchComponentsProperty = FindFProperty<FBoolProperty>(UEnvQueryTest_GameplayTags::StaticClass(), TEXT("bSearchComponentsForTags"));
	if (SearchComponentsProperty == nullptr)
	{
		GetTestRunner().AddError(TEXT("bSearchComponentsForTags property not found"));
		return false;
	}
	SearchComponentsProperty->SetPropertyValue_InContainer(Test, true);

	FEnvQueryInstance Instance;
	InitInstance(Instance, Owner, UEnvQueryItemType_Actor::StaticClass(), { Actor });
	Actor->Destroy();
	AITEST_NULL("Destroyed item actor reads as null", Test->GetItemObject(Instance, 0));

	// Pass condition is first surviving the call.
	static_cast<UEnvQueryTest*>(Test)->RunTest(Instance);

	AITEST_TRUE("Item without a tag source is kept (bRejectIncompatibleItems is false)", Instance.Items[0].IsValid());
	AITEST_EQUAL("Item without a tag source gets the skipped score", Instance.ItemDetails[0].TestResults[0], UEnvQueryTypes::SkippedItemValue);
	return true;
}

//----------------------------------------------------------------------//
// Ignore list hooks
//----------------------------------------------------------------------//
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", AddContextToIgnoreList)
{
	UMockEnvQueryObject* FirstObject = NewAutoDestroyObject<UMockEnvQueryObject>();
	UMockEnvQueryObject* SecondObject = NewAutoDestroyObject<UMockEnvQueryObject>();

	FEnvQueryInstance ObjectInstance;
	CacheContext(ObjectInstance, UEnvQueryContext_Querier::StaticClass(), UMockEnvQueryItemType_Object::StaticClass(), { FirstObject, SecondObject });

	FCollisionQueryParams ObjectParams;
	ObjectInstance.AddContextToIgnoreList(UEnvQueryContext_Querier::StaticClass(), ObjectParams);
	AITEST_EQUAL("Ignore hook is called once per context object", UMockEnvQueryItemType_Object::IgnoreListObjects.Num(), 2);
	AITEST_TRUE("First context object is ignored", ObjectParams.GetIgnoredSourceObjects().Contains(FirstObject->GetUniqueID()));
	AITEST_TRUE("Second context object is ignored", ObjectParams.GetIgnoredSourceObjects().Contains(SecondObject->GetUniqueID()));

	TArray<UObject*> ContextObjects;
	AITEST_TRUE("PrepareContext reads object contexts", ObjectInstance.PrepareContext(UEnvQueryContext_Querier::StaticClass(), ContextObjects));
	AITEST_EQUAL("PrepareContext returns every context object", ContextObjects.Num(), 2);

	TArray<AActor*> ContextActors;
	AITEST_FALSE("PrepareContext for actors ignores non-actor object contexts", ObjectInstance.PrepareContext(UEnvQueryContext_Querier::StaticClass(), ContextActors));

	AActor* Actor = SpawnTestActor();
	if (Actor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the context actor"));
		return false;
	}

	FEnvQueryInstance ActorInstance;
	CacheContext(ActorInstance, UEnvQueryContext_Querier::StaticClass(), UEnvQueryItemType_Actor::StaticClass(), { Actor });

	// Actor contexts must give the same params as the former PrepareContext + AddIgnoredActors path.
	FCollisionQueryParams ActorParams;
	ActorInstance.AddContextToIgnoreList(UEnvQueryContext_Querier::StaticClass(), ActorParams);

	FCollisionQueryParams ExpectedParams;
	TArray<AActor*> ExpectedActors;
	AITEST_TRUE("PrepareContext still reads actor contexts", ActorInstance.PrepareContext(UEnvQueryContext_Querier::StaticClass(), ExpectedActors));
	ExpectedParams.AddIgnoredActors(ExpectedActors);
	AITEST_TRUE("Actor context ignore list matches the actor path", ActorParams.GetIgnoredSourceObjects() == ExpectedParams.GetIgnoredSourceObjects());
	AITEST_EQUAL("Actor context adds one ignored object", ActorParams.GetIgnoredSourceObjects().Num(), 1);
	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", TraceIgnoreHookPerItem)
{
	UMockEnvQueryObject* Querier = NewAutoDestroyObject<UMockEnvQueryObject>();
	Querier->Location = FVector(0.0, 0.0, 100000.0);

	TArray<UObject*> ItemObjects;
	for (int32 ItemIndex = 0; ItemIndex < 3; ItemIndex++)
	{
		UMockEnvQueryObject* ItemObject = NewAutoDestroyObject<UMockEnvQueryObject>();
		ItemObject->Location = FVector(100.0 * ItemIndex, 0.0, 100000.0);
		ItemObjects.Add(ItemObject);
	}

	UEnvQueryTest_Trace* Test = NewAutoDestroyObject<UEnvQueryTest_Trace>();

	FEnvQueryInstance Instance;
	Instance.World = &GetWorld();
	InitInstance(Instance, Querier, UMockEnvQueryItemType_Object::StaticClass(), ItemObjects);
	CacheContext(Instance, UEnvQueryContext_Querier::StaticClass(), UMockEnvQueryItemType_Object::StaticClass(), { Querier });

	static_cast<UEnvQueryTest*>(Test)->RunTest(Instance);

	// One call for the querier context, then one per item, in item order.
	const TArray<const UObject*>& IgnoredObjects = UMockEnvQueryItemType_Object::IgnoreListObjects;
	AITEST_EQUAL("Ignore hook is called once for the context and once per item", IgnoredObjects.Num(), 1 + ItemObjects.Num());
	AITEST_TRUE("Context object is passed to the ignore hook first", IgnoredObjects[0] == Querier);
	for (int32 ItemIndex = 0; ItemIndex < ItemObjects.Num(); ItemIndex++)
	{
		AITEST_TRUE(FString::Printf(TEXT("Item %d object is passed to the ignore hook"), ItemIndex), IgnoredObjects[1 + ItemIndex] == ItemObjects[ItemIndex]);
	}
	return true;
}

//----------------------------------------------------------------------//
// OnCircle generator
//----------------------------------------------------------------------//

// The querier forward of an item type hook scales the circle radius unless it is normalized.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", OnCircleQuerierForwardIsNormalized)
{
	constexpr float Radius = 100.f;
	constexpr int32 NumPoints = 3;

	UEnvQueryGenerator_OnCircle* Generator = NewAutoDestroyObject<UEnvQueryGenerator_OnCircle>();
	Generator->CircleRadius.DefaultValue = Radius;
	Generator->PointOnCircleSpacingMethod = EEnvQueryPointSpacingMethod::ByNumberOfPoints;
	Generator->NumberOfPoints.DefaultValue = NumPoints;
	Generator->ArcAngle.DefaultValue = 90.f;
	Generator->bDefineArc = 1;
	// Without an end context the arc direction stays the querier facing.
	Generator->ArcDirection.DirMode = EEnvDirection::TwoPoints;
	Generator->ArcDirection.LineTo = nullptr;
	Generator->TraceData.TraceMode = EEnvQueryTrace::None;

	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObject::StaticClass(), UMockEnvQueryItemType_Object::StaticClass());

	// A non-unit forward, and a zero forward that must count as no facing.
	const TArray<FVector> QuerierForwards = { FVector(5.0, 0.0, 0.0), FVector::ZeroVector };
	for (const FVector& QuerierForward : QuerierForwards)
	{
		UMockEnvQueryObject* Querier = NewAutoDestroyObject<UMockEnvQueryObject>();
		Querier->Location = FVector(10.0, 20.0, 30.0);
		Querier->Forward = QuerierForward;

		FEnvQueryInstance Instance;
		Instance.Owner = Querier;
		Instance.World = &GetWorld();
		Instance.ItemType = UEnvQueryItemType_Point::StaticClass();
		Instance.ValueSize = static_cast<uint16>(sizeof(FNavLocation));
		Instance.Options.AddDefaulted();
		CacheContext(Instance, UEnvQueryContext_Querier::StaticClass(), UMockEnvQueryItemType_Object::StaticClass(), { Querier });

		Generator->GenerateItems(Instance);

		AITEST_EQUAL(FString::Printf(TEXT("Number of points for forward %s"), *QuerierForward.ToString()), Instance.Items.Num(), NumPoints);
		const UEnvQueryItemType_Point* PointItemType = GetDefault<UEnvQueryItemType_Point>();
		for (const FEnvQueryItem& Item : Instance.Items)
		{
			const FVector Point = PointItemType->GetItemLocation(Instance.RawData.GetData() + Item.DataOffset);
			AITEST_TRUE(FString::Printf(TEXT("Point %s is at the circle radius for forward %s"), *Point.ToString(), *QuerierForward.ToString()),
				FMath::IsNearlyEqual(FVector::Dist(Point, Querier->Location), static_cast<double>(Radius), 0.1));
		}
	}
	return true;
}

//----------------------------------------------------------------------//
// Navigation data override
//----------------------------------------------------------------------//

// A navigation data candidate in the override context wins over the querier item type hook, wherever it is in
// the context. Class default objects stand in for navigation data, so no navigation system is needed in the world.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", NavDataOverrideOrdering)
{
	AActor* NonNavActor = SpawnTestActor();
	if (NonNavActor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the context actor"));
		return false;
	}

	// AITestSuite does not link NavigationSystem, so its classes are found by path instead of StaticClass.
	const UClass* AbstractNavDataClass = FindObject<UClass>(nullptr, TEXT("/Script/NavigationSystem.AbstractNavData"));
	const UClass* NavigationDataClass = FindObject<UClass>(nullptr, TEXT("/Script/NavigationSystem.NavigationData"));
	const UClass* NavigationSystemClass = FindObject<UClass>(nullptr, TEXT("/Script/NavigationSystem.NavigationSystemV1"));
	if (AbstractNavDataClass == nullptr || NavigationDataClass == nullptr || NavigationSystemClass == nullptr
		|| !AbstractNavDataClass->IsChildOf(NavigationDataClass))
	{
		GetTestRunner().AddError(TEXT("Missing navigation classes"));
		return false;
	}

	ANavigationData* ContextNavData = static_cast<ANavigationData*>(AbstractNavDataClass->GetDefaultObject());
	const ANavigationData* HookNavData = static_cast<const ANavigationData*>(NavigationDataClass->GetDefaultObject());
	const UNavigationSystemV1* NavSys = static_cast<const UNavigationSystemV1*>(NavigationSystemClass->GetDefaultObject());
	if (ContextNavData == nullptr || HookNavData == nullptr || NavSys == nullptr)
	{
		GetTestRunner().AddError(TEXT("Missing navigation class default objects"));
		return false;
	}

	UMockEnvQueryObject* Querier = NewAutoDestroyObject<UMockEnvQueryObject>();
	UEnvQueryManager::RegisterQuerierItemType(UMockEnvQueryObject::StaticClass(), UMockEnvQueryItemType_Object::StaticClass());
	UMockEnvQueryItemType_Object::NavigationDataToReturn = HookNavData;

	{
		FEnvQueryInstance Instance;
		Instance.Owner = Querier;
		CacheContext(Instance, UEnvQueryContext_Querier::StaticClass(), UEnvQueryItemType_Actor::StaticClass(), { NonNavActor, ContextNavData });

		const ANavigationData* Result = FEQSHelpers::FindNavigationDataOverride(*NavSys, Instance, UEnvQueryContext_Querier::StaticClass());
		AITEST_TRUE("Navigation data after a non-navigation candidate wins over the hook", Result == ContextNavData);
		AITEST_EQUAL("Hook is not asked when the context holds navigation data", UMockEnvQueryItemType_Object::NumFindNavigationDataCalls, 0);
	}

	{
		FEnvQueryInstance Instance;
		Instance.Owner = Querier;
		CacheContext(Instance, UEnvQueryContext_Querier::StaticClass(), UEnvQueryItemType_Actor::StaticClass(), { NonNavActor });

		const ANavigationData* Result = FEQSHelpers::FindNavigationDataOverride(*NavSys, Instance, UEnvQueryContext_Querier::StaticClass());
		AITEST_TRUE("Without navigation data in the context, the hook result is used", Result == HookNavData);
		AITEST_EQUAL("Hook is asked once", UMockEnvQueryItemType_Object::NumFindNavigationDataCalls, 1);
	}

	{
		// Plain actors are not nav agents: same null result as before the item type hooks.
		FEnvQueryInstance Instance;
		Instance.Owner = NonNavActor;
		CacheContext(Instance, UEnvQueryContext_Querier::StaticClass(), UEnvQueryItemType_Actor::StaticClass(), { NonNavActor });

		const ANavigationData* Result = FEQSHelpers::FindNavigationDataOverride(*NavSys, Instance, UEnvQueryContext_Querier::StaticClass());
		AITEST_NULL("Actor querier that is not a nav agent gets no override", Result);
	}
	return true;
}

//----------------------------------------------------------------------//
// Blackboard
//----------------------------------------------------------------------//
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", BlackboardObjectClass)
{
	AActor* Actor = SpawnTestActor();
	if (Actor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the blackboard owner"));
		return false;
	}

	const FName ObjectKeyName(TEXT("Object"));
	UBlackboardData* BlackboardData = NewAutoDestroyObject<UBlackboardData>();
	UBlackboardKeyType_Object* ObjectKeyType = NewObject<UBlackboardKeyType_Object>(BlackboardData);
	ObjectKeyType->BaseClass = UMockEnvQueryObject::StaticClass();
	FBlackboardEntry ObjectEntry;
	ObjectEntry.EntryName = ObjectKeyName;
	ObjectEntry.KeyType = ObjectKeyType;
	BlackboardData->Keys.Add(ObjectEntry);
	BlackboardData->UpdateParentKeys();

	UBlackboardComponent* Blackboard = NewObject<UBlackboardComponent>(Actor);
	if (Blackboard == nullptr || !Blackboard->InitializeBlackboard(*BlackboardData))
	{
		GetTestRunner().AddError(TEXT("Failed to initialize the blackboard"));
		return false;
	}

	FBlackboardKeySelector KeySelector;
	KeySelector.SelectedKeyName = ObjectKeyName;
	KeySelector.SelectedKeyType = UBlackboardKeyType_Object::StaticClass();
	KeySelector.ResolveSelectedKey(*BlackboardData);

	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();
	TArray<uint8> RawData;
	RawData.SetNumZeroed(UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize);
	UMockEnvQueryItemType_Object::SetValue(RawData.GetData(), Object);

	AITEST_NULL("Base item type has no blackboard object class", GetDefault<UMockEnvQueryItemType_BaseObject>()->GetBlackboardObjectClass());
	AITEST_FALSE("Base item type stores no object", GetDefault<UMockEnvQueryItemType_BaseObject>()->StoreInBlackboard(KeySelector, Blackboard, RawData.GetData()));
	AITEST_NULL("Object key stays empty after the base item type", Blackboard->GetValueAsObject(ObjectKeyName));

	AITEST_TRUE("Item type with a blackboard object class stores the object", GetDefault<UMockEnvQueryItemType_Object>()->StoreInBlackboard(KeySelector, Blackboard, RawData.GetData()));
	AITEST_TRUE("Object key holds the object", Blackboard->GetValueAsObject(ObjectKeyName) == Object);

	UMockEnvQueryObject* FilterOwner = NewAutoDestroyObject<UMockEnvQueryObject>();
	FBlackboardKeySelector BaseFilters;
	GetDefault<UMockEnvQueryItemType_BaseObject>()->AddBlackboardFilters(BaseFilters, FilterOwner);
	FBlackboardKeySelector MockFilters;
	GetDefault<UMockEnvQueryItemType_Object>()->AddBlackboardFilters(MockFilters, FilterOwner);

	const auto FindObjectFilter = [](const FBlackboardKeySelector& Filters) -> const UBlackboardKeyType_Object*
	{
		for (const UBlackboardKeyType* AllowedType : Filters.AllowedTypes)
		{
			if (const UBlackboardKeyType_Object* ObjectFilter = Cast<const UBlackboardKeyType_Object>(AllowedType))
			{
				return ObjectFilter;
			}
		}
		return nullptr;
	};

	AITEST_NULL("Base item type adds no object filter", FindObjectFilter(BaseFilters));
	const UBlackboardKeyType_Object* MockObjectFilter = FindObjectFilter(MockFilters);
	if (MockObjectFilter == nullptr)
	{
		GetTestRunner().AddError(TEXT("Item type with a blackboard object class adds no object filter"));
		return false;
	}
	AITEST_TRUE("Object filter uses the item type blackboard object class", MockObjectFilter->BaseClass == UMockEnvQueryObject::StaticClass());
	return true;
}

IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", BlackboardKeyClassCompatibility)
{
	AActor* Actor = SpawnTestActor();
	if (Actor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the blackboard owner"));
		return false;
	}

	const FName ActorKeyName(TEXT("ActorKey"));
	const FName PawnKeyName(TEXT("PawnKey"));
	UBlackboardData* BlackboardData = NewAutoDestroyObject<UBlackboardData>();
	const auto AddObjectKey = [BlackboardData](const FName KeyName, UClass* KeyClass)
	{
		UBlackboardKeyType_Object* KeyType = NewObject<UBlackboardKeyType_Object>(BlackboardData);
		KeyType->BaseClass = KeyClass;
		FBlackboardEntry Entry;
		Entry.EntryName = KeyName;
		Entry.KeyType = KeyType;
		BlackboardData->Keys.Add(Entry);
	};
	AddObjectKey(ActorKeyName, AActor::StaticClass());
	AddObjectKey(PawnKeyName, APawn::StaticClass());
	BlackboardData->UpdateParentKeys();

	UBlackboardComponent* Blackboard = NewObject<UBlackboardComponent>(Actor);
	if (Blackboard == nullptr || !Blackboard->InitializeBlackboard(*BlackboardData))
	{
		GetTestRunner().AddError(TEXT("Failed to initialize the blackboard"));
		return false;
	}

	const auto MakeSelector = [BlackboardData](const FName KeyName)
	{
		FBlackboardKeySelector KeySelector;
		KeySelector.SelectedKeyName = KeyName;
		KeySelector.SelectedKeyType = UBlackboardKeyType_Object::StaticClass();
		KeySelector.ResolveSelectedKey(*BlackboardData);
		return KeySelector;
	};
	FBlackboardKeySelector ActorKey = MakeSelector(ActorKeyName);
	FBlackboardKeySelector PawnKey = MakeSelector(PawnKeyName);

	UMockEnvQueryObject* Object = NewAutoDestroyObject<UMockEnvQueryObject>();
	TArray<uint8> ObjectRawData;
	ObjectRawData.SetNumZeroed(UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize);
	UMockEnvQueryItemType_Object::SetValue(ObjectRawData.GetData(), Object);

	AITEST_FALSE("Object item is not stored in an actor key", GetDefault<UMockEnvQueryItemType_Object>()->StoreInBlackboard(ActorKey, Blackboard, ObjectRawData.GetData()));
	AITEST_NULL("Actor key stays empty", Blackboard->GetValueAsObject(ActorKeyName));

	TArray<uint8> ActorRawData;
	ActorRawData.SetNumZeroed(UE::AITestSuite::EnvQueryObjectItems::WeakPtrSize);
	UEnvQueryItemType_Actor::SetValue(ActorRawData.GetData(), FWeakObjectPtr(Actor));

	AITEST_TRUE("Actor item is stored in an actor key", GetDefault<UEnvQueryItemType_Actor>()->StoreInBlackboard(ActorKey, Blackboard, ActorRawData.GetData()));
	AITEST_TRUE("Actor key holds the actor", Blackboard->GetValueAsObject(ActorKeyName) == Actor);

	// Same as before the object item base: a key narrower than the item class is still written.
	AITEST_TRUE("Actor item is stored in a pawn key", GetDefault<UEnvQueryItemType_Actor>()->StoreInBlackboard(PawnKey, Blackboard, ActorRawData.GetData()));
	AITEST_TRUE("Pawn key holds the actor", Blackboard->GetValueAsObject(PawnKeyName) == Actor);
	return true;
}


//----------------------------------------------------------------------//
// Actor parity
//----------------------------------------------------------------------//

// The old Overlap test ignored the querier context actors and then the item actor. The ignore set is built by
// UEnvQueryTest_Overlap::RunTest in a local it does not expose, so the same sequence is rebuilt from the item type
// hooks and compared with the old actor calls, then RunTest is run on the same items.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", OverlapIgnoredSetActorItems)
{
	AActor* Querier = SpawnTestActor();
	AActor* SecondContextActor = SpawnTestActor();
	AActor* ItemActor = SpawnTestActor();
	if (Querier == nullptr || SecondContextActor == nullptr || ItemActor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the actors"));
		return false;
	}

	FEnvQueryInstance Instance;
	Instance.World = &GetWorld();
	InitInstance(Instance, Querier, UEnvQueryItemType_Actor::StaticClass(), { ItemActor });
	CacheContext(Instance, UEnvQueryContext_Querier::StaticClass(), UEnvQueryItemType_Actor::StaticClass(), { Querier, SecondContextActor });
	if (Instance.ItemTypeObjectCDO == nullptr)
	{
		GetTestRunner().AddError(TEXT("Actor item type has no object item type CDO"));
		return false;
	}

	// New path, as in UEnvQueryTest_Overlap::RunTest.
	FCollisionQueryParams ContextParams;
	Instance.AddContextToIgnoreList(UEnvQueryContext_Querier::StaticClass(), ContextParams);
	FCollisionQueryParams ItemParams(ContextParams);
	const UObject* ItemObject = Instance.ItemTypeObjectCDO->GetItemObject(Instance.RawData.GetData() + Instance.Items[0].DataOffset);
	if (ItemObject == nullptr)
	{
		GetTestRunner().AddError(TEXT("Item object is null"));
		return false;
	}
	Instance.ItemTypeObjectCDO->AddObjectToIgnoreList(*ItemObject, ItemParams);

	// Old path: context actors, then the item actor.
	FCollisionQueryParams OldContextParams;
	TArray<AActor*> OldContextActors;
	AITEST_TRUE("Context actors are read", Instance.PrepareContext(UEnvQueryContext_Querier::StaticClass(), OldContextActors));
	OldContextParams.AddIgnoredActors(OldContextActors);
	FCollisionQueryParams OldItemParams(OldContextParams);
	OldItemParams.AddIgnoredActor(ItemActor);

	AITEST_TRUE("Context ignore set equals the old context actors", ContextParams.GetIgnoredSourceObjects() == OldContextParams.GetIgnoredSourceObjects());
	AITEST_EQUAL("Context ignore set holds the two context actors", ContextParams.GetIgnoredSourceObjects().Num(), 2);
	AITEST_TRUE("Item ignore set equals the old context actors plus the item actor", ItemParams.GetIgnoredSourceObjects() == OldItemParams.GetIgnoredSourceObjects());
	AITEST_EQUAL("Item ignore set holds three actors", ItemParams.GetIgnoredSourceObjects().Num(), 3);
	AITEST_TRUE("Item ignore set holds the item actor", ItemParams.GetIgnoredSourceObjects().Contains(ItemActor->GetUniqueID()));

	// The real test runs on the actor item without failing.
	UEnvQueryTest_Overlap* OverlapTest = NewAutoDestroyObject<UEnvQueryTest_Overlap>();
	static_cast<UEnvQueryTest*>(OverlapTest)->RunTest(Instance);

	// A point item has no object, so it adds no ignore: the set stays the context set.
	FEnvQueryInstance PointInstance;
	PointInstance.World = &GetWorld();
	PointInstance.Owner = Querier;
	PointInstance.ItemType = UEnvQueryItemType_Point::StaticClass();
	PointInstance.ValueSize = static_cast<uint16>(sizeof(FNavLocation));
	PointInstance.RawData.SetNumZeroed(sizeof(FNavLocation));
	PointInstance.Items.Add(FEnvQueryItem(0));
	PointInstance.ItemDetails.Add(FEnvQueryItemDetails(/*NumTests=*/1, 0));
	PointInstance.NumValidItems = 1;
	PointInstance.CurrentTest = 0;
	PointInstance.ItemTypeVectorCDO = GetMutableDefault<UEnvQueryItemType_Point>();
	AITEST_NULL("Point item type has no object item type CDO", PointInstance.ItemTypeObjectCDO.Get());
	CacheContext(PointInstance, UEnvQueryContext_Querier::StaticClass(), UEnvQueryItemType_Actor::StaticClass(), { Querier, SecondContextActor });

	FCollisionQueryParams PointContextParams;
	PointInstance.AddContextToIgnoreList(UEnvQueryContext_Querier::StaticClass(), PointContextParams);
	AITEST_TRUE("Point item adds no ignore beyond the context", PointContextParams.GetIgnoredSourceObjects() == OldContextParams.GetIgnoredSourceObjects());

	static_cast<UEnvQueryTest*>(OverlapTest)->RunTest(PointInstance);
	return true;
}

// Actor queriers keep the exact old facing: GetActorForwardVector with no renormalization.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", OnCircleActorQuerierForwardExact)
{
	AActor* Querier = SpawnTestActor();
	AActor* SecondContextActor = SpawnTestActor();
	if (Querier == nullptr || SecondContextActor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the actors"));
		return false;
	}

	USceneComponent* Root = NewObject<USceneComponent>(Querier);
	if (Root == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to create the root component"));
		return false;
	}
	Querier->SetRootComponent(Root);
	Root->RegisterComponent();
	Querier->SetActorRotation(FRotator(10.0, 30.0, 0.0));
	const FVector ActorForward = Querier->GetActorForwardVector();
	AITEST_TRUE("Rotated actor forward is normalized", ActorForward.IsNormalized());

	const UEnvQueryItemType_ObjectBase* ActorItemType = UEnvQueryManager::FindQuerierItemType(Querier);
	if (ActorItemType == nullptr)
	{
		GetTestRunner().AddError(TEXT("Actor querier has no item type"));
		return false;
	}
	FVector HookForward = FVector::ZeroVector;
	AITEST_TRUE("Actor item type returns a forward", ActorItemType->GetObjectForward(*Querier, HookForward));
	AITEST_TRUE("Hook forward is bit-exact GetActorForwardVector", HookForward.X == ActorForward.X && HookForward.Y == ActorForward.Y && HookForward.Z == ActorForward.Z);

	constexpr float Radius = 100.f;
	constexpr int32 NumPoints = 3;
	constexpr float ArcAngle = 90.f;
	UEnvQueryGenerator_OnCircle* Generator = NewAutoDestroyObject<UEnvQueryGenerator_OnCircle>();
	Generator->CircleRadius.DefaultValue = Radius;
	Generator->PointOnCircleSpacingMethod = EEnvQueryPointSpacingMethod::ByNumberOfPoints;
	Generator->NumberOfPoints.DefaultValue = NumPoints;
	Generator->ArcAngle.DefaultValue = ArcAngle;
	Generator->bDefineArc = 1;
	Generator->ArcDirection.DirMode = EEnvDirection::TwoPoints;
	Generator->ArcDirection.LineTo = nullptr;
	Generator->TraceData.TraceMode = EEnvQueryTrace::None;

	FEnvQueryInstance Instance;
	Instance.Owner = Querier;
	Instance.World = &GetWorld();
	Instance.ItemType = UEnvQueryItemType_Point::StaticClass();
	Instance.ValueSize = static_cast<uint16>(sizeof(FNavLocation));
	Instance.Options.AddDefaulted();
	CacheContext(Instance, UEnvQueryContext_Querier::StaticClass(), UEnvQueryItemType_Actor::StaticClass(), { Querier });

	Generator->GenerateItems(Instance);
	AITEST_EQUAL("Number of points", Instance.Items.Num(), NumPoints);

	const FVector Center = Querier->GetActorLocation();
	const float AngleStep = ArcAngle / NumPoints;
	const FVector StartDirection = ActorForward.RotateAngleAxis(-ArcAngle / 2, FVector::UpVector) * Radius;
	const UEnvQueryItemType_Point* PointItemType = GetDefault<UEnvQueryItemType_Point>();
	for (int32 PointIndex = 0; PointIndex < Instance.Items.Num(); PointIndex++)
	{
		const FVector Point = PointItemType->GetItemLocation(Instance.RawData.GetData() + Instance.Items[PointIndex].DataOffset);
		const FVector Expected = Center + StartDirection.RotateAngleAxis(AngleStep * PointIndex, FVector::UpVector);
		AITEST_TRUE(FString::Printf(TEXT("Point %d %s equals the old actor facing result %s"), PointIndex, *Point.ToString(), *Expected.ToString()), Point.Equals(Expected, 1e-9));
	}

	// The circle ignores every context actor: same set as the old PrepareContext + AddIgnoredActors path.
	FEnvQueryInstance IgnoreInstance;
	CacheContext(IgnoreInstance, UEnvQueryContext_Querier::StaticClass(), UEnvQueryItemType_Actor::StaticClass(), { Querier, SecondContextActor });
	FEnvQueryContextData ContextData;
	AITEST_TRUE("Context data is prepared", IgnoreInstance.PrepareContext(UEnvQueryContext_Querier::StaticClass(), ContextData));
	const UEnvQueryItemType_ObjectBase* ContextItemType = ContextData.ValueType ? Cast<UEnvQueryItemType_ObjectBase>(ContextData.ValueType->GetDefaultObject()) : nullptr;
	if (ContextItemType == nullptr)
	{
		GetTestRunner().AddError(TEXT("Context item type is not an object item type"));
		return false;
	}
	FCollisionQueryParams HookParams;
	const uint8* RawData = ContextData.RawData.GetData();
	for (int32 ValueIndex = 0; ValueIndex < ContextData.NumValues; ValueIndex++)
	{
		if (const UObject* Object = ContextItemType->GetItemObject(RawData))
		{
			ContextItemType->AddObjectToIgnoreList(*Object, HookParams);
		}
		RawData += ContextItemType->GetValueSize();
	}
	FCollisionQueryParams OldParams;
	TArray<AActor*> OldActors;
	IgnoreInstance.PrepareContext(UEnvQueryContext_Querier::StaticClass(), OldActors);
	OldParams.AddIgnoredActors(OldActors);
	AITEST_EQUAL("Both context actors are ignored", HookParams.GetIgnoredSourceObjects().Num(), 2);
	AITEST_TRUE("Ignore list equals the old context actors", HookParams.GetIgnoredSourceObjects() == OldParams.GetIgnoredSourceObjects());
	return true;
}

// Tags test on an actor item without a tag source. AITestSuite does not link GameplayTags, so an actor that owns tags
// (or a component that does) cannot be built here: that comparison with SatisfiesTest is not covered by this test.
// The branch that stays reachable is the one for actors that have no IGameplayTagAssetInterface, with and without component search.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_EnvQueryObjectItems, "System.AI.EQS.Object items", GameplayTagsActorWithoutTagSource)
{
	AActor* Actor = SpawnTestActor();
	if (Actor == nullptr)
	{
		GetTestRunner().AddError(TEXT("Failed to spawn the item actor"));
		return false;
	}

	const UEnvQueryItemType_ObjectBase* ActorItemType = GetDefault<UEnvQueryItemType_Actor>();
	for (const bool bSearchComponents : { false, true })
	{
		FGameplayTagContainer OwnedTags;
		AITEST_FALSE(FString::Printf(TEXT("Actor without a tag source reports no tags (search components %d)"), bSearchComponents ? 1 : 0), ActorItemType->GetObjectGameplayTags(*Actor, bSearchComponents, OwnedTags));
	}

	FBoolProperty* SearchComponentsProperty = FindFProperty<FBoolProperty>(UEnvQueryTest_GameplayTags::StaticClass(), TEXT("bSearchComponentsForTags"));
	FBoolProperty* RejectProperty = FindFProperty<FBoolProperty>(UEnvQueryTest_GameplayTags::StaticClass(), TEXT("bRejectIncompatibleItems"));
	if (SearchComponentsProperty == nullptr || RejectProperty == nullptr)
	{
		GetTestRunner().AddError(TEXT("Gameplay tags test properties not found"));
		return false;
	}

	UMockEnvQueryObject* Owner = NewAutoDestroyObject<UMockEnvQueryObject>();
	for (const bool bSearchComponents : { false, true })
	{
		for (const bool bReject : { false, true })
		{
			UEnvQueryTest_GameplayTags* Test = NewAutoDestroyObject<UEnvQueryTest_GameplayTags>();
			SearchComponentsProperty->SetPropertyValue_InContainer(Test, bSearchComponents);
			RejectProperty->SetPropertyValue_InContainer(Test, bReject);

			FEnvQueryInstance Instance;
			InitInstance(Instance, Owner, UEnvQueryItemType_Actor::StaticClass(), { Actor });
			static_cast<UEnvQueryTest*>(Test)->RunTest(Instance);

			// Same as the old behavior: an actor without tags is rejected only when bRejectIncompatibleItems is set.
			AITEST_EQUAL(FString::Printf(TEXT("Item validity (search components %d, reject %d)"), bSearchComponents ? 1 : 0, bReject ? 1 : 0), Instance.Items[0].IsValid(), !bReject);
		}
	}
	return true;
}
