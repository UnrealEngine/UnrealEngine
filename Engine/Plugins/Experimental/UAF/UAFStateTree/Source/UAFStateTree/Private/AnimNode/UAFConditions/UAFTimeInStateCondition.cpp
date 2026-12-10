// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNode/UAFConditions/UAFTimeInStateCondition.h"

#include "AnimNode/UAFConditions/UAFConditionHelpers.h"
#include "Conditions/StateTreeConditionHelpers.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeInstanceData.h"
#include "Tasks/UAFAnimationTask.h"

#if WITH_EDITOR
#include "StateTreeNodeDescriptionHelpers.h"
#endif

#define LOCTEXT_NAMESPACE "UAFStateTreeConditions"

namespace UE::UAF::StateTree
{

namespace Private
{
	// Returns the time of the first enabled UAF Animation task of State in Frame, or null if it has none.
	static const FUAFAnimationTaskRuntimeData* FindTaskRuntimeData(FStateTreeInstanceStorage& Storage, const FStateTreeExecutionFrame& Frame,
		FStateTreeStateHandle State)
	{
		const UStateTree& StateTree = *Frame.StateTree;
		const FCompactStateTreeState& CompactState = StateTree.GetStates()[State.Index];
		for (int32 TaskIndex = CompactState.TasksBegin; TaskIndex < CompactState.TasksBegin + CompactState.TasksNum; ++TaskIndex)
		{
			const FUAFAnimationTask* Task = StateTree.GetNode(TaskIndex).GetPtr<const FUAFAnimationTask>();
			if (Task && Task->bTaskEnabled && Task->ExecutionRuntimeTemplateIndex.IsValid())
			{
				const FStateTreeDataHandle Handle(EStateTreeDataSourceType::ExecutionRuntimeData, Task->ExecutionRuntimeTemplateIndex.Get());
				return UE::StateTree::InstanceData::GetDataView(Storage, nullptr, Frame, Handle).GetPtr<const FUAFAnimationTaskRuntimeData>();
			}
		}
		return nullptr;
	}
}

bool FUAFTimeInStateCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	FUAFAssetInstance* Instance = ConditionHelpers::GetVariablesOwner(Context, ContextHandle);

	double TimeInState = 0.0;
	if (const FStateTreeExecutionFrame* OwnerFrame = Context.GetCurrentlyProcessedFrame())
	{
		FStateTreeInstanceData& InstanceData = *Context.GetMutableInstanceData();
		const TConstArrayView<FStateTreeExecutionFrame> ActiveFrames = InstanceData.GetExecutionState()->ActiveFrames;
		// The frames after the owner's frame are the linked subtrees below its active path.
		int32 FrameIndex = ActiveFrames.IndexOfByPredicate([OwnerFrame](const FStateTreeExecutionFrame& Frame) { return &Frame == OwnerFrame; });
		const FStateTreeExecutionFrame* Frame = OwnerFrame;
		int32 StateIndex = OwnerFrame->ActiveStates.IndexOfReverse(Context.GetCurrentlyProcessedState());
		const FUAFAnimationTaskRuntimeData* RuntimeData = nullptr;
		while (Frame && StateIndex != INDEX_NONE && RuntimeData == nullptr)
		{
			for (; StateIndex < Frame->ActiveStates.Num() && RuntimeData == nullptr; ++StateIndex)
			{
				RuntimeData = Private::FindTaskRuntimeData(InstanceData.GetMutableStorage(), *Frame, Frame->ActiveStates[StateIndex]);
			}
			const bool bHasNextFrame = FrameIndex != INDEX_NONE && FrameIndex + 1 < ActiveFrames.Num();
			Frame = bHasNextFrame ? &ActiveFrames[++FrameIndex] : nullptr;
			StateIndex = 0;
		}
		if (RuntimeData)
		{
			TimeInState = bIgnoreReentry ? RuntimeData->TimeIgnoringReentry : RuntimeData->TimeInState;
		}
	}

	return TestCondition_Internal(Instance, TimeInState);
}

bool FUAFTimeInStateCondition::TestCondition_Internal(FUAFAssetInstance* Instance, double TimeInState) const
{
	const double Compare = CompareValue.GetValue(Instance);

	if (Tolerance > 0.0)
	{
		if (Operator == UE::StateTree::EComparisonOperator::Equal)
		{
			return FMath::Abs(TimeInState - Compare) <= Tolerance;
		}
		if (Operator == UE::StateTree::EComparisonOperator::NotEqual)
		{
			return FMath::Abs(TimeInState - Compare) > Tolerance;
		}
	}

	return UE::StateTree::Conditions::CompareNumbers(TimeInState, Compare, Operator);
}

#if WITH_EDITOR

EDataValidationResult FUAFTimeInStateCondition::Compile(UE::StateTree::ICompileNodeContext& CompileContext)
{
	return ConditionHelpers::ValidateRequireBindings(this, StaticStruct(), CompileContext);
}

FText FUAFTimeInStateCondition::GetDescription(const FGuid&, FStateTreeDataView,
	const IStateTreeBindingLookup&, EStateTreeNodeFormatting Formatting) const
{
	const FText LeftText = bIgnoreReentry
		? LOCTEXT("TimeInStateIgnoringReentry", "TimeInState (ignoring re-entry)")
		: LOCTEXT("TimeInState", "TimeInState");
	const FText RightText = ConditionHelpers::GetDoubleDisplayText(CompareValue, Formatting);
	const FText OperatorText = UE::StateTree::DescHelpers::GetOperatorText(Operator, Formatting);

	if (Tolerance > 0.0
		&& (Operator == UE::StateTree::EComparisonOperator::Equal
			|| Operator == UE::StateTree::EComparisonOperator::NotEqual))
	{
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = 1;
		Options.MaximumFractionalDigits = 3;
		const FText ToleranceText = FText::AsNumber(Tolerance, &Options);

		return FText::FormatNamed(
			LOCTEXT("FloatCompareTolerance", "{Left} {Op} {Right} +/- {Tol}"),
			TEXT("Left"), LeftText,
			TEXT("Op"), OperatorText,
			TEXT("Right"), RightText,
			TEXT("Tol"), ToleranceText);
	}

	return FText::FormatNamed(
		LOCTEXT("FloatCompare", "{Left} {Op} {Right}"),
		TEXT("Left"), LeftText,
		TEXT("Op"), OperatorText,
		TEXT("Right"), RightText);
}

#endif // WITH_EDITOR

} // namespace UE::UAF::StateTree

#undef LOCTEXT_NAMESPACE
