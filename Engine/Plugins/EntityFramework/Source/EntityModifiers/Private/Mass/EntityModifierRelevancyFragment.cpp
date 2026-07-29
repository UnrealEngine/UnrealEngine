// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/EntityModifierRelevancyFragment.h"
#include "IEntityModifierRelevancyTarget.h"

void FEntityModifierRelevancyFragment::RecordRelevancy(TNotNull<IEntityModifierRelevancyTarget*> InTarget)
{
	FTargetTracker& TargetTracker = Targets.FindOrAdd(Cast<UObject>(InTarget));
	TargetTracker.Generation = InTarget->GetGeneration();
}

void FEntityModifierRelevancyFragment::ClearRelevancy(TNotNull<IEntityModifierRelevancyTarget*> InTarget)
{
	Targets.Remove(Cast<UObject>(InTarget));
}

bool FEntityModifierRelevancyFragment::IsRelevant() const
{
	return Targets.Num() > 0;
}

void FEntityModifierRelevancyFragment::BumpTargetsGeneration()
{
	for (TPair<TObjectKey<UObject>, FTargetTracker>& TargetPair : Targets)
	{
		if (IEntityModifierRelevancyTarget* Target = Cast<IEntityModifierRelevancyTarget>(TargetPair.Key.ResolveObjectPtr()))
		{
			Target->BumpGeneration();
		}
	}
}