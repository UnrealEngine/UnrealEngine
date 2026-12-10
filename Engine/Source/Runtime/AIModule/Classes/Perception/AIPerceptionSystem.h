// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Stats/Stats.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Object.h"
#include "Templates/SubclassOf.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Perception/AIPerceptionTypes.h"
#include "Perception/AISense.h"
#include "AISubsystem.h"
#include "AIPerceptionSystem.generated.h"

class FGameplayDebuggerCategory;
class IAIPerceivableInterface;
class UAIPerceptionComponent;
class UAISenseEvent;

AIMODULE_API DECLARE_LOG_CATEGORY_EXTERN(LogAIPerception, Warning, All);

class APawn;

/**
 *	AI Subsystem managing AI Perception through registered AI Senses between Listeners and Stimuli Sources
 */
UCLASS(ClassGroup=AI, config=Game, defaultconfig, MinimalAPI)
class UAIPerceptionSystem : public UAISubsystem
{
	GENERATED_BODY()
		
public:

	AIMODULE_API UAIPerceptionSystem(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	
	// FTickableGameObject begin
	AIMODULE_API virtual void Tick(float DeltaTime) override;
	AIMODULE_API virtual TStatId GetStatId() const override;
	// FTickableGameObject end

protected:
	// Iterate only through GetListenersScoped() so listener add/removes triggered mid-iteration defer
	// instead of invalidating the iterator. Direct access is deprecated for game/licensee code and will
	// be made private in a future release.
	UE_DEPRECATED_FORGAME(6.0, "Access the listener map via GetListenersScoped() / FScopedListenerContainerAccess instead.")
	AIPerception::FListenerMap ListenerContainer;

	UPROPERTY()
	TArray<TObjectPtr<UAISense>> Senses;

	UPROPERTY(config, EditAnywhere, Category = Perception)
	float PerceptionAgingRate;

	FActorEndPlaySignature::FDelegate StimuliSourceEndPlayDelegate;

	// not a UPROPERTY on purpose so that we have a control over when stuff gets removed from the map
	TMap<const AActor*, FPerceptionStimuliSource> RegisteredStimuliSources;

	uint32 bHandlePawnNotification : 1;

	struct FDelayedStimulus
	{
		double DeliveryTimestamp;
		FPerceptionListenerID ListenerId;
		TWeakObjectPtr<AActor> Instigator;
		FAIStimulus Stimulus;
	};

	TArray<FDelayedStimulus> DelayedStimuli;

	struct FPerceptionSourceRegistration
	{
		FAISenseID SenseID;
		TWeakObjectPtr<AActor> Source;

		FPerceptionSourceRegistration(FAISenseID InSenseID, AActor* SourceActor)
			: SenseID(InSenseID), Source(SourceActor)
		{}

		inline bool operator==(const FPerceptionSourceRegistration& Other) const
		{
			return SenseID == Other.SenseID && Source == Other.Source;
		}
	};
	TArray<FPerceptionSourceRegistration> SourcesToRegister;

public:

	inline bool IsSenseInstantiated(const FAISenseID& SenseID) const { return SenseID.IsValid() && Senses.IsValidIndex(SenseID) && Senses[SenseID] != nullptr; }

	/** The instantiated sense for this id, or null if it has not been instantiated. Pair with RegisterSenseClass, which returns the id and instantiates on demand. */
	inline UAISense* GetSenseInstance(const FAISenseID& SenseID) const { return IsSenseInstantiated(SenseID) ? Senses[SenseID] : nullptr; }

	/** Typed form of GetSenseInstance. Null if the sense is not instantiated or is not of the requested type. */
	template<typename FSenseClass>
	FSenseClass* GetSenseInstance() const { return Cast<FSenseClass>(GetSenseInstance(UAISense::GetSenseID<FSenseClass>())); }

	/** The instantiated sense of SenseClass or any subclass of it, or null if none is instantiated. */
	AIMODULE_API UAISense* FindInstantiatedSenseOfClass(TSubclassOf<UAISense> SenseClass) const;

	/** Typed form of FindInstantiatedSenseOfClass. */
	template<typename FSenseClass>
	FSenseClass* FindInstantiatedSenseOfClass() const { return Cast<FSenseClass>(FindInstantiatedSenseOfClass(FSenseClass::StaticClass())); }

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSenseInstantiated, UAISense& /*Sense*/);

	/** Raised once per sense, after it is instantiated and registered. Subscribers may call back into this system. */
	FOnSenseInstantiated OnSenseInstantiated;

	/** Registers listener if not registered. The interface overloads are the implementations; the component
	 *	overloads forward to them. */
	AIMODULE_API void UpdateListener(TNotNull<IAIPerceptionObserverInterface*> Listener);
	AIMODULE_API void UnregisterListener(TNotNull<IAIPerceptionObserverInterface*> Listener);
	UE_DEPRECATED_FORGAME(6.0, "Use UpdateListener(TNotNull<IAIPerceptionObserverInterface*> Listener).")
	AIMODULE_API void UpdateListener(UAIPerceptionComponent& Listener);
	UE_DEPRECATED_FORGAME(6.0, "Use UnregisterListener(TNotNull<IAIPerceptionObserverInterface*> Listener).")
	AIMODULE_API void UnregisterListener(UAIPerceptionComponent& Listener);

