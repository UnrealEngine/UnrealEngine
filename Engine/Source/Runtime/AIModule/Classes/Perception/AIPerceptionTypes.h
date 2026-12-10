// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakInterfacePtr.h"
#include "UObject/ScriptInterface.h"
#include "Misc/NotNull.h"
#include "AITypes.h"
#include "GenericTeamAgentInterface.h"
#include "AIPerceptionTypes.generated.h"

class UAIPerceptionComponent;
class UAIPerceptionSystem;
class UAISense;
class AActor;
class IAIPerceptionObserverInterface;
class IAIPerceivableInterface;
struct FCollisionQueryParams;

//////////////////////////////////////////////////////////////////////////

/**
 * Opaque identity for a perceived target. Wraps the target object's GetUniqueID() so rows/queries 
 * can be keyed and compared without holding a resolvable pointer.
 */
struct FPerceptionTargetId
{
	FPerceptionTargetId() = default;
	explicit constexpr FPerceptionTargetId(uint32 InValue)
		: Value(InValue)
	{
	}

	static const FPerceptionTargetId Invalid;

	bool IsValid() const
	{
		return Value != FAISystem::InvalidUnsignedID;
	}

	void Invalidate()
	{
		Value = FAISystem::InvalidUnsignedID;
	}

	uint32 GetValue() const
	{
		return Value;
	}

	bool operator==(const FPerceptionTargetId& Other) const
	{
		return Value == Other.Value;
	}

	bool operator!=(const FPerceptionTargetId& Other) const
	{
		return Value != Other.Value;
	}

	friend uint32 GetTypeHash(const FPerceptionTargetId& Id)
	{
		return ::GetTypeHash(Id.Value);
	}

private:
	uint32 Value = FAISystem::InvalidUnsignedID;
};
inline constexpr FPerceptionTargetId FPerceptionTargetId::Invalid{ FAISystem::InvalidUnsignedID };

/**
 * Sense-agnostic identity of a perceived target. Holds one reflected UObject -- the actor, or the object
 * implementing IAIPerceivableInterface -- plus its opaque id; the actor and perceivable views are resolved on
 * demand. One GC-visible source of truth keeps it marshaling-safe across the Blueprint delegates.
 */
USTRUCT(BlueprintType)
struct FPerceptionTarget
{
	GENERATED_USTRUCT_BODY()

	FPerceptionTarget() = default;

	/** Wrap an actor source. */
	static AIMODULE_API FPerceptionTarget Make(AActor* InActor);

	/** Wrap a target that implements IAIPerceivableInterface. */
	static AIMODULE_API FPerceptionTarget Make(TNotNull<IAIPerceivableInterface*> InPerceivable);

	/** Return the underlying source as an actor, or nullptr if it isn't an actor. */
	AIMODULE_API AActor* GetActor() const;

	/** Return the underlying source as a perceivable, or nullptr if it doesn't implement IAIPerceivableInterface. */
	AIMODULE_API IAIPerceivableInterface* GetPerceivable() const;

	/** Blueprint-facing view of the perceivable source. */
	AIMODULE_API TScriptInterface<IAIPerceivableInterface> GetPerceivableScript() const;

	/** World-space location of the perceived target from whichever source backs it. */
	AIMODULE_API FVector GetPerceptionLocation() const;

	/** Team the target belongs to: the perceivable's published team, else the actor's team identifier. */
	AIMODULE_API FGenericTeamId GetTeamId() const;

	/** Opaque id for the reflected TargetId and sight's target map; the source object's GetUniqueID() captured at Make time. */
	FPerceptionTargetId GetId() const
	{
		return Id;
	}

	/** True while the backing object is live (pending-kill counts as invalid); gates safe use, matching TWeakObjectPtr. */
	bool IsValid() const
	{
		return Object.Get() != nullptr;
	}

	/** True when Obj is the exact object backing this target (pending-kill tolerant); guards recycled-id row lookups. */
	bool IsBackedBy(const UObject* Obj) const
	{
		return Object.Get(/*bEvenIfPendingKill=*/true) == Obj;
	}

	/** Backing object (pending-kill tolerant), for recycle-identity comparisons against another handle or row. */
	UObject* GetObject() const
	{
		return Object.Get(/*bEvenIfPendingKill=*/true);
	}

	/** Ids recycle with the object index, so equal ids alone can collide; the backing object has to agree too. */
	bool operator==(const FPerceptionTarget& Other) const
	{
		return Id == Other.Id && GetObject() == Other.GetObject();
	}

	friend uint32 GetTypeHash(const FPerceptionTarget& Target)
	{
		return GetTypeHash(Target.Id);
	}

private:
	/** Actor OR the UObject implementing the perceivable; reflected so GC keeps it visible. */
	UPROPERTY()
	TWeakObjectPtr<UObject> Object;

