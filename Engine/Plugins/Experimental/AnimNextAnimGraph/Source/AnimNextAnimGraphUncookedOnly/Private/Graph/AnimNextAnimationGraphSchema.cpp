// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/AnimNextAnimationGraphSchema.h"
#include "AnimGraphUncookedOnlyUtils.h"

bool UAnimNextAnimationGraphSchema::CanSetNodeTitle(URigVMController* InController, const URigVMNode* InNode) const
{
	if (InNode != nullptr)
	{
		if (UE::AnimNext::UncookedOnly::FAnimGraphUtils::IsTraitStackNode(InNode))
		{
			return true;
		}
	}
	return false;
}
