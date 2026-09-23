// Copyright Epic Games, Inc. All Rights Reserved.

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

#define LOCTEXT_NAMESPACE "UAFAnimationTask"

FUAFAnimationTask::FUAFAnimationTask()
{
}

bool FUAFAnimationTask::Link(FStateTreeLinker& Linker)
{
	Linker.LinkExternalData(UAFContextHandle);	
	return true;
}

EStateTreeRunStatus FUAFAnimationTask::EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const
{
	FUAFStateTreeContext& ExecContext = Context.GetExternalData(UAFContextHandle);
	
	if (AnimNode.IsValid() && ExecContext.StartAnimation(AnimNode.Get().GetPtr(), DefaultTransitionBlend.GetPtr()))
	{
		return EStateTreeRunStatus::Running;
	}

	return EStateTreeRunStatus::Stopped;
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
