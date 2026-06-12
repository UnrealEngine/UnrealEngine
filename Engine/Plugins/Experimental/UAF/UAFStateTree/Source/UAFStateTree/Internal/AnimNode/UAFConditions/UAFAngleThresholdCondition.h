// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AnimNode/UAFConditions/UAFVariableConditionBase.h"
#include "BindableValue/UAFBindableTypes.h"

#include "UAFAngleThresholdCondition.generated.h"

namespace UE::UAF::StateTree
{

// Checks whether a bindable float angle is within a tolerance of a compare angle,
// with wrap-around awareness (359 and 1 in degrees are 2 apart, not 358).
USTRUCT(MinimalAPI, DisplayName = "UAF Angle Threshold", meta = (Category = "Animation"))
struct FUAFAngleThresholdCondition : public FUAFVariableConditionBase
{
	GENERATED_BODY()

	FUAFAngleThresholdCondition() = default;

	bool TestCondition_Internal(FUAFAssetInstance* Instance) const;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;

#if WITH_EDITOR
	virtual EDataValidationResult Compile(UE::StateTree::ICompileNodeContext& CompileContext) override;

	virtual FText GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView,
		const IStateTreeBindingLookup& BindingLookup,
		EStateTreeNodeFormatting Formatting = EStateTreeNodeFormatting::Text) const override;
#endif

	UPROPERTY(EditAnywhere, Category = Default, meta = (RequireBinding))
	FBindableFloat Value;

	UPROPERTY(EditAnywhere, Category = Default)
	EUAFEqualityOperator Operator = EUAFEqualityOperator::Equal;

	UPROPERTY(EditAnywhere, Category = Default)
	FBindableFloat CompareValue;

	// Maximum angular difference, in the unit selected by Unit.
	UPROPERTY(EditAnywhere, Category = Default, Meta = (ClampMin = "0.0"))
	float Tolerance = 1.0f;

	UPROPERTY(EditAnywhere, Category = Default)
	EUAFAngleUnit Unit = EUAFAngleUnit::Degrees;
};

} // namespace UE::UAF::StateTree
