// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectKey.h"
#include "Templates/SubclassOf.h"
#include "Components/ActorComponent.h"
#include "EngineDefines.h"
#include "GenericTeamAgentInterface.h"
#include "Perception/AIPerceptionTypes.h"
#include "Perception/AISense.h"
#include "Perception/AIPerceptionSystem.h"
#include "Perception/AIPerceptionObserverInterface.h"
#include "Perception/AIPerceivableInterface.h"
#include "AIPerceptionComponent.generated.h"

class AAIController;
class FGameplayDebuggerCategory;
class UAISenseConfig;
struct FVisualLogEntry;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FPerceptionUpdatedDelegate, const TArray<AActor*>&, UpdatedActors);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FActorPerceptionUpdatedDelegate, AActor*, Actor, FAIStimulus, Stimulus);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FActorPerceptionForgetUpdatedDelegate, AActor*, Actor);

USTRUCT(BlueprintType, meta = (DisplayName = "Sensed Actor's Update Data"))
struct FActorPerceptionUpdateInfo
{
	GENERATED_USTRUCT_BODY()

	/** Id of to the stimulus source */
	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	int32 TargetId = -1;

	/** Actor associated to the stimulus (can be null) */
	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	TWeakObjectPtr<AActor> Target;

	/** Updated stimulus */
	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	FAIStimulus Stimulus;

	FActorPerceptionUpdateInfo() = default;
	FActorPerceptionUpdateInfo(const int32 TargetId, const TWeakObjectPtr<AActor>& Target, const FAIStimulus& Stimulus);
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FActorPerceptionInfoUpdatedDelegate, const FActorPerceptionUpdateInfo&, UpdateInfo);

/**
 * Actor-agnostic analog of FActorPerceptionUpdateInfo: carries the perceived target as an FPerceptionTarget so it
 * can describe targets reached through IAIPerceivableInterface as well as actors.
 */
USTRUCT(BlueprintType, meta = (DisplayName = "Perceived Target's Update Data"))
struct FPerceivedTargetUpdateInfo
{
	GENERATED_USTRUCT_BODY()

	/** The perceived target (actor or perceivable). */
	UPROPERTY(BlueprintReadOnly, Category = "AI|Perception")
	FPerceptionTarget Target;

	/** Updated stimulus */
	UPROPERTY(BlueprintReadOnly, Category = "AI|Perception")
	FAIStimulus Stimulus;

	FPerceivedTargetUpdateInfo() = default;
	FPerceivedTargetUpdateInfo(const FPerceptionTarget& InTarget, const FAIStimulus& InStimulus);

	/** Return the underlying target source as an actor, or nullptr if the source isn't an actor. */
	AIMODULE_API AActor* GetActor() const;

	/** Return the underlying target source as a perceivable target, or nullptr if the source doesn't implement the perceivable interface. */
	AIMODULE_API TScriptInterface<IAIPerceivableInterface> GetPerceivable() const;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FPerceivedTargetInfoUpdatedDelegate, const FPerceivedTargetUpdateInfo&, UpdateInfo);

/**
 * Stimulus history for a perceived target, independent of what backs it. Code that only reads stimulus history
 * takes this base rather than the row type that adds the target reference.
 */
struct FPerceptionInfo
{
	TArray<FAIStimulus> LastSensedStimuli;

	/** if != MAX indicates the sense that takes precedence over other senses when it comes
		to determining last stimulus location */
	FAISenseID DominantSense;

	/** indicates whether this target is hostile to perception holder */
	uint32 bIsHostile : 1;

	/** indicates whether this target is friendly to perception holder */
	uint32 bIsFriendly : 1;

	FPerceptionInfo()
		: DominantSense(FAISenseID::InvalidID()), bIsHostile(false), bIsFriendly(false)
	{
		LastSensedStimuli.AddDefaulted(FAISenseID::GetSize());
	}

