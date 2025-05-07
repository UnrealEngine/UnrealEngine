// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verification/MetaHumanVerificationRuleCollection.h"

#include "MetaHumanAssetReport.h"

#include "EngineAnalytics.h"
#include "MetaHumanSDKEditor.h"
#include "Misc/RuntimeErrors.h"

#define LOCTEXT_NAMESPACE "MetaHumanVerificationRuleCollection"

void UMetaHumanVerificationRuleCollection::AddVerificationRule(UMetaHumanVerificationRuleBase* Rule)
{
	if (ensureAsRuntimeWarning(Rule))
	{
		Rules.Add(Rule);
	}
}

UMetaHumanAssetReport* UMetaHumanVerificationRuleCollection::ApplyAllRules(const UObject* Target, UMetaHumanAssetReport* Report, const FMetaHumansVerificationOptions& Options) const
{
	if (ensureAsRuntimeWarning(Target) && ensureAsRuntimeWarning(Report))
	{
		Report->SetSubject(Target->GetName());
		Report->SetVerbose(Options.bVerbose);
		Report->SetWarningsAsErrors(Options.bTreatWarningsAsErrors);
		for (const TObjectPtr<UMetaHumanVerificationRuleBase>& Rule : Rules)
		{
			Rule->Verify(Target, Report, Options);
		}

		UE::MetaHuman::AnalyticsEvent(TEXT("AssetGroupVerified"), {{TEXT("VerificationResult"), UEnum::GetDisplayValueAsText(Report->GetReportResult()).ToString()}});
	}

	return Report;
}

#undef LOCTEXT_NAMESPACE
