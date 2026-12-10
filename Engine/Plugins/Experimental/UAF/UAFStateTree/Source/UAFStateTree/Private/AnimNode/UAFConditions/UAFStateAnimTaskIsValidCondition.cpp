// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNode/UAFConditions/UAFStateAnimTaskIsValidCondition.h"

#include "StateTree.h"
#include "StateTreeExecutionContext.h"
#include "Tasks/AnimNextStateTreeGraphInstanceTask.h"
#include "Tasks/UAFAnimationTask.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"

#define LOCTEXT_NAMESPACE "UAFStateTreeConditions"

namespace UE::UAF::StateTree
{

namespace Private
{
	// Whether the task is an enabled UAF anim task, and the anim node it would start: null for a Graph task playing a graph
	// asset, which plays something but is not ours to judge
	static bool GetTaskAnimNode(const FConstStructView TaskView, const FUAFAnimNodeDescEx*& OutAnimNode)
	{
		OutAnimNode = nullptr;
		if (const FUAFAnimationTask* AnimTask = TaskView.GetPtr<const FUAFAnimationTask>())
		{
			OutAnimNode = &AnimTask->AnimNode;
			return AnimTask->bTaskEnabled;
		}
		if (const FAnimNextStateTreeGraphInstanceTask* GraphTask = TaskView.GetPtr<const FAnimNextStateTreeGraphInstanceTask>())
		{
			OutAnimNode = GraphTask->NodeDesc.IsValid() ? &GraphTask->NodeDesc : nullptr;
			return GraphTask->bTaskEnabled;
		}
		return false;
	}

}

bool FUAFStateAnimTaskIsValidCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	const FStateTreeExecutionFrame* ProcessedFrame = Context.GetCurrentlyProcessedFrame();
	const UStateTree* StateTree = ProcessedFrame ? ProcessedFrame->StateTree.Get() : nullptr;
	const FCompactStateTreeState* ProcessedState = StateTree ? StateTree->GetStateFromHandle(Context.GetCurrentlyProcessedState()) : nullptr;
	if (ProcessedState == nullptr)
	{
		return bPassWithoutAnimTask;
	}

	const FUAFStateTreeContext& ExecContext = Context.GetExternalData(ContextHandle);
	bool bFoundAnimTask = false;
	for (int32 TaskIndex = ProcessedState->TasksBegin; TaskIndex < ProcessedState->TasksBegin + ProcessedState->TasksNum; ++TaskIndex)
	{
		const FUAFAnimNodeDescEx* AnimNode = nullptr;
		if (!Private::GetTaskAnimNode(StateTree->GetNode(TaskIndex), AnimNode))
		{
			continue;
		}
		bFoundAnimTask = true;
		if (AnimNode == nullptr)
		{
			continue;
		}

		bool bTaskCanPlay = AnimNode->IsValid();
		if (bTaskCanPlay)
		{
			bool bPrimeSupported = false;
			const bool bPrimedCanPlay = ExecContext.PrimeAnimNodeInstance(AnimNode->Get().GetPtr(), bPrimeSupported);
			bTaskCanPlay = !bPrimeSupported || bPrimedCanPlay;
		}
		if (!bTaskCanPlay)
		{
			return false;
		}
	}

	return bFoundAnimTask || bPassWithoutAnimTask;
}

#if WITH_EDITOR

FText FUAFStateAnimTaskIsValidCondition::GetDescription(const FGuid&, FStateTreeDataView, const IStateTreeBindingLookup&, EStateTreeNodeFormatting Formatting) const
{
	const bool bRich = Formatting == EStateTreeNodeFormatting::RichText;
	if (bPassWithoutAnimTask)
	{
		return bRich ? LOCTEXT("StateAnimTaskIsValidRich", "State Anim Task <s>Is Valid</>") : LOCTEXT("StateAnimTaskIsValid", "State Anim Task Is Valid");
	}
	return bRich ? LOCTEXT("StateAnimTaskIsValidRequiredRich", "State Anim Task <s>Is Valid</> <s>(task required)</>") : LOCTEXT("StateAnimTaskIsValidRequired", "State Anim Task Is Valid (task required)");
}

#endif // WITH_EDITOR

} // namespace UE::UAF::StateTree

#undef LOCTEXT_NAMESPACE