	/** Retrieves last known location. Active (last reported as "successful")
	 *	stimuli are preferred. */
	FVector GetLastStimulusLocation(float* OptionalAge = nullptr) const 
	{
		FVector Location(FAISystem::InvalidLocation);
		float BestAge = FLT_MAX;
		bool bBestWasSuccessfullySensed = false;
		for (int32 Sense = 0; Sense < LastSensedStimuli.Num(); ++Sense)
		{
			const float Age = LastSensedStimuli[Sense].GetAge();
			const bool bWasSuccessfullySensed = LastSensedStimuli[Sense].WasSuccessfullySensed();

			if (Age >= 0 && (Age < BestAge 
				|| (bBestWasSuccessfullySensed == false && bWasSuccessfullySensed)
				|| (Sense == DominantSense && bWasSuccessfullySensed)))
			{
				BestAge = Age;
				Location = LastSensedStimuli[Sense].StimulusLocation;
				bBestWasSuccessfullySensed = bWasSuccessfullySensed;

				if (Sense == DominantSense && bWasSuccessfullySensed)
				{
					// if dominant sense is active we don't want to look any further 
					break;
				}
			}
		}

		if (OptionalAge)
		{
			*OptionalAge = BestAge;
		}

		return Location;
	}

	/** it includes both currently live (visible) stimulus, as well as "remembered" ones */
	bool HasAnyKnownStimulus() const
	{
		for (const FAIStimulus& Stimulus : LastSensedStimuli)
		{
			// not that WasSuccessfullySensed will return 'false' for expired stimuli
			if (Stimulus.IsValid() && (Stimulus.WasSuccessfullySensed() == true || Stimulus.IsExpired() == false))
			{
				return true;
			}
		}

		return false;
	}

	/** Indicates currently live (visible) stimulus from any sense */
	bool HasAnyCurrentStimulus() const
	{
		for (const FAIStimulus& Stimulus : LastSensedStimuli)
		{
			// not that WasSuccessfullySensed will return 'false' for expired stimuli
			if (Stimulus.IsValid() && Stimulus.WasSuccessfullySensed() == true && Stimulus.IsExpired() == false)
			{
				return true;
			}
		}

		return false;
	}

	/** Retrieves location of the last sensed stimuli for a given sense
	* @param Sense	The AISenseID of the sense
	*
	* @return Location of the last sensed stimuli or FAISystem::InvalidLocation if given sense has never registered the related target or if last stimuli has expired.
	*/
	inline FVector GetStimulusLocation(const FAISenseID Sense) const
	{
		return LastSensedStimuli.IsValidIndex(Sense) && (LastSensedStimuli[Sense].IsValid() && (LastSensedStimuli[Sense].IsExpired() == false)) ? LastSensedStimuli[Sense].StimulusLocation : FAISystem::InvalidLocation;
	}

	/** Retrieves receiver location of the last sense stimuli for a given sense
	* @param Sense	The AISenseID of the sense
	*
	* @return Location of the receiver for the last sensed stimuli or FAISystem::InvalidLocation if given sense has never registered the related target or last stimuli has expired.
	*/
	inline FVector GetReceiverLocation(const FAISenseID Sense) const
	{
		return LastSensedStimuli.IsValidIndex(Sense) && (LastSensedStimuli[Sense].IsValid() && (LastSensedStimuli[Sense].IsExpired() == false)) ? LastSensedStimuli[Sense].ReceiverLocation : FAISystem::InvalidLocation;
	}

	/** Indicates a currently active or "remembered" stimuli for a given sense
	* @param Sense	The AISenseID of the sense
	*
	* @return True if a target has been registered (even if not currently sensed) for the given sense and the stimuli is not expired.
	*/
	inline bool HasKnownStimulusOfSense(const FAISenseID Sense) const
	{
		return LastSensedStimuli.IsValidIndex(Sense) && (LastSensedStimuli[Sense].IsValid() && (LastSensedStimuli[Sense].IsExpired() == false));
	}

	/** Indicates a currently active stimuli for a given sense
	* @param Sense	The AISenseID of the sense
	*
	* @return True if a target is still sensed for the given sense and the stimuli is not expired.
	*/
	inline bool IsSenseActive(const FAISenseID Sense) const
	{
		return LastSensedStimuli.IsValidIndex(Sense) && LastSensedStimuli[Sense].IsActive();
	}
	
	/** takes all "newer" info from Other and absorbs it */
	AIMODULE_API void Merge(const FPerceptionInfo& Other);
};

