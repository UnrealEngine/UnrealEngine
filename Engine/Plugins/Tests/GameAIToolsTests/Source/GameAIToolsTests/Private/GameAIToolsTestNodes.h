// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BehaviorTree/Composites/BTComposite_SimpleParallel.h"
#include "BehaviorTree/Tasks/BTTask_RunBehavior.h"
#include "GameAIToolsTestNodes.generated.h"

/** A Simple Parallel subclass: the editor's add menu gives it a plain composite graph node, not the two-pin one. */
UCLASS()
class UGameAIToolsTests_SimpleParallelSubclass : public UBTComposite_SimpleParallel
{
	GENERATED_BODY()
};

/** A Run Behavior subclass: the editor's add menu gives it a plain task graph node, not the subtree one. */
UCLASS()
class UGameAIToolsTests_RunBehaviorSubclass : public UBTTask_RunBehavior
{
	GENERATED_BODY()
};
