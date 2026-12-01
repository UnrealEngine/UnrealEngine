// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHarness.h"

#include "AnimNode/UAFConditions/UAFTimeInStateCondition.h"
#include "Tasks/UAFAnimationTask.h"

namespace UE::UAF::StateTree::TimeInStateTests
{

using UE::StateTree::EComparisonOperator;

static FUAFTimeInStateCondition MakeCondition(EComparisonOperator Operator, double CompareValue, double Tolerance = 0.0)
{
	FUAFTimeInStateCondition Condition;
	Condition.Operator = Operator;
	Condition.CompareValue.SetConstantValue(CompareValue);
	Condition.Tolerance = Tolerance;
	return Condition;
}

} // namespace UE::UAF::StateTree::TimeInStateTests

TEST_CASE("FUAFTimeInStateCondition::Compares", "[UAFStateTree][unit][MustPass]")
{
	using namespace UE::UAF::StateTree;
	using namespace UE::UAF::StateTree::TimeInStateTests;

	CHECK(MakeCondition(EComparisonOperator::GreaterOrEqual, 0.5).TestCondition_Internal(nullptr, 0.5));
	CHECK_FALSE(MakeCondition(EComparisonOperator::GreaterOrEqual, 0.5).TestCondition_Internal(nullptr, 0.49));
	CHECK(MakeCondition(EComparisonOperator::Less, 0.5).TestCondition_Internal(nullptr, 0.0));
	CHECK(MakeCondition(EComparisonOperator::Equal, 1.0, 0.01).TestCondition_Internal(nullptr, 1.005));
	CHECK_FALSE(MakeCondition(EComparisonOperator::Equal, 1.0, 0.01).TestCondition_Internal(nullptr, 1.02));
	CHECK(MakeCondition(EComparisonOperator::NotEqual, 1.0, 0.01).TestCondition_Internal(nullptr, 1.02));
}

TEST_CASE("FUAFAnimationTask::KeepsTheTimeInItsExecutionRuntimeData", "[UAFStateTree][unit][MustPass]")
{
	// The time has to outlive the task's instance data, which a re-entry rebuilds.
	const TInstancedStruct<FUAFAnimationTask> Task = TInstancedStruct<FUAFAnimationTask>::Make();
	const FStateTreeNodeBase& Node = Task.Get();
	CHECK(Node.GetExecutionRuntimeDataType() == FUAFAnimationTaskRuntimeData::StaticStruct());
	CHECK(Task.Get().bShouldCallTick);
}