/** Perception data for one perceived target, whether it is backed by an AActor or an IAIPerceivableInterface. */
struct FPerceptionTargetInfo : FPerceptionInfo
{
	/** The perceived target this row caches; carries the backing object and its perception id. */
	FPerceptionTarget Target;

	/** Whether an actor backed this target when the row was created. Outlives the actor, so the actor-shaped
	 *	notifications still fire for a row whose actor has since been destroyed. */
	bool bIsActorSource = false;

	explicit FPerceptionTargetInfo(const FPerceptionTarget& InTarget = FPerceptionTarget())
		: Target(InTarget)
		, bIsActorSource(InTarget.GetActor() != nullptr)
	{
	}

	explicit FPerceptionTargetInfo(AActor* InTarget)
		: Target(FPerceptionTarget::Make(InTarget))
		, bIsActorSource(InTarget != nullptr)
	{
	}
};

using FActorPerceptionInfo = FPerceptionTargetInfo;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FPerceivedTargetForgottenDelegate, const FPerceptionTarget&, Target);

USTRUCT(BlueprintType, meta = (DisplayName = "Sensed Actor's Data"))
struct FActorPerceptionBlueprintInfo
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	TObjectPtr<AActor> Target;

	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	TArray<FAIStimulus> LastSensedStimuli;

	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	uint32 bIsHostile : 1;

	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	uint32 bIsFriendly : 1;

	FActorPerceptionBlueprintInfo() : Target(nullptr), bIsHostile(false), bIsFriendly(false)
	{}
	FActorPerceptionBlueprintInfo(const FActorPerceptionInfo& Info);
};

/**
 *	AIPerceptionComponent is used to register as stimuli listener in AIPerceptionSystem
 *	and gathers registered stimuli. UpdatePerception is called when component gets new stimuli (batched)
 */
UCLASS(ClassGroup=AI, HideCategories=(Activation, Collision), meta=(BlueprintSpawnableComponent), config=Game, MinimalAPI)
class UAIPerceptionComponent : public UActorComponent, public IAIPerceptionObserverInterface
{
	GENERATED_UCLASS_BODY()
	
	static AIMODULE_API const int32 InitialStimuliToProcessArraySize;
	
	/** Keyed on the backing UObject rather than on its id, so a key cannot resolve onto a recycled index after GC. */
	typedef TMap<TObjectKey<UObject>, FPerceptionTargetInfo> TPerceptionTargetContainer;

	using TActorPerceptionContainer = TPerceptionTargetContainer;
	using FActorPerceptionContainer = TPerceptionTargetContainer;

protected:
	UPROPERTY(EditDefaultsOnly, Instanced, Category = "AI Perception")
	TArray<TObjectPtr<UAISenseConfig>> SensesConfig;

	/** Indicated sense that takes precedence over other senses when determining sensed actor's location. 
	 *	Should be set to one of the senses configured in SensesConfig, or None. */
	UPROPERTY(EditDefaultsOnly, Category = "AI Perception")
	TSubclassOf<UAISense> DominantSense;
	
	FAISenseID DominantSenseID;

	UPROPERTY(Transient)
	TObjectPtr<AAIController> AIOwner;

	/** @todo this field is misnamed. It's an allow list. */
	FPerceptionChannelAllowList PerceptionFilter;

private:
	FPerceptionListenerID PerceptionListenerId;
	TPerceptionTargetContainer PerceptualData;

protected:
	struct FStimulusToProcess
	{
		FPerceptionTarget Source;
		/** Row key captured at queue time. The source can be garbage collected before ProcessStimuli runs, at which
		 *  point Source no longer resolves to the key its row was added under. */
		TObjectKey<UObject> SourceKey;
		FAIStimulus Stimulus;

		FStimulusToProcess(const FPerceptionTarget& InSource, const FAIStimulus& InStimulus)
			: Source(InSource), SourceKey(InSource.GetObject()), Stimulus(InStimulus)
		{

		}

		FStimulusToProcess(AActor* InSource, const FAIStimulus& InStimulus)
			: Source(FPerceptionTarget::Make(InSource)), SourceKey(InSource), Stimulus(InStimulus)
		{

		}
	};

	TArray<FStimulusToProcess> StimuliToProcess;

	/** max age of stimulus to consider it "active" (e.g. target is visible) */
	TArray<float> MaxActiveAge;

private:

