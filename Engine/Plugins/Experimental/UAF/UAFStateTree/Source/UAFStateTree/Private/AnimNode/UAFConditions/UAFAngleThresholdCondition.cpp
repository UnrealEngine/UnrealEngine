// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFConditions/UAFAngleThresholdCondition.h"

#include "AnimNode/UAFConditions/UAFConditionHelpers.h"
#include "StateTreeExecutionContext.h"

#if WITH_EDITOR
#include "StateTreeNodeDescriptionHelpers.h"
#endif

#define LOCTEXT_NAMESPACE "UAFStateTreeConditions"

namespace UE::UAF::StateTree
{

bool FUAFAngleThresholdCondition::TestCondition_Internal(FUAFAssetInstance* Instance) const
{
	const float Resolved = Value.GetValue(Instance);
	const float Compare = CompareValue.GetValue(Instance);
	// FindDeltaAngle* returns the signed shortest-arc difference, handling wrap-around.
	const float Delta = (Unit == EUAFAngleUnit::Degrees)
		? FMath::FindDeltaAngleDegrees(Resolved, Compare)
		: FMath::FindDeltaAngleRadians(Resolved, Compare);
	const bool bWithin = FMath::Abs(Delta) <= Tolerance;
	return ConditionHelpers::ApplyEqualityOperator(Operator, bWithin);
}

bool FUAFAngleThresholdCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	return TestCondition_Internal(ConditionHelpers::GetVariablesOwner(Context, ContextHandle));
}

#if WITH_EDITOR

EDataValidationResult FUAFAngleThresholdCondition::Compile(UE::StateTree::ICompileNodeContext& CompileContext)
{
	return ConditionHelpers::ValidateRequireBindings(this, StaticStruct(), CompileContext);
}

FText FUAFAngleThresholdCondition::GetDescription(const FGuid&, FStateTreeDataView,
	const IStateTreeBindingLookup&, EStateTreeNodeFormatting Formatting) const
{
	const FText ValueText = ConditionHelpers::GetBindableDisplayText(Value, Formatting, /*bRequireBinding=*/ true);
	const FText InvertText = UE::StateTree::DescHelpers::GetInvertText(Operator == EUAFEqualityOperator::NotEqual, Formatting);

	FText CompareText = ConditionHelpers::GetBindableDisplayText(CompareValue, Formatting);
	if (CompareText.IsEmpty())
	{
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = 1;
		Options.MaximumFractionalDigits = 3;
		CompareText = FText::AsNumber(CompareValue.GetConstantValue(), &Options);
	}

	const FText Format = (Formatting == EStateTreeNodeFormatting::RichText)
		? LOCTEXT("AngleThresholdRich", "{EmptyOrNot}{Value} <s>within</> {Compare}")
		: LOCTEXT("AngleThreshold", "{EmptyOrNot}{Value} within {Compare}");

	return FText::FormatNamed(Format,
		TEXT("EmptyOrNot"), InvertText,
		TEXT("Value"), ValueText,
		TEXT("Compare"), CompareText);
}

#endif // WITH_EDITOR

} // namespace UE::UAF::StateTree

#undef LOCTEXT_NAMESPACE