	FPerceptionTargetId Id;
};

//////////////////////////////////////////////////////////////////////////
struct FAISenseCounter : FAIBasicCounter<uint8>
{};
typedef FAINamedID<FAISenseCounter> FAISenseID;

//////////////////////////////////////////////////////////////////////////
struct FPerceptionListenerCounter : FAIBasicCounter<uint32>
{};
typedef FAIGenericID<FPerceptionListenerCounter> FPerceptionListenerID;

//////////////////////////////////////////////////////////////////////////

UENUM()
enum class EAISenseNotifyType : uint8
{
	/** Continuous update whenever target is perceived. */
	OnEveryPerception,
	/** From "visible" to "not visible" or vice versa. */
	OnPerceptionChange,
};

struct FPerceptionChannelAllowList
{
	typedef int32 FFlagsContainer;

	FFlagsContainer AcceptedChannelsMask;

	// by default accept all
	FPerceptionChannelAllowList() : AcceptedChannelsMask()
	{}

	void Clear()
	{
		AcceptedChannelsMask = 0;
	}

	bool IsEmpty() const
	{
		return (AcceptedChannelsMask == 0);
	}

	inline FPerceptionChannelAllowList& FilterOutChannel(FAISenseID Channel)
	{
		AcceptedChannelsMask &= ~(1 << Channel);
		return *this;
	}

	inline FPerceptionChannelAllowList& AcceptChannel(FAISenseID Channel)
	{
		AcceptedChannelsMask |= (1 << Channel);
		return *this;
	}

	inline bool ShouldRespondToChannel(FAISenseID Channel) const
	{
		return (AcceptedChannelsMask & (1 << Channel)) != 0;
	}

	inline FPerceptionChannelAllowList& MergeFilterIn(const FPerceptionChannelAllowList& OtherFilter)
	{
		AcceptedChannelsMask |= OtherFilter.AcceptedChannelsMask;
		return *this;
	}

	inline FFlagsContainer GetAcceptedChannelsMask() const 
	{ 
		return AcceptedChannelsMask;
	}

	struct FConstIterator
	{
	private:
		FFlagsContainer RemainingChannelsToTest;
		const FPerceptionChannelAllowList& AllowList;
		int32 CurrentIndex;

	public:
		FConstIterator(const FPerceptionChannelAllowList& InAllowList)
			: RemainingChannelsToTest((FFlagsContainer)-1)
			, AllowList(InAllowList)
			, CurrentIndex(INDEX_NONE)
		{
			FindNextAcceptedChannel();
		}

		inline void FindNextAcceptedChannel()
		{
			const FFlagsContainer& Flags = AllowList.GetAcceptedChannelsMask();

			while ((RemainingChannelsToTest & Flags) != 0 && ((1 << ++CurrentIndex) | Flags) == 0)
			{
				RemainingChannelsToTest &= ~(1 << CurrentIndex);
			}
		}

		inline explicit operator bool() const
		{
			return (RemainingChannelsToTest & AllowList.GetAcceptedChannelsMask()) != 0;
		}

		inline int32 operator*() const
		{
			return CurrentIndex;
		}

		inline void operator++()
		{
			// mark "old" index as already used
			RemainingChannelsToTest &= ~(1 << CurrentIndex);
			FindNextAcceptedChannel();
		}
	};
};

USTRUCT(BlueprintType)
struct FAIStimulus
{
	GENERATED_USTRUCT_BODY()

	static AIMODULE_API const float NeverHappenedAge;

	enum FResult
	{
		SensingSucceeded,
		SensingFailed
	};

protected:
	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	float Age;

	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	float ExpirationAge;
public:
	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	float Strength;
	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	FVector StimulusLocation;
	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	FVector ReceiverLocation;
	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	FName Tag;

	FAISenseID Type;

protected:
	uint32 bWantsToNotifyOnlyOnValueChange : 1;

	UPROPERTY(BlueprintReadWrite, Category = "AI|Perception")
	uint32 bSuccessfullySensed:1; // currently used only for marking failed sight tests

	/** this means the stimulus was originally created with a "time limit" and this time has passed. 
	 *	Expiration also results in calling MarkNoLongerSensed */
	uint32 bExpired:1;	
	
public:
	
	/** this is the recommended constructor. Use others if you know what you're doing. */
	AIMODULE_API FAIStimulus(const UAISense& Sense, float StimulusStrength, const FVector& InStimulusLocation, const FVector& InReceiverLocation, FResult Result = SensingSucceeded, FName InStimulusTag = NAME_None);

