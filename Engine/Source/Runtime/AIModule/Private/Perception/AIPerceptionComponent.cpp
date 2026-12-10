// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Perception/AIPerceptionComponent.h"
#include "Perception/AIPerceivableInterface.h"
#include "Async/TaskGraphInterfaces.h"
#include "CollisionQueryParams.h"
#include "GameFramework/Controller.h"
#include "AIController.h"
#include "Perception/AISenseConfig.h"
#include "Stats/Stats.h"
#include "VisualLogger/VisualLogger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AIPerceptionComponent)

#if WITH_GAMEPLAY_DEBUGGER_MENU
#include "GameplayDebuggerTypes.h"
#include "GameplayDebuggerCategory.h"
#endif // WITH_GAMEPLAY_DEBUGGER_MENU



DECLARE_CYCLE_STAT(TEXT("Perception Component ProcessStimuli"), STAT_AI_PercepComp_ProcessStimuli, STATGROUP_AI);

DECLARE_CYCLE_STAT(TEXT("Requesting UAIPerceptionComponent::RemoveDeadData call from within a const function"),
	STAT_FSimpleDelegateGraphTask_RequestingRemovalOfDeadPerceptionData,
	STATGROUP_TaskGraphTasks);

//----------------------------------------------------------------------//
// FPerceptionInfo
//----------------------------------------------------------------------//
void FPerceptionInfo::Merge(const FPerceptionInfo& Other)
{
	for (uint32 Index = 0; Index < FAISenseID::GetSize(); ++Index)
	{
		if (LastSensedStimuli[Index].GetAge() > Other.LastSensedStimuli[Index].GetAge())
		{
			LastSensedStimuli[Index] = Other.LastSensedStimuli[Index];
		}
	}
}

//----------------------------------------------------------------------//
// FActorPerceptionBlueprintInfo
//----------------------------------------------------------------------//
FActorPerceptionBlueprintInfo::FActorPerceptionBlueprintInfo(const FActorPerceptionInfo& Info)
{
	Target = Info.Target.GetActor();
	LastSensedStimuli = Info.LastSensedStimuli;
	bIsHostile = Info.bIsHostile;
	bIsFriendly = Info.bIsFriendly;
}

//----------------------------------------------------------------------//
// FActorPerceptionUpdateInfo
//----------------------------------------------------------------------//
FActorPerceptionUpdateInfo::FActorPerceptionUpdateInfo(const int32 InTargetId, const TWeakObjectPtr<AActor>& InTarget, const FAIStimulus& InStimulus)
	: TargetId(InTargetId)
	, Target(InTarget)
	, Stimulus(InStimulus)
{
}

//----------------------------------------------------------------------//
// FPerceivedTargetUpdateInfo
//----------------------------------------------------------------------//
FPerceivedTargetUpdateInfo::FPerceivedTargetUpdateInfo(const FPerceptionTarget& InTarget, const FAIStimulus& InStimulus)
	: Target(InTarget)
	, Stimulus(InStimulus)
{
}

AActor* FPerceivedTargetUpdateInfo::GetActor() const
{
	return Target.GetActor();
}

TScriptInterface<IAIPerceivableInterface> FPerceivedTargetUpdateInfo::GetPerceivable() const
{
	return Target.GetPerceivableScript();
}

//----------------------------------------------------------------------//
// UAIPerceptionComponent
//----------------------------------------------------------------------//
const int32 UAIPerceptionComponent::InitialStimuliToProcessArraySize = 10;

UAIPerceptionComponent::UAIPerceptionComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, PerceptionListenerId(FPerceptionListenerID::InvalidID())
	, bCleanedUp(false)
{
	bForgetStaleActors = GET_AI_CONFIG_VAR(bForgetStaleActors);
}

void UAIPerceptionComponent::RequestStimuliListenerUpdate()
{
	UAIPerceptionSystem* AIPerceptionSys = UAIPerceptionSystem::GetCurrent(GetWorld());
	if (AIPerceptionSys != nullptr)
	{
		AIPerceptionSys->UpdateListener(*this);
	}
}

namespace
{
	struct FConfigOfSenseID
	{
		FConfigOfSenseID(const FAISenseID& InSenseID)
			: SenseID(InSenseID)
		{}

		bool operator()(const UAISenseConfig* SenseConfig) const
		{
			return SenseConfig && SenseConfig->GetSenseID() == SenseID;
		}

		const FAISenseID SenseID;
	};
}

const UAISenseConfig* UAIPerceptionComponent::GetSenseConfig(const FAISenseID& SenseID) const
{
	int32 ConfigIndex = SensesConfig.IndexOfByPredicate(FConfigOfSenseID(SenseID));
	return ConfigIndex != INDEX_NONE ? SensesConfig[ConfigIndex] : nullptr;
}

UAISenseConfig* UAIPerceptionComponent::GetSenseConfig(const FAISenseID& SenseID)
{
	int32 ConfigIndex = SensesConfig.IndexOfByPredicate(FConfigOfSenseID(SenseID));
	return ConfigIndex != INDEX_NONE ? SensesConfig[ConfigIndex] : nullptr;
}

void UAIPerceptionComponent::PostInitProperties() 
{
	Super::PostInitProperties();

	if (DominantSense)
	{
		DominantSenseID = UAISense::GetSenseID(DominantSense);
	}
}

void UAIPerceptionComponent::ConfigureSense(UAISenseConfig& Config)
{
	// first check if we're reconfiguring a sense
	bool bIsNewConfig = true;
	for (TObjectPtr<UAISenseConfig>& SenseConfig : SensesConfig)
	{
		if (SenseConfig != nullptr && SenseConfig->GetClass() == Config.GetClass())
		{
			SenseConfig = &Config;
			bIsNewConfig = false;
			break;
		}
	}

	if (bIsNewConfig)
	{
		SensesConfig.Add(&Config);
	}

	if (IsRegistered())
	{
	    UAIPerceptionSystem* AIPerceptionSys = UAIPerceptionSystem::GetCurrent(GetWorld());
	    if (AIPerceptionSys != nullptr)
	    {
			if (bIsNewConfig)
			{
				RegisterSenseConfig(Config, *AIPerceptionSys);
			}
			else
			{
				SetMaxStimulusAge(Config.GetSenseID(), Config.GetMaxAge());
			}
		    AIPerceptionSys->OnListenerConfigUpdated(Config.GetSenseID(), *this);
	    }
	}
	// else the sense will be auto-configured during OnRegister
}