	/** Determines whether all knowledge of previously sensed actors will be removed or not when they become stale.
		That is, when they are no longer perceived and have exceeded the max age of the sense. */
	uint32 bForgetStaleActors : 1;

	uint32 bCleanedUp : 1;

public:

	AIMODULE_API virtual void PostInitProperties() override;
	AIMODULE_API virtual void BeginDestroy() override;
	AIMODULE_API virtual void OnRegister() override;
	AIMODULE_API virtual void OnUnregister() override;

	UFUNCTION()
	AIMODULE_API void OnOwnerEndPlay(AActor* Actor, EEndPlayReason::Type EndPlayReason);
	
	AIMODULE_API virtual void GetLocationAndDirection(FVector& Location, FVector& Direction) const override;
	AIMODULE_API virtual FPerceptionTarget GetSelfAsTarget() const override;
	AIMODULE_API virtual void AddLineOfSightExclusions(FCollisionQueryParams& OutParams) const override;

	AIMODULE_API const AActor* GetBodyActor() const;
	AIMODULE_API AActor* GetMutableBodyActor();

	virtual FPerceptionChannelAllowList GetPerceptionFilter() const override
	{
		return PerceptionFilter;
	}

	AIMODULE_API virtual FGenericTeamId GetTeamIdentifier() const override;
	AIMODULE_API virtual const IGenericTeamAgentInterface* GetTeamAgent() const override;

	virtual FPerceptionListenerID GetListenerId() const override
	{
		return PerceptionListenerId;
	}

	virtual void StoreListenerId(const FPerceptionListenerID InListenerId) override
	{
		PerceptionListenerId = InListenerId;
	}

	AIMODULE_API FVector GetActorLocation(const AActor& Actor) const;

	const FPerceptionTargetInfo* GetActorInfo(const AActor& Actor) const
	{
		return PerceptualData.Find(&Actor);
	}

	/** Retrieves whatever has been sensed about a target reached through IAIPerceivableInterface. */
	const FPerceptionTargetInfo* GetPerceptionInfoForPerceivable(const IAIPerceivableInterface& Source) const
	{
		return PerceptualData.Find(Cast<const UObject>(&Source));
	}

	/** Retrieves whatever has been sensed about a target, whichever kind of source backs it.
	 *	Native-only (not a UFUNCTION). */
	const FPerceptionTargetInfo* GetPerceptionInfo(const FPerceptionTarget& Target) const
	{
		return PerceptualData.Find(Target.GetObject());
	}

	TPerceptionTargetContainer::TIterator GetPerceptualDataIterator()
	{
		return TPerceptionTargetContainer::TIterator(PerceptualData);
	}

	TPerceptionTargetContainer::TConstIterator GetPerceptualDataConstIterator() const
	{
		return TPerceptionTargetContainer::TConstIterator(PerceptualData);
	}

	AIMODULE_API virtual void GetHostileActors(TArray<AActor*>& OutActors) const;
	
	AIMODULE_API void GetHostileActorsBySense(TSubclassOf<UAISense> SenseToFilterBy, TArray<AActor*>& OutActors) const;

	/**	Retrieves all actors in PerceptualData matching the predicate.
	 *	@return whether dead data (invalid actors) have been found while iterating over PerceptualData
	 */
	AIMODULE_API bool GetFilteredActors(const TFunctionRef<bool(const FPerceptionTargetInfo&)>& Predicate, TArray<AActor*>& OutActors) const;

	/**	Sense-agnostic analog of GetFilteredActors: collects every perceived target matching the predicate as an
	 *	FPerceptionTarget. Native-only (not a UFUNCTION; takes a TFunctionRef predicate).
	 *	@return whether dead data (fully invalid rows) has been found while iterating
	 */
	AIMODULE_API bool GetFilteredPerceivedTargets(const TFunctionRef<bool(const FPerceptionInfo&)>& Predicate, TArray<FPerceptionTarget>& OutTargets) const;

	/** Sense-agnostic analog of GetCurrentlyPerceivedActors: collects every currently-perceived target as an
	 *	FPerceptionTarget. If SenseToUse is none, any current perception counts. Native-only. */
	AIMODULE_API void GetCurrentlyPerceivedTargets(TSubclassOf<UAISense> SenseToUse, TArray<FPerceptionTarget>& OutTargets) const;

