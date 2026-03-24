// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/UToolsetRegistry.h"
#include "WorldConditionTools.generated.h"

struct FInstancedStruct;
struct FWorldConditionQueryDefinition;

/**
 * Toolset for inspecting WorldCondition queries.
 * Exposes human-readable descriptions of WorldCondition queries and individual conditions.
 */
UCLASS(Blueprintable)
class UWorldConditionTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Returns a human-readable description of a world condition query.
	 * @param QueryDefinition The query definition to describe.
	 * @return Text description of all conditions in the query.
	 */
	UFUNCTION(BlueprintCallable, Category = "WorldConditions")
	static FText GetQueryDescription(const FWorldConditionQueryDefinition& QueryDefinition);

	/**
	 * Returns a human-readable description of a single world condition.
	 * The condition must be passed as an FInstancedStruct containing an FWorldConditionBase-derived struct.
	 * @param Condition The instanced struct holding the world condition.
	 * @return Text description of the condition, or empty if invalid.
	 */
	UFUNCTION(BlueprintCallable, Category = "WorldConditions")
	static FText GetConditionDescription(const FInstancedStruct& Condition);
};
