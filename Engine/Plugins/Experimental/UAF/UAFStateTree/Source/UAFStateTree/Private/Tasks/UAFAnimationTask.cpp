// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tasks/UAFAnimationTask.h"

#include "StateTreeLinker.h"
#include "StateTreeExecutionContext.h"
#include "UAFStateTreeContext.h"
#include "Asset/UAFAnimGraphAssetData.h"
#include "Factory/AnimGraphFactory.h"
#include "Traits/BlendSpacePlayerTraitData.h"
#include "Traits/SequencePlayerTraitData.h"
#include "UAF/UAFAssetFactory.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAFStateTreeTransitionPayloads.h"

#define LOCTEXT_NAMESPACE "UAFAnimationTask"

bool FUAFAnimationTask::Link(FStateTreeLinker& Linker)
{
	Linker.LinkExternalData(UAFContextHandle);	
	return true;
}

namespace UE::UAF::StateTree::Private
{
	// Returns the state change count of Context's state tree instance.
	// The count goes up once per transition, after the transition exits its states.
	static uint16 GetStateChangeCount(const FStateTreeExecutionContext& Context)
	{
		return Context.GetInstanceData()->GetExecutionState()->StateChangeCount;
	}

	static UE::StateTree::FActiveFrameID GetFrameID(const FStateTreeExecutionContext& Context)
	{
		const FStateTreeExecutionFrame* Frame = Context.GetCurrentlyProcessedFrame();
		return Frame ? Frame->FrameID : UE::StateTree::FActiveFrameID();
	}
}

FUAFAnimationTaskRuntimeData* FUAFAnimationTask::GetRuntimeData(FStateTreeExecutionContext& Context) const
{
	return ExecutionRuntimeTemplateIndex.IsValid() ? &Context.GetExecutionRuntimeData(*this) : nullptr;
}

EStateTreeRunStatus FUAFAnimationTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	using namespace UE::UAF;

	if (FUAFAnimationTaskRuntimeData* RuntimeData = GetRuntimeData(Context))
	{
		if (Transition.ChangeType == EStateTreeStateChangeType::Changed)
		{
			// A re-entry that reactivates the state exits it and enters it again in the same transition and frame.
			// The state change count goes up once between the exit and the enter, and nowhere else.
			const uint16 StateChangeCount = UE::UAF::StateTree::Private::GetStateChangeCount(Context);
			const bool bIsReentry = static_cast<uint16>(RuntimeData->ExitStateChangeCount + 1) == StateChangeCount
				&& RuntimeData->ExitTargetState == Transition.TargetState
				&& RuntimeData->ExitFrameID == UE::UAF::StateTree::Private::GetFrameID(Context);
			RuntimeData->TimeInState = 0.0f;
			if (!bIsReentry)
			{
				RuntimeData->TimeIgnoringReentry = 0.0f;
			}
		}
		else if (Transition.ChangeType == EStateTreeStateChangeType::Sustained)
		{
			// The state tree calls a sustained enter only on the target of the transition and the states it reselects below it.
			// So the state stayed active and was entered again.
			RuntimeData->TimeInState = 0.0f;
		}
	}

	FUAFStateTreeContext& ExecContext = Context.GetExternalData(UAFContextHandle);

	if (!AnimNode.IsValid())
	{
		return EStateTreeRunStatus::Stopped;
	}

	// A blend payload on the transition that was taken overrides this task's default blend
	const FUAFTransitionDesc* Blend = StateTree::PickTransitionBlend(Transition, DefaultTransitionBlend);
	if (ExecContext.StartAnimation(AnimNode.Get().GetPtr(), Blend))
	{
		return EStateTreeRunStatus::Running;
	}

	return EStateTreeRunStatus::Stopped;
}

void FUAFAnimationTask::ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	if (Transition.ChangeType == EStateTreeStateChangeType::Changed)
	{
		if (FUAFAnimationTaskRuntimeData* RuntimeData = GetRuntimeData(Context))
		{
			RuntimeData->ExitStateChangeCount = UE::UAF::StateTree::Private::GetStateChangeCount(Context);
			RuntimeData->ExitTargetState = Transition.TargetState;
			RuntimeData->ExitFrameID = UE::UAF::StateTree::Private::GetFrameID(Context);
		}
	}
}

EStateTreeRunStatus FUAFAnimationTask::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const
{
	if (FUAFAnimationTaskRuntimeData* RuntimeData = GetRuntimeData(Context))
	{
		RuntimeData->TimeInState += DeltaTime;
		RuntimeData->TimeIgnoringReentry += DeltaTime;
	}
	return EStateTreeRunStatus::Running;
}

#if WITH_EDITOR

FText FUAFAnimationTask::GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView, const IStateTreeBindingLookup& BindingLookup, EStateTreeNodeFormatting Formatting) const
{
	if (AnimNode.IsValid())
	{
		if (const UE::UAF::IUAFAnimNodeDescHasAsset* HasAsset = AnimNode.Get()->FindInterface<UE::UAF::IUAFAnimNodeDescHasAsset>())
		{
			if (UObject* Asset = HasAsset->GetAsset())
			{
				return FText::FromString(Asset->GetName());
			}
		}
	}
	return LOCTEXT("UAF_Task_NoAsset", "UAF Animation");
}

void FUAFAnimationTask::GetObjectReferences(TArray<const UObject*>& OutReferencedObjects, FStateTreeDataView InstanceDataView) const
{
	if (InstanceDataView.IsValid())
	{
		if (AnimNode.IsValid())
		{
			if (const UE::UAF::IUAFAnimNodeDescHasAsset* HasAsset = AnimNode.Get()->FindInterface<UE::UAF::IUAFAnimNodeDescHasAsset>())
			{
				if (UObject* Asset = HasAsset->GetAsset())
				{
					OutReferencedObjects.Add(Asset);
				}
			}
		}
	}
}

#endif

#undef LOCTEXT_NAMESPACE