	/** Sense-agnostic analog of GetKnownPerceivedActors: collects every ever-perceived (not-yet-forgotten) target
	 *	as an FPerceptionTarget. If SenseToUse is none, any known perception counts. Native-only. */
	AIMODULE_API void GetKnownPerceivedTargets(TSubclassOf<UAISense> SenseToUse, TArray<FPerceptionTarget>& OutTargets) const;

	// @note Will stop on first age 0 stimulus
	AIMODULE_API const FPerceptionTargetInfo* GetFreshestTrace(const FAISenseID Sense) const;
	
	AIMODULE_API void SetDominantSense(TSubclassOf<UAISense> InDominantSense);
	FAISenseID GetDominantSenseID() const { return DominantSenseID; }
	TSubclassOf<UAISense> GetDominantSense() const { return DominantSense; }
	AIMODULE_API UAISenseConfig* GetSenseConfig(const FAISenseID& SenseID);
	AIMODULE_API virtual const UAISenseConfig* GetSenseConfig(const FAISenseID& SenseID) const override;

	template<typename T, typename = std::enable_if_t<std::is_base_of_v<UAISenseConfig, T>>>
	T* GetSenseConfig() const
	{
		for (UAISenseConfig* SenseConfig : SensesConfig)
		{
			if (T* SenseConfigType = Cast<T>(SenseConfig))
			{
				return SenseConfigType;
			}
		}
		return nullptr;
	}
	
	AIMODULE_API void ConfigureSense(UAISenseConfig& SenseConfig);

	typedef TArray<UAISenseConfig*>::TConstIterator TAISenseConfigConstIterator;
	AIMODULE_API TAISenseConfigConstIterator GetSensesConfigIterator() const;

	/** Notifies AIPerceptionSystem to update properties for this "stimuli listener" */
	UFUNCTION(BlueprintCallable, Category="AI|Perception")
	AIMODULE_API void RequestStimuliListenerUpdate();

	/** Allows toggling senses on and off */
	AIMODULE_API void UpdatePerceptionAllowList(const FAISenseID Channel, const bool bNewValue);

	UE_DEPRECATED(5.0, "Use UpdatePerceptionAllowList instead")
	void UpdatePerceptionWhitelist(const FAISenseID Channel, const bool bNewValue)
	{
		UpdatePerceptionAllowList(Channel, bNewValue);
	}
	

	AIMODULE_API void RegisterStimulus(AActor* Source, const FAIStimulus& Stimulus);
	AIMODULE_API virtual void RegisterStimulus(const FPerceptionTarget& Source, const FAIStimulus& Stimulus) override;
	AIMODULE_API virtual void ProcessStimuli() override;
	/** Returns true if, as result of stimuli aging, this listener needs an update (like if some stimuli expired) */
	AIMODULE_API virtual bool AgeStimuli(const float ConstPerceptionAgingRate) override;

	AIMODULE_API void ForgetActor(AActor* ActorToForget);

	/** Sense-agnostic analog of ForgetActor: removes the target's PerceptualData row and broadcasts
	 *	OnPerceivedTargetForgotten. Native-only (not a UFUNCTION). */
	AIMODULE_API void ForgetTarget(const FPerceptionTarget& Target);

	/** basically cleans up PerceptualData, resulting in loss of all previous perception */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void ForgetAll();

	/** Overrides AIPerceptionSystem.bForgetStaleActors for this listener; affects only stimuli that expire afterwards. */
	void SetForgetStaleActors(const bool bInForgetStaleActors)
	{
		bForgetStaleActors = bInForgetStaleActors;
	}

	/** Whether this listener forgets a target once one of its stimuli expires while none is currently sensed. */
	bool GetForgetStaleActors() const
	{
		return bForgetStaleActors;
	}

	AIMODULE_API float GetYoungestStimulusAge(const AActor& Source) const;
	AIMODULE_API bool HasAnyActiveStimulus(const AActor& Source) const;
	AIMODULE_API bool HasAnyCurrentStimulus(const AActor& Source) const;
	AIMODULE_API bool HasActiveStimulus(const AActor& Source, const FAISenseID Sense) const;

