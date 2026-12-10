// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MockAI.h"
#include "GameFramework/Actor.h"
#include "AI/Navigation/NavigationTypes.h"
#include "UObject/UnrealType.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Vector.h"
#include "BehaviorTree/Tasks/BTTask_RunEQSQuery.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Point.h"

// Regression coverage for UE-385543: UBTTask_RunEQSQuery::OnQueryFinished dereferenced a null
// UBlackboardComponent when a behavior tree ran an EQS query without a blackboard to store the
// result into. Reaching the crash needs the result key to carry a resolved type (Vector/Object)
// while the owner has no blackboard component - InvalidateResolvedKey() only clears the key ID, so
// a tree authored with a blackboard and then run without one keeps SelectedKeyType set.

struct FAITest_RunEQSQueryNullBlackboard : public FAITestBase
{
	UMockAI* MockAI = nullptr;
	UBTTask_RunEQSQuery* Task = nullptr;

	virtual bool SetUp() override
	{
		// An owner with a behavior tree component but deliberately no blackboard component.
		MockAI = NewAutoDestroyObject<UMockAI>();
		AITEST_NOT_NULL("MockAI", MockAI);
		AITEST_NOT_NULL("MockAI actor", MockAI->Actor.Get());
		MockAI->UseBrainComponent<UBehaviorTreeComponent>();

		UBehaviorTreeComponent* BTComp = MockAI->Actor->FindComponentByClass<UBehaviorTreeComponent>();
		AITEST_NOT_NULL("Behavior tree component discoverable on owner", BTComp);
		AITEST_NULL("Owner deliberately has no blackboard component", BTComp->GetBlackboardComponent());

		Task = NewAutoDestroyObject<UBTTask_RunEQSQuery>();
		AITEST_NOT_NULL("Task", Task);

		// BlackboardKey is protected, so reach it via reflection. The storing branch of
		// StoreInBlackboard only runs when SelectedKeyType matches a concrete key type.
		FStructProperty* KeyProperty = CastField<FStructProperty>(
			UBTTask_RunEQSQuery::StaticClass()->FindPropertyByName(TEXT("BlackboardKey")));
		AITEST_NOT_NULL("BlackboardKey property", KeyProperty);
		FBlackboardKeySelector* KeySelector = KeyProperty->ContainerPtrToValuePtr<FBlackboardKeySelector>(Task);
		KeySelector->SelectedKeyType = UBlackboardKeyType_Vector::StaticClass();

		return true;
	}

	TSharedPtr<FEnvQueryResult> MakeResult(const EEnvQueryStatus::Type Status) const
	{
		TSharedPtr<FEnvQueryResult> Result = MakeShared<FEnvQueryResult>(Status);
		Result->ItemType = UEnvQueryItemType_Point::StaticClass();
		Result->Owner = MockAI->Actor;
		return Result;
	}
};

// A successful query stores its first item into the (missing) blackboard. Before the fix this
// dereferenced a null UBlackboardComponent in UEnvQueryItemType_VectorBase::StoreInBlackboard.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_RunEQSQueryNullBlackboard, "System.AI.Behavior Trees.RunEQSQuery without blackboard", StorePath)
{
	TSharedPtr<FEnvQueryResult> Result = MakeResult(EEnvQueryStatus::Success);
	Result->RawData.SetNumZeroed(sizeof(FNavLocation));
	UEnvQueryItemType_Point::SetValue(Result->RawData.GetData(), FNavLocation(FVector(123.0, 456.0, 789.0)));
	Result->Items.Add(FEnvQueryItem(0));

	// Pass condition is simply surviving the call without crashing.
	Task->OnQueryFinished(Result);

	return true;
}

// A failed query with bUpdateBBOnFail clears the blackboard key. Before the fix this hit
// check(MyBlackboard) / MyBlackboard->ClearValue() on a null component.
IMPLEMENT_INSTANT_TEST_WITH_FIXTURE(FAITest_RunEQSQueryNullBlackboard, "System.AI.Behavior Trees.RunEQSQuery without blackboard", ClearPath)
{
	Task->bUpdateBBOnFail = true;

	TSharedPtr<FEnvQueryResult> Result = MakeResult(EEnvQueryStatus::Failed);
	Task->OnQueryFinished(Result);

	return true;
}
