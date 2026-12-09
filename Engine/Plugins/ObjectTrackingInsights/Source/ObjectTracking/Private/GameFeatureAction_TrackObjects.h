// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFeatureAction.h"
#include "GameFeaturesSubsystem.h"

#include "GameFeatureAction_TrackObjects.generated.h"

class AActor;

// Registration entry for an ActorClass' tracking in the trace channel ObjectTracking
USTRUCT()
struct FActorTrackingEntry
{
	GENERATED_BODY()

	// Track the position of Actors of this class and its subclasses.
	UPROPERTY(EditAnywhere, Category="Object Tracking", meta=(AllowAbstract="True"))
	TSoftClassPtr<AActor> ActorClass;

	// Free-form category shown in Insights
	UPROPERTY(EditAnywhere, Category="Object Tracking")
	FString Category;

	// Minimum distance an actor must move before a new position is recorded.
	UPROPERTY(EditAnywhere, Category="Object Tracking", meta=(UIMin="10", ClampMin="10", ForceUnits="cm"))
	float SamplingDistance = 100.0f;
};

/**
 * Game feature action that lists actor classes whose positions will be tracked in Insights's ObjectTracking channel
 */
UCLASS(meta=(DisplayName="Insights spatial tracking"))
class UGameFeatureAction_TrackObjects final : public UGameFeatureAction
{
	GENERATED_BODY()

public:
	//~ Begin UGameFeatureAction interface
	virtual void OnGameFeatureActivating(FGameFeatureActivatingContext& Context) override;
	virtual void OnGameFeatureDeactivating(FGameFeatureDeactivatingContext& Context) override;
	//~ End UGameFeatureAction interface

	/** Actor classes to track while this game feature is active. */
	UPROPERTY(EditAnywhere, Category="Object Tracking", meta=(TitleProperty="{ActorClass} ({Category})"))
	TArray<FActorTrackingEntry> ActorsToTrack;

private:

	// Handle to the rule set registered per activation context. The same action instance is activated/deactivated
	// once per context (e.g. multiple worlds), so a single handle would be overwritten by a later activation and
	// leak the earlier rule set. Keyed by context so each unregisters independently.
	TMap<FGameFeatureStateChangeContext, uint32> RuleSetHandles;
};
