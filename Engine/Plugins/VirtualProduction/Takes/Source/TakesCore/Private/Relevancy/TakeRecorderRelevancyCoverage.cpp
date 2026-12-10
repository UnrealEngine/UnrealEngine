// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyCoverage.h"

#include "Containers/Array.h"
#include "Relevancy/TakeRecorderRelevancyEvaluator.h"
#include "UObject/Class.h"
#include "UObject/Object.h"

namespace UE::TakesCore
{

ETakeRecorderRelevancyCoverage GetCoverage(TConstArrayView<const UClass*> InCandidateClasses, TConstArrayView<const UClass*> InEvaluatorClasses)
{
	const UClass* const ObjectClass = UObject::StaticClass();
	const TConstArrayView<const UClass*> CandidateClasses = InCandidateClasses.IsEmpty() ? TConstArrayView<const UClass*>(&ObjectClass, 1) : InCandidateClasses;
	const TConstArrayView<const UClass*> EvaluatorClasses = InEvaluatorClasses.IsEmpty() ? TConstArrayView<const UClass*>(&ObjectClass, 1) : InEvaluatorClasses;

	bool bAllCovered = true;
	bool bAnyRelated = false;
	for (const UClass* CandidateClass : CandidateClasses)
	{
		bool bCovered = false;
		for (const UClass* EvaluatorClass : EvaluatorClasses)
		{
			if (!CandidateClass || !EvaluatorClass)
			{
				continue;
			}

			if (CandidateClass->IsChildOf(EvaluatorClass))
			{
				bCovered = true;
				bAnyRelated = true;
			}
			else if (EvaluatorClass->IsChildOf(CandidateClass))
			{
				bAnyRelated = true;
			}
		}

		if (!bCovered)
		{
			bAllCovered = false;
		}
	}

	if (bAllCovered)
	{
		return ETakeRecorderRelevancyCoverage::All;
	}

	return bAnyRelated ? ETakeRecorderRelevancyCoverage::Some : ETakeRecorderRelevancyCoverage::None;
}

void GetEvaluatorCandidateClasses(const UTakeRecorderRelevancyEvaluator& InEvaluator, TArray<const UClass*>& OutClasses)
{
	for (const TSubclassOf<UObject>& Class : InEvaluator.GetCandidateClasses())
	{
		if (const UClass* LoadedClass = Class.Get())
		{
			OutClasses.Add(LoadedClass);
		}
	}
}

} // namespace UE::TakesCore
