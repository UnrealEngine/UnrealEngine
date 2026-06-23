// Copyright Epic Games, Inc. All Rights Reserved.

#include "IEntityModifierEvaluateRelevancySource.h"
#include "Mass/EntityModifierEvaluateRelevancyFragment.h"
#include "Verse.Verse.gen.h"

void FEntityModifierEvaluateRelevancyFragment::RecordEvaluateRelevancy(TNotNull<IEntityModifierEvaluateRelevancySource*> InSource)
{
	FSourceTracker& SourceTracker = Sources.FindOrAdd(Cast<UObject>(InSource));
	SourceTracker.Generation = InSource->GetGeneration();
}
