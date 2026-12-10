// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BehaviorTree/Composites/BTComposite_SimpleParallel.h"
#include "BehaviorTree/Tasks/BTTask_RunBehavior.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Point.h"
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

/**
 * A generator that hands its work to another thread, as the Mass generators do: it adds no items and reports itself
 * running async after each of its first NumAsyncCalls calls of GenerateItems.
 */
UCLASS(meta = (HiddenNode))
class UGameAIToolsTests_AsyncEnvQueryGenerator : public UEnvQueryGenerator
{
	GENERATED_BODY()

public:
	UGameAIToolsTests_AsyncEnvQueryGenerator(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get())
		: Super(ObjectInitializer)
	{
		ItemType = UEnvQueryItemType_Point::StaticClass();
		bCanRunAsync = true;
	}

	virtual void GenerateItems(FEnvQueryInstance& QueryInstance) const override
	{
		++NumGenerateCalls;
	}

	virtual bool IsCurrentlyRunningAsync() const override
	{
		return NumGenerateCalls > 0 && NumGenerateCalls <= NumAsyncCalls;
	}

	/** Shared by every instance, since a query instance runs a duplicate of its template's generator; reset by each test. */
	static inline int32 NumGenerateCalls = 0;
	static constexpr int32 NumAsyncCalls = 3;
};