UAIPerceptionComponent::TAISenseConfigConstIterator UAIPerceptionComponent::GetSensesConfigIterator() const
{
	return ToRawPtrTArrayUnsafe(SensesConfig).CreateConstIterator();
}

void UAIPerceptionComponent::SetMaxStimulusAge(const FAISenseID SenseID, float MaxAge)
{
	if (!ensureMsgf(SenseID.IsValid(), TEXT("Sense must exist to update max age")))
	{
		return;
	}

	if (MaxActiveAge.IsValidIndex(SenseID) == false)
	{
		MaxActiveAge.AddUninitialized(SenseID - MaxActiveAge.Num() + 1);
	}
	MaxActiveAge[SenseID] = MaxAge;

	// @todo process all data already gathered and see if any _still_active_ stimuli
	// got it's expiration prolonged, with SetExpirationAge
}

void UAIPerceptionComponent::OnRegister()
{
	Super::OnRegister();

	bCleanedUp = false;

	AActor* Owner = GetOwner();
	if (Owner)
	{
		Owner->OnEndPlay.AddUniqueDynamic(this, &UAIPerceptionComponent::OnOwnerEndPlay);
	}

	UAIPerceptionSystem* AIPerceptionSys = UAIPerceptionSystem::GetCurrent(GetWorld());
	if (AIPerceptionSys != nullptr)
	{
		PerceptionFilter.Clear();

		if (SensesConfig.Num() > 0)
		{
			// set up perception listener based on SensesConfig
			for (auto SenseConfig : SensesConfig)
			{
				if (SenseConfig)
				{
					RegisterSenseConfig(*SenseConfig, *AIPerceptionSys);
				}
			}

			AIPerceptionSys->UpdateListener(*this);
		}
	}
	
	AIOwner = Cast<AAIController>(Owner);
	if (AIOwner)
	{
		if (AIOwner->GetAIPerceptionComponent() == nullptr)
		{
			// this should not be needed but apparently AAIController::PostRegisterAllComponents
			// gets called component's OnRegister
			AIOwner->SetPerceptionComponent(*this);
		}
		else
		{
			ensure(AIOwner->GetAIPerceptionComponent() == this || (AIOwner->GetWorld() && AIOwner->GetWorld()->WorldType != EWorldType::Editor));
		}
	}
	else if (Owner)
	{
		UE_CVLOG_UELOGF(Owner->GetWorld() && (Owner->GetWorld()->WorldType != EWorldType::Editor), Owner, LogAIPerception, Log, "%s: Owner %ls is not an AIController so make sure you bind to OnPerceptionUpdated, otherwise you won't get notified about updated actor perception events", __FUNCTION__, *Owner->GetName());
	}
}

void UAIPerceptionComponent::RegisterSenseConfig(const UAISenseConfig& SenseConfig, UAIPerceptionSystem& AIPerceptionSys)
{
	const TSubclassOf<UAISense> SenseImplementation = SenseConfig.GetSenseImplementation();
	if (SenseImplementation)
	{
		// make sure it's registered with perception system
		const FAISenseID SenseID = AIPerceptionSys.RegisterSenseClass(SenseImplementation);
		check(SenseID.IsValid());

		if (SenseConfig.GetStartsEnabled())
		{
			PerceptionFilter.AcceptChannel(SenseID);
		}

		SetMaxStimulusAge(SenseID, SenseConfig.GetMaxAge());
	}
}

void UAIPerceptionComponent::OnUnregister()
{
	CleanUp();
	Super::OnUnregister();
}

void UAIPerceptionComponent::OnOwnerEndPlay(AActor* Actor, EEndPlayReason::Type EndPlayReason)
{
	if (EndPlayReason != EEndPlayReason::EndPlayInEditor && EndPlayReason != EEndPlayReason::Quit)
	{
		CleanUp();
	}
}

void UAIPerceptionComponent::CleanUp()
{
	if (bCleanedUp == false)
	{
		ForgetAll();

		UAIPerceptionSystem* AIPerceptionSys = UAIPerceptionSystem::GetCurrent(GetWorld());
		if (AIPerceptionSys != nullptr)
		{
			AIPerceptionSys->UnregisterListener(*this);
			AActor* MutableBodyActor = GetMutableBodyActor();
			if (MutableBodyActor)
			{
				AIPerceptionSys->UnregisterSource(*MutableBodyActor);
			}
		}

		if (HasAnyFlags(RF_BeginDestroyed) == false)
		{
			AActor* Owner = GetOwner();
			if (Owner != nullptr)
			{
				Owner->OnEndPlay.RemoveDynamic(this, &UAIPerceptionComponent::OnOwnerEndPlay);
			}
		}

		bCleanedUp = true;
	}
}

void UAIPerceptionComponent::BeginDestroy()
{
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		CleanUp();
	}
	Super::BeginDestroy();
}

void UAIPerceptionComponent::UpdatePerceptionAllowList(const FAISenseID Channel, const bool bNewValue)
{
	// Return if we don't have a Sense Config as it doesn't make sense to update the perception allow list.
	// Also modifying this often requires the Sense Config further along the call stack.
	if (GetSenseConfig(Channel) == nullptr)
	{
		UE_VLOG_UELOGF(GetOwner(), LogAIPerception, Warning, "%s: %ls: Channel has no Sense Config. Bailing out!!", __FUNCTION__, *Channel.Name.ToString());
		return;
	}

	const bool bCurrentValue = PerceptionFilter.ShouldRespondToChannel(Channel);
	if (bNewValue != bCurrentValue)
	{
		bNewValue ? PerceptionFilter.AcceptChannel(Channel) : PerceptionFilter.FilterOutChannel(Channel);
		RequestStimuliListenerUpdate();
	}
}