	// default constructor
	FAIStimulus()
		: Age(NeverHappenedAge), ExpirationAge(NeverHappenedAge), Strength(-1.f), StimulusLocation(FAISystem::InvalidLocation)
		, ReceiverLocation(FAISystem::InvalidLocation), Tag(NAME_None), Type(FAISenseID::InvalidID()), bWantsToNotifyOnlyOnValueChange(false)
		, bSuccessfullySensed(false), bExpired(false)
	{}

	FAIStimulus& SetExpirationAge(float InExpirationAge) { ExpirationAge = InExpirationAge; return *this; }
	FAIStimulus& SetStimulusAge(float StimulusAge) { Age = StimulusAge; return *this; }
	FAIStimulus& SetWantsNotifyOnlyOnValueChange(bool InEnable) { bWantsToNotifyOnlyOnValueChange = InEnable; return *this; }
	
	inline float GetAge() const { return Strength > 0 ? Age : NeverHappenedAge; }
	/** @return false when this stimulus is no longer valid, when it is Expired */
	inline bool AgeStimulus(float ConstPerceptionAgingRate) 
	{ 
		Age += ConstPerceptionAgingRate; 
		return Age < ExpirationAge;
	}
	inline bool WasSuccessfullySensed() const { return bSuccessfullySensed; }
	inline bool IsExpired() const { return bExpired; }
	inline void MarkNoLongerSensed() { bSuccessfullySensed = false; }
	inline void MarkExpired() { bExpired = true; MarkNoLongerSensed(); }
	inline bool IsActive() const { return WasSuccessfullySensed() == true && IsValid(); }
	inline bool WantsToNotifyOnlyOnPerceptionChange() const { return bWantsToNotifyOnlyOnValueChange; }
	inline bool IsValid() const { return Type != FAISenseID::InvalidID() && GetAge() < NeverHappenedAge; }

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	AIMODULE_API FString GetDebugDescription() const;
#endif // !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
};

USTRUCT(BlueprintType)
struct FAISenseAffiliationFilter
{
	GENERATED_USTRUCT_BODY()

	FAISenseAffiliationFilter() = default;
	
	FAISenseAffiliationFilter(bool bInDetectEnemies, bool bInDetectNeutrals, bool bInDetectFriendlies)
		: bDetectEnemies(bInDetectEnemies)
		, bDetectNeutrals(bInDetectNeutrals)
		, bDetectFriendlies(bInDetectFriendlies) {}

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sense")
	uint32 bDetectEnemies : 1 = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sense")
	uint32 bDetectNeutrals : 1 = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sense")
	uint32 bDetectFriendlies : 1 = false;
	
	uint8 GetAsFlags() const { return IntCastChecked<uint8>((bDetectEnemies << ETeamAttitude::Hostile) | (bDetectNeutrals << ETeamAttitude::Neutral) | (bDetectFriendlies << ETeamAttitude::Friendly)); }
	inline bool ShouldDetectAll() const { return (bDetectEnemies && bDetectNeutrals && bDetectFriendlies); }

	static inline uint8 DetectAllFlags() { return (1 << ETeamAttitude::Hostile) | (1 << ETeamAttitude::Neutral) | (1 << ETeamAttitude::Friendly); }

	static bool ShouldSenseTeam(FGenericTeamId TeamA, FGenericTeamId TeamB, uint8 AffiliationFlags)
	{
		static const uint8 AllFlags = DetectAllFlags();
		return AffiliationFlags == AllFlags || ((1 << FGenericTeamId::GetAttitude(TeamA, TeamB)) & AffiliationFlags);
	}

	static bool ShouldSenseTeam(const IGenericTeamAgentInterface* TeamAgent, const AActor& TargetActor, uint8 AffiliationFlags)
	{
		static const uint8 AllFlags = DetectAllFlags();
		return AffiliationFlags == AllFlags 
			|| (TeamAgent == nullptr ? (AffiliationFlags & (1 << ETeamAttitude::Neutral)) : ((1 << TeamAgent->GetTeamAttitudeTowards(TargetActor)) & AffiliationFlags));
	}
};

/** Should contain only cached information common to all senses. Sense-specific data needs to be stored by senses themselves */
struct FPerceptionListener
{
	TWeakInterfacePtr<IAIPerceptionObserverInterface> Listener;

	FPerceptionChannelAllowList Filter;

	FVector CachedLocation;
	FVector CachedDirection;

	FGenericTeamId TeamIdentifier;

private:
	uint32 bHasStimulusToProcess : 1;

	/** Set when a deferred UnregisterListener has queued this entry for removal; the perception system's
	 *  own processing loops skip it. */
	uint32 bPendingRemoval : 1;

	FPerceptionListenerID ListenerID;

