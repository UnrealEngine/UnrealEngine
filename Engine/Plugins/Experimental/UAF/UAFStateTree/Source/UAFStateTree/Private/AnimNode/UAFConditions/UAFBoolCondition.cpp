// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/UAFConditions/UAFBoolCondition.h"

#include "AnimNode/UAFConditions/UAFConditionHelpers.h"
#include "StateTreeExecutionContext.h"

#if WITH_EDITOR
#include "StateTreeNodeDescriptionHelpers.h"
#endif

#define LOCTEXT_NAMESPACE "UAFStateTreeConditions"

namespace UE::UAF::StateTree
{

bool FUAFBoolCondition::TestCondition_Internal(FUAFAssetInstance* Instance) const
{
	const bool bResolved = Value.GetValue(Instance);
	return ConditionHelpers::ApplyEqualityOperator(Operator, bResolved);
}

bool FUAFBoolCondition::TestCondition(FStateTreeExecutionContext& Context) const
{
	return TestCondition_Internal(ConditionHelpers::GetVariablesOwner(Context, ContextHandle));
}

#if WITH_EDITOR

EDataValidationResult FUAFBoolCondition::Compile(UE::StateTree::ICompileNodeContext& CompileContext)
{
	return ConditionHelpers::ValidateRequireBindings(this, StaticStruct(), CompileContext);
}

FText FUAFBoolCondition::GetDescription(const FGuid&, FStateTreeDataView,
	const IStateTreeBindingLookup&, EStateTreeNodeFormatting Formatting) const
{
	const FText ValueText = ConditionHelpers::GetBoolDisplayText(Value, Formatting, /*bRequireBinding=*/ true);
	const FText BoolText = UE::StateTree::DescHelpers::GetBoolText(Operator == EUAFEqualityOperator::Equal, Formatting);

	const FText Format = (Formatting == EStateTreeNodeFormatting::RichText)
		? LOCTEXT("BoolConditionRich", "<s>Is</> {Value} {Bool}")
		: LOCTEXT("BoolCondition", "Is {Value} {Bool}");

	return FText::FormatNamed(Format,
		TEXT("Value"), ValueText,
		TEXT("Bool"), BoolText);
}

#endif // WITH_EDITOR

} // namespace UE::UAF::StateTree

#undef LOCTEXT_NAMESPACE