FPerceptionTarget FPerceptionTarget::Make(AActor* InActor)
{
	FPerceptionTarget Target;
	Target.Object = InActor;
	Target.Id = FPerceptionTargetId(InActor ? InActor->GetUniqueID() : FAISystem::InvalidUnsignedID);
	return Target;
}

FPerceptionTarget FPerceptionTarget::Make(TNotNull<IAIPerceivableInterface*> InPerceivable)
{
	FPerceptionTarget Target;
	UObject* Object = Cast<UObject>(NotNullGet(InPerceivable));
	Target.Object = Object;
	Target.Id = FPerceptionTargetId(Object ? Object->GetUniqueID() : FAISystem::InvalidUnsignedID);
	return Target;
}

AActor* FPerceptionTarget::GetActor() const
{
	return Cast<AActor>(Object.Get());
}

IAIPerceivableInterface* FPerceptionTarget::GetPerceivable() const
{
	return Cast<IAIPerceivableInterface>(Object.Get());
}

TScriptInterface<IAIPerceivableInterface> FPerceptionTarget::GetPerceivableScript() const
{
	// TScriptInterface is only meaningful when the resolved object actually implements the interface.
	UObject* ResolvedObject = Object.Get();
	return Cast<IAIPerceivableInterface>(ResolvedObject) ? TScriptInterface<IAIPerceivableInterface>(ResolvedObject) : TScriptInterface<IAIPerceivableInterface>();
}

FVector FPerceptionTarget::GetPerceptionLocation() const
{
	// A perceivable publishes its own perception location; a plain actor uses its world location.
	if (const IAIPerceivableInterface* PerceivablePtr = GetPerceivable())
	{
		return PerceivablePtr->GetPerceptionLocation();
	}
	if (const AActor* ActorPtr = GetActor())
	{
		return ActorPtr->GetActorLocation();
	}
	return FAISystem::InvalidLocation;
}

FGenericTeamId FPerceptionTarget::GetTeamId() const
{
	if (const IAIPerceivableInterface* PerceivablePtr = GetPerceivable())
	{
		return PerceivablePtr->GetPerceptionTeamId();
	}
	return FGenericTeamId::GetTeamIdentifier(GetActor());
}

namespace
{
	/** Iterate the perception rows, invoking OnMatch for each row the Predicate accepts. */
	template <typename PredicateType, typename OnMatchType>
	void ForEachPerceivedRow(const UAIPerceptionComponent& PerceptionComponent, PredicateType&& Predicate, OnMatchType&& OnMatch)
	{
		for (auto DataIt = PerceptionComponent.GetPerceptualDataConstIterator(); DataIt; ++DataIt)
		{
			const FPerceptionTargetInfo& PerceptionInfo = DataIt->Value;
			if (Predicate(PerceptionInfo))
			{
				OnMatch(PerceptionInfo);
			}
		}
	}

	/** Append a matched row's actor to the output. A row backed by a live perceivable rather than an actor is simply
	 *  skipped; only a row whose source is gone entirely counts as stale data for bOutDeadDataFound. */
	void AddActorFromRow(const FPerceptionTargetInfo& Info, TArray<AActor*>& OutActors, bool* bOutDeadDataFound = nullptr)
	{
		if (AActor* Actor = Info.Target.GetActor())
		{
			OutActors.Add(Actor);
		}
		else if (bOutDeadDataFound != nullptr && Info.Target.IsValid() == false)
		{
			*bOutDeadDataFound = true;
		}
	}

	/** Append a matched row's target to the output. A still-registered (pending-kill tolerant) target is emitted;
	 *  when the row's backing object is gone and bOutDeadDataFound is supplied, flags it as stale data. */
	void AddTargetFromRow(const FPerceptionTargetInfo& Info, TArray<FPerceptionTarget>& OutTargets, bool* bOutDeadDataFound = nullptr)
	{
		if (Info.Target.IsValid())
		{
			OutTargets.Add(Info.Target);
		}
		else if (bOutDeadDataFound != nullptr)
		{
			*bOutDeadDataFound = true;
		}
	}

	/** Row membership for the "currently perceived" collectors: any current stimulus (no sense filter) or the given sense active. */
	bool IsRowCurrentlyPerceived(const FPerceptionInfo& Info, const TSubclassOf<UAISense>& SenseToUse, const FAISenseID SenseID)
	{
		return (SenseToUse == nullptr) ? Info.HasAnyCurrentStimulus() : Info.IsSenseActive(SenseID);
	}

	/** Row membership for the "known perceived" collectors: any known stimulus (no sense filter) or a known stimulus of the given sense. */
	bool IsRowKnownPerceived(const FPerceptionInfo& Info, const TSubclassOf<UAISense>& SenseToUse, const FAISenseID SenseID)
	{
		return (SenseToUse == nullptr) ? Info.HasAnyKnownStimulus() : Info.HasKnownStimulusOfSense(SenseID);
	}

	/** Shared body of the GetYoungestStimulusAge overloads once the row has been resolved (by actor or by target). */
	float GetYoungestStimulusAgeForInfo(const FPerceptionInfo* Info)
	{
		if (Info == nullptr)
		{
			return FAIStimulus::NeverHappenedAge;
		}

		float SmallestAge = FAIStimulus::NeverHappenedAge;
		for (int32 SenseID = 0; SenseID < Info->LastSensedStimuli.Num(); ++SenseID)
		{
			if (Info->LastSensedStimuli[SenseID].WasSuccessfullySensed())
			{
				const float SenseAge = Info->LastSensedStimuli[SenseID].GetAge();
				if (SenseAge < SmallestAge)
				{
					SmallestAge = SenseAge;
				}
			}
		}

		return SmallestAge;
	}

	/** Shared body of the HasAnyActiveStimulus overloads once the row has been resolved. */
	bool HasAnyActiveStimulusForInfo(const FPerceptionInfo* Info)
	{
		return Info != nullptr && Info->HasAnyKnownStimulus();
	}

	/** Shared body of the HasAnyCurrentStimulus overloads once the row has been resolved. */
	bool HasAnyCurrentStimulusForInfo(const FPerceptionInfo* Info)
	{
		return Info != nullptr && Info->HasAnyCurrentStimulus();
	}

