// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_MoverToggleRootMotion.h"

#include "DefaultMovementSet/LayeredMoves/RootMotionAttributeLayeredMove.h"
#include "MoverComponent.h"
#include "Module/AnimNextModuleInstance.h"

FRigUnit_MoverToggleRootMotion_Execute()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FRigUnit_MoverToggleRootMotion_Execute);
	using namespace UE::UAF;

	if (!MoverComponent || !MoverComponent->HasBeenInitialized())
	{
		return;
	}

	TWeakObjectPtr<UMoverComponent> WeakMoverComponent = MoverComponent;
	auto MoverComponentTask = [bRootMotionEnabled, WeakMoverComponent]()
	{
		if (UMoverComponent* MoverComponent = WeakMoverComponent.Get())
		{
			if (bRootMotionEnabled)
			{
				MoverComponent->QueueLayeredMove(MakeShared<FLayeredMove_RootMotionAttribute>());
			}
			else
			{
				MoverComponent->CancelFeaturesWithTag(Mover_AnimRootMotion_MeshAttribute);
			}
		}
	};

	if (bToggleOnGameThread)
	{
		FAnimNextModuleInstance::RunTaskOnGameThread(MoverComponentTask);
	}
	else
	{
		MoverComponentTask();
	}
}