	/** Sense-agnostic analogs of the actor-keyed stimulus queries above, resolving the row via GetPerceptionInfo so
	 *	they answer for actor AND perceivable sources. Native-only (not UFUNCTIONs). */
	AIMODULE_API float GetYoungestStimulusAge(const FPerceptionTarget& Source) const;
	AIMODULE_API bool HasAnyActiveStimulus(const FPerceptionTarget& Source) const;
	AIMODULE_API bool HasAnyCurrentStimulus(const FPerceptionTarget& Source) const;
	AIMODULE_API bool HasActiveStimulus(const FPerceptionTarget& Source, const FAISenseID Sense) const;

#if WITH_GAMEPLAY_DEBUGGER_MENU
	AIMODULE_API virtual void DescribeSelfToGameplayDebugger(FGameplayDebuggerCategory* DebuggerCategory) const;
#endif // WITH_GAMEPLAY_DEBUGGER_MENU

#if ENABLE_VISUAL_LOG
	AIMODULE_API virtual void DescribeSelfToVisLog(FVisualLogEntry* Snapshot) const;
#endif // ENABLE_VISUAL_LOG

	//----------------------------------------------------------------------//
	// blueprint interface
	//----------------------------------------------------------------------//
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void GetPerceivedHostileActors(TArray<AActor*>& OutActors) const;

	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void GetPerceivedHostileActorsBySense(const TSubclassOf<UAISense> SenseToUse, TArray<AActor*>& OutActors) const;

	/** If SenseToUse is none all actors currently perceived in any way will get fetched */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void GetCurrentlyPerceivedActors(TSubclassOf<UAISense> SenseToUse, TArray<AActor*>& OutActors) const;

	/** If SenseToUse is none all actors ever perceived in any way (and not forgotten yet) will get fetched */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void GetKnownPerceivedActors(TSubclassOf<UAISense> SenseToUse, TArray<AActor*>& OutActors) const;

	/** Retrieves whatever has been sensed about given actor */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API bool GetActorsPerception(AActor* Actor, FActorPerceptionBlueprintInfo& Info);

	/** Note that this works only if given sense has been already configured for
	 *	this component instance */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API void SetSenseEnabled(TSubclassOf<UAISense> SenseClass, const bool bEnable);

	/** Returns if a sense is active. Note that this works only if given sense has been
	*	already configured for this component instance */
	UFUNCTION(BlueprintCallable, Category = "AI|Perception")
	AIMODULE_API bool IsSenseEnabled(TSubclassOf<UAISense> SenseClass) const;

	/** Returns the IAIPerceivableInterface backing a target, or an empty handle when the target is an actor source (or
	 *	has no live source). Lets Blueprints recover a non-actor perceived source that GetActor cannot express. */
	UFUNCTION(BlueprintPure, Category = "AI|Perception")
	static AIMODULE_API TScriptInterface<IAIPerceivableInterface> GetPerceivableTarget(const FPerceptionTarget& Target);

	//////////////////////////////////////////////////////////////////////////
	// Might want to move these to special "BP_AIPerceptionComponent"
	//////////////////////////////////////////////////////////////////////////
	UPROPERTY(BlueprintAssignable)
	FPerceptionUpdatedDelegate OnPerceptionUpdated;

	/**
	 * Notifies all bound delegates that the perception info has been forgotten for a given target.
	 * The notification gets broadcast when all stimuli of a given target expire or the target was explicitly forgotten.
	 * @note The target forgetting functionality must be enabled through the AIPerceptionSystem.bForgetStaleActors flag from Project Settings, or per listener with SetForgetStaleActors.
	 *
	 * @param	SourceActor	Actor associated to the stimulus (can not be null)
	 * @param	Stimulus	Updated stimulus
	 * @see ForgetActor, ForgetAll
	 */
	UPROPERTY(BlueprintAssignable)
	FActorPerceptionForgetUpdatedDelegate OnTargetPerceptionForgotten;