	/** Shared body of the HasActiveStimulus overloads once the row has been resolved; MaxActiveAge is the owner's per-sense cap. */
	bool HasActiveStimulusForInfo(const FPerceptionInfo* Info, const FAISenseID Sense, const TArray<float>& MaxActiveAge)
	{
		return (Info
			&& Info->LastSensedStimuli.IsValidIndex(Sense)
			&& Info->LastSensedStimuli[Sense].WasSuccessfullySensed()
			&& Info->LastSensedStimuli[Sense].GetAge() < FAIStimulus::NeverHappenedAge
			&& (Info->LastSensedStimuli[Sense].GetAge() <= MaxActiveAge[Sense] || MaxActiveAge[Sense] == 0.f));
	}

	/** Resolve a row's hostile/friendly flags against Owner. An actor source is compared actor-to-actor so a
	 *  per-actor IGenericTeamAgentInterface can override the plain team attitude; anything else can only be
	 *  compared on the team it publishes. */
	void SetRowAttitude(FPerceptionInfo& Info, const AActor* Owner, const FPerceptionTarget& Source)
	{
		const AActor* SourceActor = Source.GetActor();
		const ETeamAttitude::Type Attitude = (SourceActor != nullptr)
			? FGenericTeamId::GetAttitude(Owner, SourceActor)
			: FGenericTeamId::GetAttitude(FGenericTeamId::GetTeamIdentifier(Owner), Source.GetTeamId());
		Info.bIsHostile = (Attitude == ETeamAttitude::Hostile);
		Info.bIsFriendly = (Attitude == ETeamAttitude::Friendly);
	}
}

bool UAIPerceptionComponent::GetFilteredActors(const TFunctionRef<bool(const FActorPerceptionInfo&)>& Predicate, TArray<AActor*>& OutActors) const
{
	bool bDeadDataFound = false;

	OutActors.Reserve(PerceptualData.Num());
	ForEachPerceivedRow(*this, Predicate, [&OutActors, &bDeadDataFound](const FPerceptionTargetInfo& Info)
	{
		AddActorFromRow(Info, OutActors, &bDeadDataFound);
	});
	return bDeadDataFound;
}

bool UAIPerceptionComponent::GetFilteredPerceivedTargets(const TFunctionRef<bool(const FPerceptionInfo&)>& Predicate, TArray<FPerceptionTarget>& OutTargets) const
{
	bool bDeadDataFound = false;

	OutTargets.Reserve(PerceptualData.Num());
	ForEachPerceivedRow(*this, Predicate, [&OutTargets, &bDeadDataFound](const FPerceptionTargetInfo& Info)
	{
		AddTargetFromRow(Info, OutTargets, &bDeadDataFound);
	});
	return bDeadDataFound;
}

void UAIPerceptionComponent::GetHostileActors(TArray<AActor*>& OutActors) const
{
	const bool bDeadDataFound = GetFilteredActors([](const FActorPerceptionInfo& ActorPerceptionInfo) {
			return (ActorPerceptionInfo.bIsHostile && ActorPerceptionInfo.HasAnyKnownStimulus());
		}, OutActors);

	if (bDeadDataFound)
	{
		FSimpleDelegateGraphTask::CreateAndDispatchWhenReady(
			FSimpleDelegateGraphTask::FDelegate::CreateUObject(const_cast<UAIPerceptionComponent*>(this), &UAIPerceptionComponent::RemoveDeadData),
			GET_STATID(STAT_FSimpleDelegateGraphTask_RequestingRemovalOfDeadPerceptionData), nullptr, ENamedThreads::GameThread);
	}
}

void UAIPerceptionComponent::GetHostileActorsBySense(TSubclassOf<UAISense> SenseToFilterBy, TArray<AActor*>& OutActors) const
{
	const FAISenseID SenseIdFilter = UAISense::GetSenseID(SenseToFilterBy);

	if (SenseIdFilter == FAISenseID::InvalidID())
	{
		UE_VLOG(GetOwner(), LogAIPerception, Warning, TEXT("UAIPerceptionComponent::GetHostileActorsBySense called with an invalid or yet unregistered sense. Bailing out."));
		return;
	}

	const bool bDeadDataFound = GetFilteredActors([SenseIdFilter](const FActorPerceptionInfo& ActorPerceptionInfo) {
		return (ActorPerceptionInfo.bIsHostile && ActorPerceptionInfo.HasKnownStimulusOfSense(SenseIdFilter));
		}, OutActors);

	if (bDeadDataFound)
	{
		FSimpleDelegateGraphTask::CreateAndDispatchWhenReady(
			FSimpleDelegateGraphTask::FDelegate::CreateUObject(const_cast<UAIPerceptionComponent*>(this), &UAIPerceptionComponent::RemoveDeadData),
			GET_STATID(STAT_FSimpleDelegateGraphTask_RequestingRemovalOfDeadPerceptionData), nullptr, ENamedThreads::GameThread);
	}
}

const FPerceptionTargetInfo* UAIPerceptionComponent::GetFreshestTrace(const FAISenseID Sense) const
{
	// @note will stop on first age 0 stimulus
	float BestAge = FAIStimulus::NeverHappenedAge;
	const FPerceptionTargetInfo* Result = nullptr;

	bool bDeadDataFound = false;

	for (TPerceptionTargetContainer::TConstIterator DataIt = GetPerceptualDataConstIterator(); DataIt; ++DataIt)
	{
		const FPerceptionTargetInfo* Info = &DataIt->Value;
		const float Age = Info->LastSensedStimuli[Sense].GetAge();
		if (Age < BestAge)
		{
			// actor-shaped result, so a perceivable-backed row is not a candidate
			if (Info->Target.GetActor() != nullptr)
			{
				BestAge = Age;
				Result = Info;
				if (BestAge == 0.f)
				{
					// won't find any younger then this
					break;
				}
			}
			else if (Info->Target.IsValid() == false)
			{
				bDeadDataFound = true;
			}
		}
	}

	if (bDeadDataFound)
	{
		FSimpleDelegateGraphTask::CreateAndDispatchWhenReady(
			FSimpleDelegateGraphTask::FDelegate::CreateUObject(const_cast<UAIPerceptionComponent*>(this), &UAIPerceptionComponent::RemoveDeadData),
			GET_STATID(STAT_FSimpleDelegateGraphTask_RequestingRemovalOfDeadPerceptionData), nullptr, ENamedThreads::GameThread);
	}

	return Result;
}

