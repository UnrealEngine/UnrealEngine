// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/MetaHumanVerificationRuleCollection.h"

#include "Verification/MetaHumanVerificationReport.h"

#define LOCTEXT_NAMESPACE "MetaHumanVerificationRuleCollection"

void UMetaHumanVerificationRuleCollection::AddVerificationRule(UMetaHumanVerificationRuleBase* Rule)
{
	check(Rule);
	Rules.Add(Rule);
}

void UMetaHumanVerificationRuleCollection::ApplyAllRules(UObject* Target, UMetaHumanVerificationReport* OutReport) const
{
	check(Target);
	check(OutReport);
	OutReport->SetSubject(Target->GetName());
	for (const TObjectPtr<UMetaHumanVerificationRuleBase>& Rule : Rules)
	{
		Rule->Verify(Target, OutReport);
	}
}

#undef LOCTEXT_NAMESPACE
