// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyEvaluator.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Engine/World.h"
#include "EngineDefines.h"
#include "Internationalization/Internationalization.h"
#include "Relevancy/TakeRecorderRelevancyBatch.h"
#include "Relevancy/TakeRecorderRelevancyCoverage.h"

#if UE_ENABLE_DEBUG_DRAWING
#include "ShowFlags.h"
#endif // UE_ENABLE_DEBUG_DRAWING

#include UE_INLINE_GENERATED_CPP_BY_NAME(TakeRecorderRelevancyEvaluator)

namespace UE::TakeRecorderRelevancyEvaluator
{

#if UE_ENABLE_DEBUG_DRAWING
static TCustomShowFlag<> RelevancyEvaluatorsShowFlag(UTakeRecorderRelevancyEvaluator::DebugShowFlagName, false, SFG_Developer, NSLOCTEXT("UnrealEd", "RelevancyEvaluatorsShowFlag", "Take Recorder Relevancy Evaluators"));
#endif // UE_ENABLE_DEBUG_DRAWING

} // namespace UE::TakeRecorderRelevancyEvaluator

TArray<TSubclassOf<UObject>> UTakeRecorderRelevancyEvaluator::GetCandidateClasses_Implementation() const
{
	return { UObject::StaticClass() };
}

bool UTakeRecorderRelevancyEvaluator::CanEvaluateAnyOf(TConstArrayView<const UClass*> InCandidateClasses) const
{
	TArray<const UClass*> EvaluatorClasses;
	UE::TakesCore::GetEvaluatorCandidateClasses(*this, EvaluatorClasses);
	return UE::TakesCore::GetCoverage(InCandidateClasses, EvaluatorClasses) != UE::TakesCore::ETakeRecorderRelevancyCoverage::None;
}

void UTakeRecorderRelevancyEvaluator::Evaluate(const FTakeRecorderRelevancyBatch& InBatch, TBitArray<>& InOutRelevant) const
{
	// The iterator only reads forward, so clearing the current bit does not disturb iteration.
	for (TConstSetBitIterator<> It(InOutRelevant); It; ++It)
	{
		const int32 Slot = It.GetIndex();
		const FTakeRecorderRelevancyContext Context{ .TargetObject = InBatch.Objects[Slot], .World = InBatch.World, .State = InBatch.State };
		if (!IsRelevant(Context))
		{
			InOutRelevant[Slot] = false;
		}
	}
}