void UAIPerceptionComponent::SetDominantSense(TSubclassOf<UAISense> InDominantSense)
{
	if (DominantSense != InDominantSense)
	{
		DominantSense = InDominantSense;
		DominantSenseID = UAISense::GetSenseID(InDominantSense);
		// update all perceptual info with this info
		for (TPerceptionTargetContainer::TIterator DataIt = GetPerceptualDataIterator(); DataIt; ++DataIt)
		{
			DataIt->Value.DominantSense = DominantSenseID;
		}
	}
}

FGenericTeamId UAIPerceptionComponent::GetTeamIdentifier() const
{
	return FGenericTeamId::GetTeamIdentifier(GetOwner());
}

const IGenericTeamAgentInterface* UAIPerceptionComponent::GetTeamAgent() const
{
	if (const IGenericTeamAgentInterface* OwnerTeamAgent = Cast<const IGenericTeamAgentInterface>(GetOwner()))
	{
		return OwnerTeamAgent;
	}

	return Cast<const IGenericTeamAgentInterface>(GetBodyActor());
}

FVector UAIPerceptionComponent::GetActorLocation(const AActor& Actor) const 
{ 
	// not that Actor == NULL is valid
	const FPerceptionTargetInfo* ActorInfo = GetActorInfo(Actor);
	return ActorInfo ? ActorInfo->GetLastStimulusLocation() : FAISystem::InvalidLocation;
}

void UAIPerceptionComponent::GetLocationAndDirection(FVector& Location, FVector& Direction) const
{
	const AActor* OwnerActor = Cast<AActor>(GetOuter());
	if (OwnerActor != nullptr)
	{
		FRotator ViewRotation(ForceInitToZero);
		OwnerActor->GetActorEyesViewPoint(Location, ViewRotation);
		Direction = ViewRotation.Vector();
	}
}

const AActor* UAIPerceptionComponent::GetBodyActor() const
{
	const AController* OwnerController = Cast<AController>(GetOuter());
	if (OwnerController != nullptr)
	{
		return OwnerController->GetPawn();
	}

	return Cast<AActor>(GetOuter());
}

AActor* UAIPerceptionComponent::GetMutableBodyActor()
{
	return const_cast<AActor*>(GetBodyActor());
}

FPerceptionTarget UAIPerceptionComponent::GetSelfAsTarget() const
{
	return FPerceptionTarget::Make(const_cast<AActor*>(GetBodyActor()));
}

void UAIPerceptionComponent::AddLineOfSightExclusions(FCollisionQueryParams& OutParams) const
{
	OutParams.AddIgnoredActor(GetBodyActor());
}

void UAIPerceptionComponent::RegisterStimulus(AActor* Source, const FAIStimulus& Stimulus)
{
	RegisterStimulus(FPerceptionTarget::Make(Source), Stimulus);
}

void UAIPerceptionComponent::RegisterStimulus(const FPerceptionTarget& Source, const FAIStimulus& Stimulus)
{
	FStimulusToProcess& StimulusToProcess = StimuliToProcess.Add_GetRef(FStimulusToProcess(Source, Stimulus));
	StimulusToProcess.Stimulus.SetExpirationAge(MaxActiveAge[int32(Stimulus.Type)]);
}

FAIStimulus& UAIPerceptionComponent::FoldStimulusIntoRow(FPerceptionInfo& Row, const FAIStimulus& Stimulus, bool& bOutRequiresUpdate, bool& bOutLostAllCurrentStimuli)
{
	if (Row.LastSensedStimuli.Num() <= Stimulus.Type)
	{
		const int32 NumberToAdd = Stimulus.Type - Row.LastSensedStimuli.Num() + 1;
		Row.LastSensedStimuli.AddDefaulted(NumberToAdd);
	}

	check(Stimulus.Type.IsValid());

	FAIStimulus& StimulusStore = Row.LastSensedStimuli[Stimulus.Type];
	const bool bTargetInfoUpdated = Stimulus.WantsToNotifyOnlyOnPerceptionChange() == false
		|| Stimulus.WasSuccessfullySensed() != StimulusStore.WasSuccessfullySensed();

	bOutRequiresUpdate = bTargetInfoUpdated;
	bOutLostAllCurrentStimuli = false;

	if (Stimulus.WasSuccessfullySensed())
	{
		bOutRequiresUpdate |= ConditionallyStoreSuccessfulStimulus(StimulusStore, Stimulus);
	}
	else if (StimulusStore.IsExpired() == false)
	{
		if (bTargetInfoUpdated)
		{
			StimulusStore.MarkNoLongerSensed();
			StimulusStore.SetStimulusAge(0);
		}
	}
	else
	{
		HandleExpiredStimulus(StimulusStore);
		bOutLostAllCurrentStimuli = bForgetStaleActors && !Row.HasAnyCurrentStimulus();
	}

	return StimulusStore;
}

