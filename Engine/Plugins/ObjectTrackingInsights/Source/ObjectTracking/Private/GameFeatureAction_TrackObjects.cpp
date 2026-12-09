// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameFeatureAction_TrackObjects.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameFeatureAction_TrackObjects)

#include "GameFeaturesSubsystem.h"
#include "ObjectTrackingTrace.h"

#if UE_TRACE_OBJECT_TRACKING_ENABLED
#include "ObjectTrackingActorTracker.h"
#endif

void UGameFeatureAction_TrackObjects::OnGameFeatureActivating(FGameFeatureActivatingContext& Context)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	TArray<ObjectTrackingRules::FResolvedRule> Rules;
	Rules.Reserve(ActorsToTrack.Num());
	for (const FActorTrackingEntry& Entry : ActorsToTrack)
	{
		if (Entry.ActorClass.IsNull())
		{
			continue;
		}

		ObjectTrackingRules::FResolvedRule& Rule = Rules.AddDefaulted_GetRef();
		Rule.ActorClass = Entry.ActorClass;
		Rule.Category = Entry.Category;
		Rule.SamplingDistance = Entry.SamplingDistance;
	}

	if (Rules.Num() > 0)
	{
		RuleSetHandles.Add(Context, ObjectTrackingRules::RegisterRuleSet(MoveTemp(Rules)));
	}
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
}

void UGameFeatureAction_TrackObjects::OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context)
{
#if UE_TRACE_OBJECT_TRACKING_ENABLED
	uint32 Handle = 0;
	if (RuleSetHandles.RemoveAndCopyValue(Context, Handle))
	{
		ObjectTrackingRules::UnregisterRuleSet(Handle);
	}
#endif // UE_TRACE_OBJECT_TRACKING_ENABLED
}