	/** Returns a scoped handle to the listener map. Keep it as a named local for the whole iteration:
	 *	while it is alive, listener add/removes triggered from callbacks defer instead of invalidating a
	 *	live iterator. */
	AIMODULE_API FScopedListenerContainerAccess GetListenersScoped();

	/** returning a reference to prevent users from accidentally creating copies */
	UE_DEPRECATED_FORGAME(6.0, "Use GetListenersScoped() so listener iteration is guarded against mid-iteration container mutation.")
	AIMODULE_API AIPerception::FListenerMap& GetListenersMap();

	/** Copies the thread-safe listener fields into OutSnapshot. Must be called on the game thread; the
	 *	resulting snapshot holds no object references and is safe to read from any thread afterwards. */
	AIMODULE_API void SnapshotListeners(TArray<FPerceptionListenerSnapshot>& OutSnapshot) const;

	template<typename FEventClass, typename FSenseClass = typename FEventClass::FSenseClass>
	void OnEvent(const FEventClass& Event)
	{
		const FAISenseID SenseID = UAISense::GetSenseID<FSenseClass>();
		if (Senses.IsValidIndex(SenseID) && Senses[SenseID] != nullptr)
		{
			((FSenseClass*)Senses[SenseID])->RegisterEvent(Event);
		}
		// otherwise there's no one interested in this event, skip it.
	}

	template<typename FEventClass, typename FSenseClass = typename FEventClass::FSenseClass>
	void OnEventsBatch(const TArray<FEventClass>& Events)
	{
		if (Events.Num() > 0)
		{
			const FAISenseID SenseID = UAISense::GetSenseID<FSenseClass>();
			if (Senses.IsValidIndex(SenseID) && Senses[SenseID] != nullptr)
			{
				((FSenseClass*)Senses[SenseID])->RegisterEventsBatch(Events);
			}
		}
		// otherwise there's no one interested in this event, skip it.
	}

	template<typename FEventClass, typename FSenseClass = typename FEventClass::FSenseClass>
	static void OnEvent(UWorld* World, const FEventClass& Event)
	{
		UAIPerceptionSystem* PerceptionSys = GetCurrent(World);
		if (PerceptionSys != NULL)
		{
			PerceptionSys->OnEvent<FEventClass, FSenseClass>(Event);
		}
	}

	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void ReportEvent(UAISenseEvent* PerceptionEvent);

	UFUNCTION(BlueprintCallable, Category = "AI|Perception", meta = (WorldContext="WorldContextObject"))
	static AIMODULE_API void ReportPerceptionEvent(UObject* WorldContextObject, UAISenseEvent* PerceptionEvent);

	/** Registers a source of given sense's stimuli */
	template<typename FSenseClass>
	void RegisterSource(AActor& SourceActor);

	/** Registers given actor as a source for all registered senses */
	AIMODULE_API void RegisterSource(AActor& SourceActor);

	AIMODULE_API void RegisterSourceForSenseClass(TSubclassOf<UAISense> Sense, AActor& Target);

	/** 
	 *	unregisters given actor from the list of active stimuli sources
	 *	@param Sense if null will result in removing SourceActor from all the senses
	 */
	AIMODULE_API void UnregisterSource(AActor& SourceActor, const TSubclassOf<UAISense> Sense = {});

	AIMODULE_API void OnListenerForgetsActor(const UAIPerceptionComponent& Listener, AActor& ActorToForget);
	AIMODULE_API void OnListenerForgetsTarget(TNotNull<const UAIPerceptionComponent*> Listener, FPerceptionTargetId TargetId);
	AIMODULE_API void OnListenerForgetsAll(const UAIPerceptionComponent& Listener);
	AIMODULE_API void OnListenerConfigUpdated(FAISenseID SenseID, const UAIPerceptionComponent& Listener);

	AIMODULE_API void RegisterDelayedStimulus(FPerceptionListenerID ListenerId, float Delay, AActor* Instigator, const FAIStimulus& Stimulus);

	static AIMODULE_API UAIPerceptionSystem* GetCurrent(UObject* WorldContextObject);
	static AIMODULE_API UAIPerceptionSystem* GetCurrent(UWorld& World);

	static AIMODULE_API void MakeNoiseImpl(AActor* NoiseMaker, float Loudness, APawn* NoiseInstigator, const FVector& NoiseLocation, float MaxRange, FName Tag);

	/**
	 * Registers Target as a stimuli source for Sense.
	 * To undo, call UAIPerceptionStimuliSourceComponent::UnregisterFromSense on Target, adding the component at runtime if Target has none.
	 * @return false if Sense or Target is null, or the world has no perception system; nothing is registered then.
	 */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception", meta = (WorldContext="WorldContextObject"))
	static AIMODULE_API bool RegisterPerceptionStimuliSource(UObject* WorldContextObject, TSubclassOf<UAISense> Sense, AActor* Target);

