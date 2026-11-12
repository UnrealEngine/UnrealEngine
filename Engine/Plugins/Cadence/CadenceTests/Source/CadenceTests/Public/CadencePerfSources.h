// Copyright Epic Games, Inc. All Rights Reserved.
// Synthetic load for the Cadence.Perf specs: tracked objects a client moves and is fed server states for, and remote players whose input a server ingests.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/EngineBaseTypes.h"
#include "UObject/Object.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "InputAction.h"
#include "CadencePerfSources.generated.h"

class UCadenceStateCacheSubsystem;
class UCadenceSubsystem;
class UWorld;

/** One synthetic tracked object: a pose the perf set integrates and the state cache captures, compares and rewinds. */
UCLASS(Transient, NotBlueprintable)
class CADENCETESTS_API UCadencePerfTrackedObject : public UObject
{
	GENERATED_BODY()

public:
	FVector Location = FVector::ZeroVector;
	FQuat Rotation = FQuat::Identity;
	FVector Velocity = FVector::ZeroVector;
};

namespace UE::Cadence::Tests
{
	/** N tracked objects on one client world moving along X at one speed, stepped by a pre-physics tick forward and by the predicted step in a replay. */
	class CADENCETESTS_API FPerfSourceSet
	{
	public:
		FPerfSourceSet() = default;
		~FPerfSourceSet();

		FPerfSourceSet(const FPerfSourceSet&) = delete;
		FPerfSourceSet& operator=(const FPerfSourceSet&) = delete;

		/** Creates and registers Num objects; false when World has no active Cadence or state cache. With bWithOpaque every object caches its velocity as opaque bytes too. */
		bool Create(UWorld* World, int32 Num, double SpeedCmPerSecond, bool bWithOpaque = false);
		void Destroy();

		/** Feeds every object the state the client's slot for ServerStamp holds, moved OffsetCm along X; returns how many the cache consumed. With bAtSlotInstant the state carries the slot's own instant as its stamp, so no alignment step moves it. */
		int32 FeedServerState(int64 ServerStamp, double OffsetCm, bool bAtSlotInstant = false);

		/** Every object's X, in creation order. */
		void ReadLocations(TArray<double>& OutX) const;

		/** Feeds every object the opaque bytes its slot for ServerStamp holds, as a matching var payload; returns how many the cache consumed. Needs Create with bWithOpaque. */
		int32 FeedServerOpaque(int64 ServerStamp);

		int32 Num() const
		{
			return Objects.Num();
		}

	private:
		struct FStepTick : public FTickFunction
		{
			FPerfSourceSet* Owner = nullptr;
			virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent) override;
			virtual FString DiagnosticMessage() override;
		};

		void Step(float DeltaTime);

		TArray<TStrongObjectPtr<UCadencePerfTrackedObject>> Objects;
		TArray<int32> SourceIds;
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<UCadenceSubsystem> Cadence;
		TWeakObjectPtr<UCadenceStateCacheSubsystem> StateCache;
		FStepTick StepTick;
		FDelegateHandle PredictedStepHandle;
		double Speed = 0.0;
	};

	/** Synthetic remote players on a server world: every frame one Triggered entry per player and action goes straight into the input rings. */
	class CADENCETESTS_API FPerfInputFeeder
	{
	public:
		bool Create(UWorld* ServerWorld, int32 NumPlayers, int32 NumActions);
		void Destroy();

		/** Ingests this frame's entries for the server's next frame; returns how many it ingested. */
		int32 IngestFrame();

	private:
		TArray<TStrongObjectPtr<UInputAction>> Actions;
		TWeakObjectPtr<UWorld> World;
		int32 NumPlayers = 0;
		uint64 Counter = 0;
	};
}