	/**
	 * Notifies all bound objects that perception info has been updated for a given target.
	 * The notification is broadcast for any received stimulus or on change of state
	 * according to the stimulus configuration.
	 * 
	 * Note - This delegate will not be called if source actor is no longer valid 
	 * by the time a stimulus gets processed. 
	 * Use OnTargetPerceptionInfoUpdated providing a source id to handle those cases.
	 *
	 * @param	SourceActor	Actor associated to the stimulus (can not be null)
	 * @param	Stimulus	Updated stimulus
	 */
	UPROPERTY(BlueprintAssignable)
	FActorPerceptionUpdatedDelegate OnTargetPerceptionUpdated;

	/**
	 * Notifies all bound objects that perception info has been updated for a given target.
	 * The notification is broadcast for any received stimulus or on change of state
	 * according to the stimulus configuration.
	 *
	 * Note - This delegate will be called even if source actor is no longer valid 
	 * by the time a stimulus gets processed so it is better to use source id for bookkeeping.
	 *
	 * @param	UpdateInfo	Data structure providing information related to the updated perceptual data
	 */
	UPROPERTY(BlueprintAssignable)
	FActorPerceptionInfoUpdatedDelegate OnTargetPerceptionInfoUpdated;

	/**
	 * Actor-agnostic analog of OnTargetPerceptionInfoUpdated: broadcasts for both actor and perceivable
	 * sources when a perceived target's info updates.
	 *
	 * @param	UpdateInfo	Information about the updated perceptual data
	 */
	UPROPERTY(BlueprintAssignable)
	FPerceivedTargetInfoUpdatedDelegate OnPerceivedTargetInfoUpdated;

	/**
	 * Actor-agnostic analog of OnTargetPerceptionForgotten: broadcasts for both actor and perceivable
	 * sources when a target is forgotten (all of its stimuli expired, or it was explicitly forgotten).
	 * @note Gated on the AIPerceptionSystem.bForgetStaleActors project setting (or SetForgetStaleActors), same as the actor delegate.
	 *
	 * @param	Target	The forgotten target, as the actor/perceivable union.
	 */
	UPROPERTY(BlueprintAssignable)
	FPerceivedTargetForgottenDelegate OnPerceivedTargetForgotten;

protected:
	TPerceptionTargetContainer& GetPerceptualData()
	{
		return PerceptualData;
	}

	const TPerceptionTargetContainer& GetPerceptualData() const
	{
		return PerceptualData;
	}

	/** called to clean up on owner's end play or destruction */
	AIMODULE_API virtual void CleanUp();

	AIMODULE_API void RemoveDeadData();

	/** Updates the stimulus entry in StimulusStore, if NewStimulus is more recent or stronger */
	UE_DEPRECATED(5.6, "RefreshStimulus is deprecated. Use ConditionallyStoreSuccessfulStimulus() instead.")
	AIMODULE_API virtual void RefreshStimulus(FAIStimulus& StimulusStore, const FAIStimulus& NewStimulus) final;

	/**
	 * Updates the stimulus entry in StimulusStore, if NewStimulus is more recent or stronger
	 * @return whether the detected change in stimulus values should be considered a "perception change"
	 *		(and, in consequence, emit appropriate notifications) - defaults to `false`
	 */
	AIMODULE_API virtual bool ConditionallyStoreSuccessfulStimulus(FAIStimulus& StimulusStore, const FAIStimulus& NewStimulus);

	/** @note no need to call super implementation, it's there just for some validity checking */
	AIMODULE_API virtual void HandleExpiredStimulus(FAIStimulus& StimulusStore);

	/** Folds one queued stimulus into an already-resolved row, running the store/expire virtuals.
	 *	@param bOutRequiresUpdate			whether the change warrants the perception-updated notifications
	 *	@param bOutLostAllCurrentStimuli	whether the row just expired its last current stimulus and should be forgotten
	 *	@return the stimulus slot that was written; notifications broadcast from it */
	AIMODULE_API FAIStimulus& FoldStimulusIntoRow(FPerceptionInfo& Row, const FAIStimulus& Stimulus, bool& bOutRequiresUpdate, bool& bOutLostAllCurrentStimuli);
	
private:
	friend UAIPerceptionSystem;

	AIMODULE_API void RegisterSenseConfig(const UAISenseConfig& SenseConfig, UAIPerceptionSystem& AIPerceptionSys);
	AIMODULE_API void SetMaxStimulusAge(const FAISenseID SenseId, float MaxAge);
};

