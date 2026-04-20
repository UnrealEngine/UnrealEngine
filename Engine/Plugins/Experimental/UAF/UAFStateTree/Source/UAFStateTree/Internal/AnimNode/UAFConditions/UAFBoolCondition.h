// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AnimNode/UAFConditions/UAFVariableConditionBase.h"
#include "BindableValue/UAFBindableTypes.h"

#include "UAFBoolCondition.generated.h"

namespace UE::UAF::StateTree
{

// Checks whether a bindable bool value is true (or false when inverted).
USTRUCT(MinimalAPI, DisplayName = "UAF Bool Condition")
struct FUAFBoolCondition : public FUAFVariableConditionBase
{
	GENERATED_BODY()

	FUAFBoolCondition() = default;

	bool TestCondition_Internal(FUAFAssetInstance* Instance) const;
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;

#if WITH_EDITOR
	virtual EDataValidationResult Compile(UE::StateTree::ICompileNodeContext& CompileContext) override;

	virtual FText GetDescription(const FGuid& ID, FStateTreeDataView InstanceDataView,
		const IStateTreeBindingLookup& BindingLookup,
		EStateTreeNodeFormatting Formatting = EStateTreeNodeFormatting::Text) const override;
#endif

	UPROPERTY(EditAnywhere, Category = Default, meta = (RequireBinding))
	FBindableBool Value;

	UPROPERTY(EditAnywhere, Category = Default)
	EUAFEqualityOperator Operator = EUAFEqualityOperator::Equal;
};

} // namespace UE::UAF::StateTree