void UAIPerceptionComponent::ProcessStimuli()
{
	SCOPE_CYCLE_COUNTER(STAT_AI_PercepComp_ProcessStimuli);

	if (StimuliToProcess.Num() == 0)
	{
		UE_VLOG(GetOwner(), LogAIPerception, Warning, TEXT("UAIPerceptionComponent::ProcessStimuli called without any Stimuli to process"));
		return;
	}

	const bool bBroadcastEveryTargetUpdate = OnTargetPerceptionUpdated.IsBound();
	const bool bBroadcastEveryTargetInfoUpdate = OnTargetPerceptionInfoUpdated.IsBound();
	const bool bBroadcastEveryPerceivedTargetInfoUpdate = OnPerceivedTargetInfoUpdated.IsBound();

	TArray<FStimulusToProcess> ProcessingStimuli = MoveTemp(StimuliToProcess);
	TArray<AActor*> UpdatedActors;
	UpdatedActors.Reserve(ProcessingStimuli.Num());
	TArray<FPerceptionTarget> TargetsToForget;
	TargetsToForget.Reserve(ProcessingStimuli.Num());
	TArray<TObjectKey<UObject>, TInlineAllocator<8>> DataToRemove;

	for (FStimulusToProcess& SourcedStimulus : ProcessingStimuli)
	{
		const FPerceptionTarget& Source = SourcedStimulus.Source;
		const TObjectKey<UObject>& SourceKey = SourcedStimulus.SourceKey;

		FPerceptionTargetInfo* PerceptualInfo = PerceptualData.Find(SourceKey);

		if (PerceptualInfo == nullptr)
		{
			if (SourcedStimulus.Stimulus.WasSuccessfullySensed() == false)
			{
				// this means it's a failed perception of a source our owner is not aware of
				// at all so there's no point in creating perceptual data for a failed stimulus
				continue;
			}

			// no existing perceptual data and source no longer valid: nothing to do with this stimulus
			if (Source.IsValid() == false)
			{
				continue;
			}

			// create an entry
			PerceptualInfo = &PerceptualData.Add(SourceKey, FPerceptionTargetInfo(Source));
			// tell it what's our dominant sense
			PerceptualInfo->DominantSense = DominantSenseID;
			SetRowAttitude(*PerceptualInfo, GetOwner(), Source);
		}

		bool bRequiresUpdate = false;
		bool bLostAllCurrentStimuli = false;
		FAIStimulus& StimulusStore = FoldStimulusIntoRow(*PerceptualInfo, SourcedStimulus.Stimulus, bRequiresUpdate, bLostAllCurrentStimuli);

		if (bLostAllCurrentStimuli && PerceptualInfo->Target.IsValid())
		{
			TargetsToForget.Add(PerceptualInfo->Target);
		}

		// if the new stimulus is "valid" or it's info that "no longer sensed" and it used to be sensed successfully
		if (bRequiresUpdate == false)
		{
			continue;
		}

		AActor* SourceActor = Source.GetActor();

		if (Source.IsValid() == false)
		{
			DataToRemove.Add(SourceKey);
		}
		else if (SourceActor != nullptr)
		{
			UpdatedActors.AddUnique(SourceActor);
			if (bBroadcastEveryTargetUpdate)
			{
				OnTargetPerceptionUpdated.Broadcast(SourceActor, StimulusStore);
			}
		}

		if (bBroadcastEveryTargetInfoUpdate && PerceptualInfo->bIsActorSource)
		{
			OnTargetPerceptionInfoUpdated.Broadcast(FActorPerceptionUpdateInfo(GetTypeHash(SourceKey), PerceptualInfo->Target.GetActor(), StimulusStore));
		}

		if (bBroadcastEveryPerceivedTargetInfoUpdate)
		{
			OnPerceivedTargetInfoUpdated.Broadcast(FPerceivedTargetUpdateInfo(Source, StimulusStore));
		}
	}

	if (UpdatedActors.Num() > 0)
	{
		if (AIOwner != nullptr)
		{
			AIOwner->ActorsPerceptionUpdated(UpdatedActors);
		}

		OnPerceptionUpdated.Broadcast(UpdatedActors);
	}

	// forget targets that are no longer perceived
	for (const FPerceptionTarget& TargetToForget : TargetsToForget)
	{
		ForgetTarget(TargetToForget);
	}

	// remove perceptual info related to stale sources
	for (const TObjectKey<UObject>& SourceKey : DataToRemove)
	{
		PerceptualData.Remove(SourceKey);
	}
}

void UAIPerceptionComponent::RefreshStimulus(FAIStimulus& StimulusStore, const FAIStimulus& NewStimulus)
{
	ConditionallyStoreSuccessfulStimulus(StimulusStore, NewStimulus);
}

bool UAIPerceptionComponent::ConditionallyStoreSuccessfulStimulus(FAIStimulus& StimulusStore, const FAIStimulus& NewStimulus)
{
	// if new stimulus is younger or stronger
	// note that stimulus Age depends on PerceptionSystem::PerceptionAgingRate. It's possible that 
	// both already stored and the new stimulus have Age of 0, but stored stimulus' actual age is in [0, PerceptionSystem::PerceptionAgingRate)
	if (NewStimulus.GetAge() <= StimulusStore.GetAge() || StimulusStore.Strength < NewStimulus.Strength)
	{
		StimulusStore = NewStimulus;
	}

	return false;
}

void UAIPerceptionComponent::HandleExpiredStimulus(FAIStimulus& StimulusStore)
{
	ensure(StimulusStore.IsExpired() == true);
}

namespace
{
	/** Age one row's stimuli. A stimulus that just expired is marked and appended to OutExpiredStimuli for the caller
	 *  to re-register, since only the caller knows how to name this row's source.
	 *  @param bSourceIsLive	gates marking/re-registration: expiry is reported through a re-registration, which a
	 *							dead source cannot receive. Aging itself still runs so ages stay monotonic. */
	bool AgeRowStimuli(FPerceptionInfo& Row, const float ConstPerceptionAgingRate, const bool bSourceIsLive, TArray<FAIStimulus>& OutExpiredStimuli)
	{
		bool bExpiredStimuli = false;
		for (FAIStimulus& Stimulus : Row.LastSensedStimuli)
		{
			// Age the stimulus. If it is active but has just expired, mark it as such
			if (Stimulus.AgeStimulus(ConstPerceptionAgingRate) == false
				&& (Stimulus.IsActive() || Stimulus.WantsToNotifyOnlyOnPerceptionChange())
				&& Stimulus.IsExpired() == false)
			{
				if (bSourceIsLive)
				{
					Stimulus.MarkExpired();
					OutExpiredStimuli.Add(Stimulus);
					bExpiredStimuli = true;
				}
			}
		}
		return bExpiredStimuli;
	}
}

