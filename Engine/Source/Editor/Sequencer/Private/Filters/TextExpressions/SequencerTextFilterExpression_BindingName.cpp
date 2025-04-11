// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerTextFilterExpression_BindingName.h"
#include "GameFramework/Actor.h"

using namespace UE::Sequencer;

#define LOCTEXT_NAMESPACE "SequencerTextFilterExpression_BindingName"

FSequencerTextFilterExpression_BindingName::FSequencerTextFilterExpression_BindingName(ISequencerTrackFilters& InFilterInterface)
	: FSequencerTextFilterExpressionContext(InFilterInterface)
{
}

TSet<FName> FSequencerTextFilterExpression_BindingName::GetKeys() const
{
	return { TEXT("BindingName") };
}

ESequencerTextFilterValueType FSequencerTextFilterExpression_BindingName::GetValueType() const
{
	return ESequencerTextFilterValueType::String;
}

FText FSequencerTextFilterExpression_BindingName::GetDescription() const
{
	return LOCTEXT("ExpressionDescription_BindingName", "Filter by track object binding name");
}

bool FSequencerTextFilterExpression_BindingName::TestComplexExpression(const FName& InKey
	, const FTextFilterString& InValue
	, const ETextFilterComparisonOperation InComparisonOperation
	, const ETextFilterTextComparisonMode InTextComparisonMode) const
{
	if (!FSequencerTextFilterExpressionContext::TestComplexExpression(InKey, InValue, InComparisonOperation, InTextComparisonMode))
	{
		return true;
	}

	UObject* const BoundObject = GetBoundObject();
	if (IsValid(BoundObject))
	{
		const AActor* const Actor = Cast<AActor>(BoundObject);
		if (IsValid(Actor))
		{
			const FString ActorLabel = Actor->GetActorLabel();
			const bool bPassed = TextFilterUtils::TestComplexExpression(ActorLabel, InValue, InComparisonOperation, InTextComparisonMode);
			return bPassed;
		}

		const FString ObjectName = BoundObject->GetName();
		const bool bPassed = TextFilterUtils::TestComplexExpression(ObjectName, InValue, InComparisonOperation, InTextComparisonMode);
		return bPassed;
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
