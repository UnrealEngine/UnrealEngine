// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyRuleSetDefinition.h"

#include "Relevancy/TakeRecorderRelevancyEvaluator.h"
#include "Logging/LogMacros.h"
#include "Relevancy/TakeRecorderRelevancyEvaluatorSettings.h"
#include "TakesCoreLog.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderRelevancyRuleSetDefinition)

void FTakeRecorderRelevancyEvaluatorDefinition::SyncSettingsLayout()
{
	UE::TakesCore::SyncEvaluatorSettingsLayout(EvaluatorClass.LoadSynchronous(), Settings);
}

UTakeRecorderRelevancyEvaluator* FTakeRecorderRelevancyEvaluatorDefinition::CreateEvaluator(UObject* InOuter) const
{
	UClass* Class = EvaluatorClass.LoadSynchronous();
	if (!Class)
	{
		if (!EvaluatorClass.IsNull())
		{
			UE_LOGF(LogTakesCore, Warning, "Relevancy evaluator class '%ls' could not be loaded, so no evaluator was created from its definition.", *EvaluatorClass.ToString());
		}

		return nullptr;
	}

	// Takes the outer's propagated flags, as an instanced sub-object should, so edits to it can be undone.
	const EObjectFlags Flags = InOuter ? InOuter->GetMaskedFlags(RF_PropagateToSubObjects) : RF_NoFlags;
	UTakeRecorderRelevancyEvaluator* Evaluator = NewObject<UTakeRecorderRelevancyEvaluator>(InOuter, Class, NAME_None, Flags);
	if (Evaluator)
	{
		UE::TakesCore::ApplyEvaluatorSettings(Settings, *Evaluator, nullptr);
	}

	return Evaluator;
}