bool UAIPerceptionComponent::AgeStimuli(const float ConstPerceptionAgingRate)
{
	bool bExpiredStimuli = false;
	TArray<FAIStimulus> ExpiredStimuli;

	for (TPerceptionTargetContainer::TIterator It(PerceptualData); It; ++It)
	{
		const FPerceptionTarget Target = It->Value.Target;
		ExpiredStimuli.Reset();
		bExpiredStimuli |= AgeRowStimuli(It->Value, ConstPerceptionAgingRate, Target.IsValid(), ExpiredStimuli);
		for (const FAIStimulus& Stimulus : ExpiredStimuli)
		{
			RegisterStimulus(Target, Stimulus);
		}
	}

	return bExpiredStimuli;
}

void UAIPerceptionComponent::ForgetActor(AActor* ActorToForget)
{
	ForgetTarget(FPerceptionTarget::Make(ActorToForget));
}

void UAIPerceptionComponent::ForgetTarget(const FPerceptionTarget& Target)
{
	if (PerceptualData.Num() == 0)
	{
		return;
	}
	
	if (Target.GetObject() == nullptr)
	{
		return;
	}

	// Pending-kill tolerant: a dying actor is still an actor source, so it keeps the actor-shaped sense
	// routing and notification instead of falling through to the perceivable path.
	AActor* ActorToForget = Cast<AActor>(Target.GetObject());

	// Reset forgetting-aware senses' per-listener query BEFORE dropping the row, so a target still in range is re-acquired.
	if (UAIPerceptionSystem* AIPerceptionSys = UAIPerceptionSystem::GetCurrent(GetWorld()))
	{
		if (ActorToForget != nullptr)
		{
			AIPerceptionSys->OnListenerForgetsActor(*this, *ActorToForget);
		}
		else
		{
			AIPerceptionSys->OnListenerForgetsTarget(this, Target.GetId());
		}
	}

	if (PerceptualData.Remove(TObjectKey<UObject>(Target.GetObject())) == 0)
	{
		return;
	}

	// notify anyone interested
	if (ActorToForget != nullptr && OnTargetPerceptionForgotten.IsBound())
	{
		OnTargetPerceptionForgotten.Broadcast(ActorToForget);
	}

	if (OnPerceivedTargetForgotten.IsBound())
	{
		OnPerceivedTargetForgotten.Broadcast(Target);
	}
}

void UAIPerceptionComponent::ForgetAll()
{
	if (PerceptualData.Num() > 0)
	{
		UAIPerceptionSystem* AIPerceptionSys = UAIPerceptionSystem::GetCurrent(GetWorld());
		if (AIPerceptionSys != nullptr)
		{
			AIPerceptionSys->OnListenerForgetsAll(*this);
		}

		// notify anyone interested
		if (OnTargetPerceptionForgotten.IsBound() || OnPerceivedTargetForgotten.IsBound())
		{
			for (TPerceptionTargetContainer::TConstIterator DataIt = GetPerceptualDataConstIterator(); DataIt; ++DataIt)
			{
				const FPerceptionTarget& Target = DataIt.Value().Target;
				if (Target.IsValid() == false)
				{
					continue;
				}

				if (AActor* ActorToForget = Target.GetActor())
				{
					OnTargetPerceptionForgotten.Broadcast(ActorToForget);
				}

				OnPerceivedTargetForgotten.Broadcast(Target);
			}
		}

		PerceptualData.Reset();
	}
}

float UAIPerceptionComponent::GetYoungestStimulusAge(const AActor& Source) const
{
	return GetYoungestStimulusAgeForInfo(GetActorInfo(Source));
}

bool UAIPerceptionComponent::HasAnyActiveStimulus(const AActor& Source) const
{
	return HasAnyActiveStimulusForInfo(GetActorInfo(Source));
}

bool UAIPerceptionComponent::HasAnyCurrentStimulus(const AActor& Source) const
{
	return HasAnyCurrentStimulusForInfo(GetActorInfo(Source));
}

bool UAIPerceptionComponent::HasActiveStimulus(const AActor& Source, const FAISenseID Sense) const
{
	return HasActiveStimulusForInfo(GetActorInfo(Source), Sense, MaxActiveAge);
}

float UAIPerceptionComponent::GetYoungestStimulusAge(const FPerceptionTarget& Source) const
{
	return GetYoungestStimulusAgeForInfo(GetPerceptionInfo(Source));
}

bool UAIPerceptionComponent::HasAnyActiveStimulus(const FPerceptionTarget& Source) const
{
	return HasAnyActiveStimulusForInfo(GetPerceptionInfo(Source));
}

bool UAIPerceptionComponent::HasAnyCurrentStimulus(const FPerceptionTarget& Source) const
{
	return HasAnyCurrentStimulusForInfo(GetPerceptionInfo(Source));
}

bool UAIPerceptionComponent::HasActiveStimulus(const FPerceptionTarget& Source, const FAISenseID Sense) const
{
	return HasActiveStimulusForInfo(GetPerceptionInfo(Source), Sense, MaxActiveAge);
}

void UAIPerceptionComponent::RemoveDeadData()
{
	for (TPerceptionTargetContainer::TIterator It(PerceptualData); It; ++It)
	{
		if (It->Value.Target.IsValid() == false)
		{
			It.RemoveCurrent();
		}
	}
}

//----------------------------------------------------------------------//
// blueprint interface
//----------------------------------------------------------------------//
void UAIPerceptionComponent::GetPerceivedHostileActors(TArray<AActor*>& OutActors) const
{
	GetHostileActors(OutActors);
}

void UAIPerceptionComponent::GetPerceivedHostileActorsBySense(const TSubclassOf<UAISense> SenseToUse, TArray<AActor*>& OutActors) const
{
	GetHostileActorsBySense(SenseToUse, OutActors);
}

void UAIPerceptionComponent::GetCurrentlyPerceivedActors(TSubclassOf<UAISense> SenseToUse, TArray<AActor*>& OutActors) const
{
	const FAISenseID SenseID = UAISense::GetSenseID(SenseToUse);

	OutActors.Reserve(PerceptualData.Num());
	ForEachPerceivedRow(*this,
		[SenseToUse, SenseID](const FPerceptionInfo& Info) { return IsRowCurrentlyPerceived(Info, SenseToUse, SenseID); },
		[&OutActors](const FPerceptionTargetInfo& Info) { AddActorFromRow(Info, OutActors); });
}

