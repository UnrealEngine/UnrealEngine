// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/MetaHumanVerificationRuleCollection.h"

#include "MetaHumanAssetReport.h"

#include "Misc/RuntimeErrors.h"

#define LOCTEXT_NAMESPACE "MetaHumanVerificationRuleCollection"

void UMetaHumanVerificationRuleCollection::AddVerificationRule(UMetaHumanVerificationRuleBase* Rule)
{
	if (ensureAsRuntimeWarning(Rule))
	{
		Rules.Add(Rule);
	}
}

void UMetaHumanVerificationRuleCollection::ApplyAllRules(UObject* Target, UMetaHumanAssetReport* Report, const FMetaHumansVerificationOptions& Options) const
{
	if (ensureAsRuntimeWarning(Target) && ensureAsRuntimeWarning(Report))
	{
		Report->SetSubject(Target->GetName());
		for (const TObjectPtr<UMetaHumanVerificationRuleBase>& Rule : Rules)
		{
			Rule->Verify(Target, Report, Options);
		}
	}
}

#undef LOCTEXT_NAMESPACE