	AIMODULE_API FAISenseID RegisterSenseClass(TSubclassOf<UAISense> SenseClass);

	UFUNCTION(BlueprintCallable, Category = "AI|Perception", meta = (WorldContext="WorldContextObject"))
	static AIMODULE_API TSubclassOf<UAISense> GetSenseClassForStimulus(UObject* WorldContextObject, const FAIStimulus& Stimulus);

#if WITH_GAMEPLAY_DEBUGGER_MENU
	AIMODULE_API virtual void DescribeSelfToGameplayDebugger(FGameplayDebuggerCategory& DebuggerCategory) const;
#endif // WITH_GAMEPLAY_DEBUGGER_MENU

protected:
	
	UFUNCTION()
	AIMODULE_API void OnPerceptionStimuliSourceEndPlay(AActor* Actor, EEndPlayReason::Type EndPlayReason);
	
	/** requests registration of a given actor as a perception data source for specified sense */
	AIMODULE_API void RegisterSource(FAISenseID SenseID, AActor& SourceActor);

	/** iterates over all pawns and registeres them as a source for sense indicated by SenseID. Note that this will 
	 *  be performed only for senses that request that (see UAISense.bAutoRegisterAllPawnsAsSources).*/
	AIMODULE_API virtual void RegisterAllPawnsAsSourcesForSense(FAISenseID SenseID);

	enum EDelayedStimulusSorting 
	{
		RequiresSorting,
		NoNeedToSort,
	};
	/** sorts DelayedStimuli and delivers all the ones that are no longer "in the future"
	 *	@return true if any stimuli has become "current" stimuli (meaning being no longer in future) */
	AIMODULE_API bool DeliverDelayedStimuli(EDelayedStimulusSorting Sorting);
	AIMODULE_API void OnNewListener(const FPerceptionListener& NewListener);
	AIMODULE_API void OnListenerUpdate(const FPerceptionListener& UpdatedListener);
	AIMODULE_API void OnListenerRemoved(const FPerceptionListener& UpdatedListener);
	AIMODULE_API void PerformSourceRegistration();

	/** Returns true if aging resulted in tagging any of the listeners to process
	 *	its stimuli (@see MarkForStimulusProcessing)*/
	AIMODULE_API bool AgeStimuli(const float Amount);

	friend class UAISense;

	friend class UAISystem;
	AIMODULE_API virtual void OnNewPawn(APawn& Pawn);
	AIMODULE_API virtual void StartPlay();

	/** Timestamp of the next stimuli aging */
	double NextStimuliAgingTick;
private:
	/** Removes this system's end-play binding from every registered stimuli source and forgets all sources. Called by UAISystem on world cleanup. */
	void OnWorldCleanup();

	/** cached world's timestamp */
	double CurrentTime;

	/** Nesting depth of active listener iterations (see FScopedListenerContainerAccess). While non-zero,
	 *  listener add/remove is deferred instead of mutating ListenerContainer mid-iteration. */
	uint32 ListenerIterationDepth;

	/** True while ListenerContainer is being iterated, so structural changes must defer. */
	bool IsIteratingListeners() const
	{
		return ListenerIterationDepth > 0;
	}

	/** Listeners whose removal was deferred while iterating; drained by FlushPendingListenerChanges. */
	TArray<FPerceptionListenerID> ListenersPendingRemoval;

	/** Listeners whose registration was deferred while iterating; drained by FlushPendingListenerChanges. */
	TArray<TWeakInterfacePtr<IAIPerceptionObserverInterface>> ListenersPendingRegistration;

	/** Guards FlushPendingListenerChanges against re-entry from its own add/remove notifications. */
	bool bFlushingListenerChanges = false;

	/** Adds a listener entry to ListenerContainer and notifies the senses. */
	void AddListenerToContainer(FPerceptionListenerID ListenerId, TNotNull<IAIPerceptionObserverInterface*> Listener);

	/** Removes ListenerId from ListenerContainer, notifying the senses. Returns true if an entry was found
	 *  and removed. When ExpectedListener is non-null, asserts the stored entry is that observer (or has
	 *  already been invalidated). */
	bool RemoveListenerFromContainer(FPerceptionListenerID ListenerId, const IAIPerceptionObserverInterface* ExpectedListener = nullptr);

	/** Applies listener add/removes deferred during iteration; no-op when nothing is pending. */
	void FlushPendingListenerChanges();

	friend struct FScopedListenerContainerAccess;
};

//////////////////////////////////////////////////////////////////////////
template<typename FSenseClass>
void UAIPerceptionSystem::RegisterSource(AActor& SourceActor)
{
	FAISenseID SenseID = UAISense::GetSenseID<FSenseClass>();
	if (IsSenseInstantiated(SenseID) == false)
	{
		RegisterSenseClass(FSenseClass::StaticClass());
		SenseID = UAISense::GetSenseID<FSenseClass>();
		check(SenseID.IsValid());
	}
	RegisterSource(SenseID, SourceActor);
}
