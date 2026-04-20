// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFConditions/UAFDistanceThresholdCondition.h"

#include "AnimNode/UAFConditions/UAFConditionHelpers.h"
#include "StateTreeExecutionContext.h"

#if WITH_EDITOR
#include "StateTreeNodeDescriptionHelpers.h"
#endif

#define LOCTEXT_NAMESPACE "UAFStateTreeConditions"

namespace UE::UAF::StateTree
{

bool FUAFDistanceThresholdCondition::TestCondition_Internal(FUAFAssetInstance* Instance) const
{
	const FVector Resolved = Value.GetValue(Instance);
	const FVector Compare = CompareValue.GetValue(Instance);
	const bool bNear = FVector::DistSquared(Resolved, Compare) <= FMath::Square(Tolerance);
	return ConditionHelpers::ApplyEqualityOperator(Operator, bNear);
}

bool FUAFDistanceThresholdCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	return TestCondition_Internal(ConditionHelpers::GetVariablesOwner(Context, ContextHandle));
}

#if WITH_EDITOR

EDataValidationResult FUAFDistanceThresholdCondition::Compile(UE::StateTree::ICompileNodeContext& CompileContext)
{
	return ConditionHelpers::ValidateRequireBindings(this, StaticStruct(), CompileContext);
}

FText FUAFDistanceThresholdCondition::GetDescription(const FGuid&, FStateTreeDataView,
	const IStateTreeBindingLookup&, EStateTreeNodeFormatting Formatting) const
{
	const FText ValueText = ConditionHelpers::GetBindableDisplayText(Value, Formatting, /*bRequireBinding=*/ true);
	const FText InvertText = UE::StateTree::DescHelpers::GetInvertText(Operator == EUAFEqualityOperator::NotEqual, Formatting);

	// Vector falls back to a compact numeric form; Quat/Transform lack a similarly
	// short formatter and fall back to the literal "target".
	FText CompareText = ConditionHelpers::GetBindableDisplayText(CompareValue, Formatting);
	if (CompareText.IsEmpty())
	{
		CompareText = CompareValue.GetConstantValue().ToCompactText();
	}

	const FText Format = (Formatting == EStateTreeNodeFormatting::RichText)
		? LOCTEXT("DistanceThresholdRich", "{EmptyOrNot}{Value} <s>within</> {Compare}")
		: LOCTEXT("DistanceThreshold", "{EmptyOrNot}{Value} within {Compare}");

	return FText::FormatNamed(Format,
		TEXT("EmptyOrNot"), InvertText,
		TEXT("Value"), ValueText,
		TEXT("Compare"), CompareText);
}

#endif // WITH_EDITOR

} // namespace UE::UAF::StateTree

#undef LOCTEXT_NAMESPACE
