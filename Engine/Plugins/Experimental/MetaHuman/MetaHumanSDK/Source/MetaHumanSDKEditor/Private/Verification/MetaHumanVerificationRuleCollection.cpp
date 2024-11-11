// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/MetaHumanVerificationRuleCollection.h"

#include "Verification/MetaHumanVerificationReport.h"

#define LOCTEXT_NAMESPACE "MetaHumanVerification"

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
	OutReport->AddInfo(LOCTEXT("", "This is an info"));
	OutReport->AddWarning(LOCTEXT("", "This is a warning"));
	OutReport->AddError(LOCTEXT("", "This is an error"));
	for (const TObjectPtr<UMetaHumanVerificationRuleBase>& Rule : Rules)
	{
		Rule->Verify(Target, OutReport);
	}
}

#undef LOCTEXT_NAMESPACE
