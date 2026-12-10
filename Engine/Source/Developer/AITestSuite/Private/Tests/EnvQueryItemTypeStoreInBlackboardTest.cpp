// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "UObject/WeakObjectPtr.h"
#include "AI/Navigation/NavigationTypes.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Vector.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Object.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Point.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Actor.h"

// Regression coverage for UE-385543: UEnvQueryItemType_VectorBase/ActorBase::StoreInBlackboard
// dereferenced their Blackboard argument unconditionally, crashing any caller that passed null
// (e.g. a behavior tree running an EQS query without a blackboard). They must now fail soft.

struct FAITest_StoreInBlackboardNullSafety : public FAITestBase
{
};

// Vector item types store through UEnvQueryItemType_VectorBase::StoreInBlackboard.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_StoreInBlackboardNullSafety, "System.AI.EQS.StoreInBlackboard without blackboard", VectorItem)
{
	uint8 RawData[sizeof(FNavLocation)] = {};
	UEnvQueryItemType_Point::SetValue(RawData, FNavLocation(FVector(123.0, 456.0, 789.0)));

	FBlackboardKeySelector KeySelector;
	KeySelector.SelectedKeyType = UBlackboardKeyType_Vector::StaticClass();

	const bool bStored = GetDefault<UEnvQueryItemType_Point>()->StoreInBlackboard(KeySelector, /*Blackboard=*/nullptr, RawData);
	AITEST_FALSE("StoreInBlackboard returns false for a null blackboard (vector key)", bStored);
	return true;
}

// Actor item types store through UEnvQueryItemType_ActorBase::StoreInBlackboard, which dereferences
// the blackboard on its own object-key branch after calling Super - so it needs an independent guard.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_StoreInBlackboardNullSafety, "System.AI.EQS.StoreInBlackboard without blackboard", ActorItem)
{
	uint8 RawData[sizeof(FWeakObjectPtr)] = {};

	FBlackboardKeySelector KeySelector;
	KeySelector.SelectedKeyType = UBlackboardKeyType_Object::StaticClass();

	const bool bStored = GetDefault<UEnvQueryItemType_Actor>()->StoreInBlackboard(KeySelector, /*Blackboard=*/nullptr, RawData);
	AITEST_FALSE("StoreInBlackboard returns false for a null blackboard (object key)", bStored);
	return true;
}
