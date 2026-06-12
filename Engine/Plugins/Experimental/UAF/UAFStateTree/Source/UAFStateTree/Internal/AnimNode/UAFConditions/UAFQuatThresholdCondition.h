// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AnimNode/UAFConditions/UAFVariableConditionBase.h"
#include "BindableValue/UAFBindableTypes.h"

#include "UAFQuatThresholdCondition.generated.h"

namespace UE::UAF::StateTree
{

// Checks whether a bindable quaternion is within an angular tolerance of a compare value.
USTRUCT(MinimalAPI, DisplayName = "UAF Quat Threshold", meta = (Category = "Animation"))
struct FUAFQuatThresholdCondition : public FUAFVariableConditionBase
{
	GENERATED_BODY()

	FUAFQuatThresholdCondition() = default;

	bool TestCondition_Internal(FUAFAssetInstance* Instance) const;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;

#if WITH_EDITOR
	virtual EDataValidationResult Compile(UE::StateTree::ICompileNodeContext& CompileContext) override;

	virtual FText GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView,
		const IStateTreeBindingLookup& BindingLookup,
		EStateTreeNodeFormatting Formatting = EStateTreeNodeFormatting::Text) const override;
#endif

	UPROPERTY(EditAnywhere, Category = Default, meta = (RequireBinding))
	FBindableQuat Value;

	UPROPERTY(EditAnywhere, Category = Default)
	EUAFEqualityOperator Operator = EUAFEqualityOperator::Equal;

	UPROPERTY(EditAnywhere, Category = Default)
	FBindableQuat CompareValue;

	// Maximum angular difference in degrees.
	UPROPERTY(EditAnywhere, Category = Default, Meta = (ClampMin = "0.0"))
	double AngleToleranceDegrees = 1.0;
};

} // namespace UE::UAF::StateTree