	AIMODULE_API FPerceptionListener();
public:
	AIMODULE_API FPerceptionListener(TNotNull<IAIPerceptionObserverInterface*> InListener);

	AIMODULE_API void UpdateListenerProperties(TNotNull<IAIPerceptionObserverInterface*> Listener);

	bool operator==(const FPerceptionListener& Other) const { return Listener == Other.Listener; }

	AIMODULE_API void CacheLocation();

	/**
	 * Queues a stimulus against this listener's owning component. Silently dropped (VeryVerbose log only, no
	 * return signal) once the listener is flagged for deferred removal - see IsPendingRemoval().
	 */
	AIMODULE_API void RegisterStimulus(const FPerceptionTarget& Source, const FAIStimulus& Stimulus);

	/** Actor-source convenience; forwards to the target-taking overload. */
	AIMODULE_API void RegisterStimulus(AActor* Source, const FAIStimulus& Stimulus);

	inline bool HasAnyNewStimuli() const { return bHasStimulusToProcess; }
	AIMODULE_API void ProcessStimuli();

	/** True once a deferred unregister has queued this listener for removal. */
	inline bool IsPendingRemoval() const
	{
		return bPendingRemoval;
	}

	inline bool HasSense(FAISenseID SenseID) const { return Filter.ShouldRespondToChannel(SenseID); }

	// used to remove "dead" listeners
	static AIMODULE_API const FPerceptionListener NullListener;

	inline FPerceptionListenerID GetListenerID() const { return ListenerID; }

	AIMODULE_API FName GetBodyActorName() const;
	AIMODULE_API uint32 GetBodyActorUniqueID() const;

	/** Returns pointer to the actor representing this listener's physical body, or null if it has none */
	AIMODULE_API const AActor* GetBodyActor() const;

	/** Adds this listener's own bodies to a line-of-sight trace's ignore set. Covers listeners GetBodyActor cannot express. */
	AIMODULE_API void AddLineOfSightExclusions(FCollisionQueryParams& OutParams) const;

	AIMODULE_API const IGenericTeamAgentInterface* GetTeamAgent() const;

private:
	friend class UAIPerceptionSystem;
	inline void SetListenerID(FPerceptionListenerID InListenerID) { ListenerID = InListenerID; }
	inline void MarkForStimulusProcessing() { bHasStimulusToProcess = true; }
	// UnregisterListener also invalidates the owning component's stored id right after flagging, so no later
	// Find resolves back to a flagged entry. Load-bearing - keep the two steps together.
	inline void MarkPendingRemoval()
	{
		bPendingRemoval = true;
	}
};

/**
 * Read-only, UObject-free copy of a listener's perception-relevant state, produced by
 * UAIPerceptionSystem::SnapshotListeners on the game thread. Holds no object references, so it stays
 * valid and safe to read from any thread once the snapshot has been taken.
 */
struct FPerceptionListenerSnapshot
{
	FPerceptionListenerID ListenerID;
	FVector CachedLocation = FVector::ZeroVector;
	FVector CachedDirection = FVector::ForwardVector;
	FGenericTeamId TeamIdentifier;
	FPerceptionChannelAllowList Filter;
};

struct FPerceptionStimuliSource
{
	TWeakObjectPtr<AActor> SourceActor;
	FPerceptionChannelAllowList RelevantSenses;
};

namespace AIPerception
{
	typedef TMap<FPerceptionListenerID, FPerceptionListener> FListenerMap;
}

/**
 * Scoped, non-copyable handle to a UAIPerceptionSystem's listener map. For the handle's lifetime it
 * raises the owning system's listener-iteration depth, so listener registrations/unregistrations
 * triggered from perception callbacks defer their container mutation instead of invalidating a live
 * iterator. Handles nest: the system defers while any handle is alive.
 *
 * Keep it as a named local for the whole iteration: binding Get() through a temporary would drop the
 * depth at the end of the full expression, before the loop runs.
 */
struct [[nodiscard]] FScopedListenerContainerAccess : public FNoncopyable
{
	/** Raises the owning system's listener-iteration depth. Must be constructed on the game thread. */
	AIMODULE_API explicit FScopedListenerContainerAccess(UAIPerceptionSystem& InSystem);

	/** Lowers the owning system's listener-iteration depth. */
	AIMODULE_API ~FScopedListenerContainerAccess();

	/** The listener map, safe to iterate for this handle's lifetime. */
	AIPerception::FListenerMap& Get() const
	{
		return Container;
	}

private:
	/** Owning perception system whose iteration depth is held raised. */
	UAIPerceptionSystem& System;

	/** The system's listener map, exposed through Get(). */
	AIPerception::FListenerMap& Container;
};
