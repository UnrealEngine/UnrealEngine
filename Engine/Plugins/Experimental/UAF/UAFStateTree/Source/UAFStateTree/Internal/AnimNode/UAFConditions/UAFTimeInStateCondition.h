// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimNode/UAFConditions/UAFVariableConditionBase.h"
#include "BindableValue/UAFBindableTypes.h"
#include "StateTreeTypes.h"

#include "UAFTimeInStateCondition.generated.h"

namespace UE::UAF::StateTree
{

/**
 * Compares the time a state has been active to a constant or bound value.
 * The time comes from the first UAF Animation task on the active path from the owning state, and is zero when none is active.
 */
USTRUCT(MinimalAPI, DisplayName = "Time In State", meta = (Category = "Animation"))
struct FUAFTimeInStateCondition : public FUAFVariableConditionBase
{
	GENERATED_BODY()

	FUAFTimeInStateCondition() = default;

	bool TestCondition_Internal(FUAFAssetInstance* Instance, double TimeInState) const;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;

#if WITH_EDITOR
	virtual EDataValidationResult Compile(UE::StateTree::ICompileNodeContext& CompileContext) override;

	virtual FText GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView,
		const IStateTreeBindingLookup& BindingLookup,
		EStateTreeNodeFormatting Formatting = EStateTreeNodeFormatting::Text) const override;
#endif

	UPROPERTY(EditAnywhere, Category = Default)
	UE::StateTree::EComparisonOperator Operator = UE::StateTree::EComparisonOperator::GreaterOrEqual;

	/** Seconds to compare against the time the state has been active. */
	UPROPERTY(EditAnywhere, Category = Default)
	FBindableDouble CompareValue = 0.25;

	/**
	 * Tolerance for equality checks.
	 * When > 0, Equal means |TimeInState - CompareValue| <= Tolerance.
	 */
	UPROPERTY(EditAnywhere, Category = Default, Meta = (ClampMin = "0.0"))
	double Tolerance = 0.001;

	/**
	 * Keeps counting when a transition enters the state again while it is active, or leaves it and enters it again.
	 * The time then restarts only when the state is entered from another state.
	 */
	UPROPERTY(EditAnywhere, Category = Default)
	bool bIgnoreReentry = false;
};

} // namespace UE::UAF::StateTree
