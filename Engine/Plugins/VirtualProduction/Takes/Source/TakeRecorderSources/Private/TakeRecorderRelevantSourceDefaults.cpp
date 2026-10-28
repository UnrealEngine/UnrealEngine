// Copyright Epic Games, Inc. All Rights Reserved.

#include "TakeRecorderRelevantSourceDefaults.h"

#if WITH_EDITOR
#include "UObject/UnrealType.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderRelevantSourceDefaults)

#if WITH_EDITOR
void UTakeRecorderRelevantSourceDefaults::PostEditChangeChainProperty(FPropertyChangedChainEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(InPropertyChangedEvent);

	for (TPair<FName, FTakeRecorderRelevancyRuleSetDefinition>& Entry : DefaultRuleSets)
	{
		for (FTakeRecorderRelevancyEvaluatorDefinition& EvaluatorDefinition : Entry.Value.Evaluators)
		{
			EvaluatorDefinition.SyncSettingsLayout();
		}
	}

	// Slider drags fire continuously, so only save once the change is committed.
	if (InPropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
	{
		TryUpdateDefaultConfigFile();
	}
}
#endif // WITH_EDITOR
