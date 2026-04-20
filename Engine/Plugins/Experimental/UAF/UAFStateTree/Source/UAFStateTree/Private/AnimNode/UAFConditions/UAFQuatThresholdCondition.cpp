// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFConditions/UAFQuatThresholdCondition.h"

#include "AnimNode/UAFConditions/UAFConditionHelpers.h"
#include "StateTreeExecutionContext.h"

#if WITH_EDITOR
#include "StateTreeNodeDescriptionHelpers.h"
#endif

#define LOCTEXT_NAMESPACE "UAFStateTreeConditions"

namespace UE::UAF::StateTree
{

bool FUAFQuatThresholdCondition::TestCondition_Internal(FUAFAssetInstance* Instance) const
{
	const FQuat Resolved = Value.GetValue(Instance);
	const FQuat Compare = CompareValue.GetValue(Instance);
	const double AngleRad = Resolved.AngularDistance(Compare);
	const bool bNear = AngleRad <= FMath::DegreesToRadians(AngleToleranceDegrees);
	return ConditionHelpers::ApplyEqualityOperator(Operator, bNear);
}

bool FUAFQuatThresholdCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	return TestCondition_Internal(ConditionHelpers::GetVariablesOwner(Context, ContextHandle));
}

#if WITH_EDITOR

EDataValidationResult FUAFQuatThresholdCondition::Compile(UE::StateTree::ICompileNodeContext& CompileContext)
{
	return ConditionHelpers::ValidateRequireBindings(this, StaticStruct(), CompileContext);
}

FText FUAFQuatThresholdCondition::GetDescription(const FGuid&, FStateTreeDataView,
	const IStateTreeBindingLookup&, EStateTreeNodeFormatting Formatting) const
{
	const FText ValueText = ConditionHelpers::GetBindableDisplayText(Value, Formatting, /*bRequireBinding=*/ true);
	const FText InvertText = UE::StateTree::DescHelpers::GetInvertText(Operator == EUAFEqualityOperator::NotEqual, Formatting);

	FText CompareText = ConditionHelpers::GetBindableDisplayText(CompareValue, Formatting);
	if (CompareText.IsEmpty())
	{
		CompareText = LOCTEXT("QuatThresholdTarget", "target");
	}

	const FText Format = (Formatting == EStateTreeNodeFormatting::RichText)
		? LOCTEXT("QuatThresholdRich", "{EmptyOrNot}{Value} <s>within</> {Compare}")
		: LOCTEXT("QuatThreshold", "{EmptyOrNot}{Value} within {Compare}");

	return FText::FormatNamed(Format,
		TEXT("EmptyOrNot"), InvertText,
		TEXT("Value"), ValueText,
		TEXT("Compare"), CompareText);
}

#endif // WITH_EDITOR

} // namespace UE::UAF::StateTree

#undef LOCTEXT_NAMESPACE
