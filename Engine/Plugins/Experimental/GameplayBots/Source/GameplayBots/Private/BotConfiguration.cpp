// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotConfiguration.h"
#include "BotBehavior.h"
#include "BotContextMatcher.h"
#include "BotDecisionPolicy.h"
#include "BotFeature.h"
#include "BotGameAdapter.h"
#include "BotService.h"
#include "Matchers/BotContextMatcher_GameMode.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#define LOCTEXT_NAMESPACE "BotConfiguration"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotConfiguration)

const FPrimaryAssetType UBotConfiguration::PrimaryAssetType(TEXT("BotConfiguration"));

UBotConfiguration::UBotConfiguration()
{
	Matcher = CreateDefaultSubobject<UBotContextMatcher_GameMode>(TEXT("Matcher"));
	DecisionPolicy = CreateDefaultSubobject<UBotDecisionPolicy_Priority>(TEXT("DecisionPolicy"));
}

bool UBotConfiguration::TryMatch(UBotComponent* Bot, UObject*& OutContext) const
{
	OutContext = nullptr;
	UClass* ResolvedContextClass = ContextClass.Get();
	return Matcher && ResolvedContextClass && Matcher->FindActiveContext(Bot, ResolvedContextClass, OutContext);
}

#if WITH_EDITOR
EDataValidationResult UBotConfiguration::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

	// Without an adapter of its own, the features come from another configuration's adapter at runtime
	if (!GameAdapter)
	{
		return Result;
	}

	const auto IsOffered = [this](const UClass* Required)
	{
		return GameAdapter->Features.ContainsByPredicate([Required](const UBotFeature* Offered) { return Offered && Offered->IsA(Required); });
	};
	const auto CheckRequired = [&](const FString& UserName, const TArray<TSubclassOf<UBotFeature>>& Required)
	{
		for (const TSubclassOf<UBotFeature>& RequiredClass : Required)
		{
			if (RequiredClass && !IsOffered(RequiredClass))
			{
				Context.AddError(FText::Format(LOCTEXT("MissingFeature", "{0} needs the {1} feature, which the game adapter doesn't have: it would never start."),
					FText::FromString(UserName), RequiredClass->GetDisplayNameText()));
				Result = EDataValidationResult::Invalid;
			}
		}
	};

	for (const UBotBehavior* Behavior : Behaviors)
	{
		if (!Behavior)
		{
			continue;
		}
		CheckRequired(Behavior->GetDisplayName(), Behavior->RequiredFeatures);
		for (const UBotService* Service : Behavior->Services)
		{
			if (Service)
			{
				CheckRequired(FString::Printf(TEXT("%s (on %s)"), *Service->GetClass()->GetDisplayNameText().ToString(), *Behavior->GetDisplayName()), Service->RequiredFeatures);
			}
		}
	}
	return Result;
}
#endif

FPrimaryAssetId UBotConfiguration::GetPrimaryAssetId() const
{
	// The package name: assets in different folders may share a short name
	return HasAnyFlags(RF_ClassDefaultObject) ? FPrimaryAssetId() : FPrimaryAssetId(PrimaryAssetType, GetPackage()->GetFName());
}

#undef LOCTEXT_NAMESPACE
