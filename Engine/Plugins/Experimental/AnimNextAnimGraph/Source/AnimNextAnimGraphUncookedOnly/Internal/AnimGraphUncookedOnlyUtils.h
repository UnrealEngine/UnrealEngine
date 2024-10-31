// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class URigVMNode;
class URigVMController;

namespace UE::AnimNext::UncookedOnly
{

struct ANIMNEXTANIMGRAPHUNCOOKEDONLY_API FAnimGraphUtils
{
	/** Set up a simple animation graph */
	static void SetupAnimGraph(const FName EntryName, URigVMController* InController, bool bSetupUndoRedo = true);

	/** Check whether the supplied node is a trait stack */
	static bool IsTraitStackNode(URigVMNode* InModelNode);
};

}