void UAIPerceptionComponent::GetCurrentlyPerceivedTargets(TSubclassOf<UAISense> SenseToUse, TArray<FPerceptionTarget>& OutTargets) const
{
	const FAISenseID SenseID = UAISense::GetSenseID(SenseToUse);

	OutTargets.Reserve(PerceptualData.Num());
	ForEachPerceivedRow(*this,
		[SenseToUse, SenseID](const FPerceptionInfo& Info) { return IsRowCurrentlyPerceived(Info, SenseToUse, SenseID); },
		[&OutTargets](const FPerceptionTargetInfo& Info) { AddTargetFromRow(Info, OutTargets); });
}

void UAIPerceptionComponent::GetKnownPerceivedActors(TSubclassOf<UAISense> SenseToUse, TArray<AActor*>& OutActors) const
{
	const FAISenseID SenseID = UAISense::GetSenseID(SenseToUse);

	OutActors.Reserve(PerceptualData.Num());
	ForEachPerceivedRow(*this,
		[SenseToUse, SenseID](const FPerceptionInfo& Info) { return IsRowKnownPerceived(Info, SenseToUse, SenseID); },
		[&OutActors](const FPerceptionTargetInfo& Info) { AddActorFromRow(Info, OutActors); });
}

void UAIPerceptionComponent::GetKnownPerceivedTargets(TSubclassOf<UAISense> SenseToUse, TArray<FPerceptionTarget>& OutTargets) const
{
	const FAISenseID SenseID = UAISense::GetSenseID(SenseToUse);

	OutTargets.Reserve(PerceptualData.Num());
	ForEachPerceivedRow(*this,
		[SenseToUse, SenseID](const FPerceptionInfo& Info) { return IsRowKnownPerceived(Info, SenseToUse, SenseID); },
		[&OutTargets](const FPerceptionTargetInfo& Info) { AddTargetFromRow(Info, OutTargets); });
}

bool UAIPerceptionComponent::GetActorsPerception(AActor* Actor, FActorPerceptionBlueprintInfo& Info)
{
	bool bInfoFound = false;
	if (Actor != nullptr && Actor->IsPendingKillPending() == false)
	{
		const FPerceptionTargetInfo* PerceivedInfo = GetActorInfo(*Actor);
		if (PerceivedInfo)
		{
			Info = FActorPerceptionBlueprintInfo(*PerceivedInfo);
			bInfoFound = true;
		}
	}

	return bInfoFound;
}

void UAIPerceptionComponent::SetSenseEnabled(TSubclassOf<UAISense> SenseClass, const bool bEnable)
{
	const FAISenseID SenseID = UAISense::GetSenseID(SenseClass);
	if (SenseID.IsValid())
	{
		UpdatePerceptionAllowList(SenseID, bEnable);
	}
}

bool UAIPerceptionComponent::IsSenseEnabled(TSubclassOf<UAISense> SenseClass) const
{
	const FAISenseID SenseID = UAISense::GetSenseID(SenseClass);
	if (!SenseID.IsValid() || GetSenseConfig(SenseID) == nullptr)
	{
		return false;
	}

	return PerceptionFilter.ShouldRespondToChannel(SenseID);
}

TScriptInterface<IAIPerceivableInterface> UAIPerceptionComponent::GetPerceivableTarget(const FPerceptionTarget& Target)
{
	return Target.GetPerceivableScript();
}

//----------------------------------------------------------------------//
// debug
//----------------------------------------------------------------------//
#if WITH_GAMEPLAY_DEBUGGER_MENU
void UAIPerceptionComponent::DescribeSelfToGameplayDebugger(FGameplayDebuggerCategory* DebuggerCategory) const
{
	if (DebuggerCategory == nullptr)
	{
		return;
	}

	auto DescribeRow = [this, DebuggerCategory](const FPerceptionInfo& PerceptionInfo, const FVector& TargetLocation)
	{
		for (const FAIStimulus& Stimulus : PerceptionInfo.LastSensedStimuli)
		{
			const UAISenseConfig* SenseConfig = GetSenseConfig(Stimulus.Type);
			if (Stimulus.IsValid() && (Stimulus.IsExpired() == false) && SenseConfig)
			{
				const FString Description = FString::Printf(TEXT("%s: %.2f age:%.2f"), *SenseConfig->GetSenseName(), Stimulus.Strength, Stimulus.GetAge());
				const FColor DebugColor = SenseConfig->GetDebugColor();

				DebuggerCategory->AddShape(FGameplayDebuggerShape::MakePoint(Stimulus.StimulusLocation + FVector(0, 0, 30), 30.0f, DebugColor, Description));
				DebuggerCategory->AddShape(FGameplayDebuggerShape::MakeSegment(Stimulus.ReceiverLocation, Stimulus.StimulusLocation, DebugColor));
				DebuggerCategory->AddShape(FGameplayDebuggerShape::MakeSegment(TargetLocation, Stimulus.StimulusLocation, FColor::Black));
			}
		}
	};

	for (UAIPerceptionComponent::TPerceptionTargetContainer::TConstIterator It(GetPerceptualDataConstIterator()); It; ++It)
	{
		const FPerceptionTargetInfo& TargetPerceptionInfo = It->Value;
		if (TargetPerceptionInfo.Target.IsValid())
		{
			DescribeRow(TargetPerceptionInfo, TargetPerceptionInfo.Target.GetPerceptionLocation());
		}
	}

	for (const UAISenseConfig* SenseConfig : SensesConfig)
	{
		if (SenseConfig)
		{
			SenseConfig->DescribeSelfToGameplayDebugger(this, DebuggerCategory);
		}
	}
}
#endif // WITH_GAMEPLAY_DEBUGGER_MENU

#if ENABLE_VISUAL_LOG
void UAIPerceptionComponent::DescribeSelfToVisLog(FVisualLogEntry* Snapshot) const
{

}
#endif // ENABLE_VISUAL_LOG
