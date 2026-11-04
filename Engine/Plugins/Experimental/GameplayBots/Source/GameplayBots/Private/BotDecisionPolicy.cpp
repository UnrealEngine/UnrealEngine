// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotDecisionPolicy.h"
#include "BotBehavior.h"
#include "BotComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotDecisionPolicy)

TArray<UBotBehavior*> UBotDecisionPolicy::OrderBehaviors_Implementation(UBotComponent* Bot, const TArray<UBotBehavior*>& Candidates) const
{
	return Candidates;
}

TArray<UBotBehavior*> UBotDecisionPolicy_Priority::OrderBehaviors_Implementation(UBotComponent* Bot, const TArray<UBotBehavior*>& Candidates) const
{
	TArray<UBotBehavior*> Ordered = Candidates;
	Ordered.StableSort([Bot](const UBotBehavior& A, const UBotBehavior& B)
	{
		if (A.Priority != B.Priority)
		{
			return A.Priority > B.Priority;
		}
		return Bot->GetLastStartTime(&A) < Bot->GetLastStartTime(&B);
	});
	return Ordered;
}
