// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Replication/VersePerPlayerDataReplicationSubsystem.h"

#include "Assets/AssetTypes.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VersePerPlayerDataReplicationSubsystem)

DEFINE_LOG_CATEGORY_STATIC(LogVersePerPlayerDataReplication, Log, All);

TAutoConsoleVariable<float> CVarVerseTimeBetweenPropertyInterfaceCleanUp(
	TEXT("verse.TimeBetweenPropertyInterfaceCleanUp"), 10.f,
	TEXT("How long to wait before cleaning up unreferenced property interfaces. It is valid to reuse unreferenced property interfaces before they are cleaned up."),
	ECVF_Default);

TAutoConsoleVariable<bool> CVarVersePerPlayerDataKeepForReturningPlayers(
	TEXT("verse.PerPlayerData.KeepForReturningPlayers"),
	false,
	TEXT("When a player leaves, detach and keep their per-player replication actor (Verse player UI, replicated properties and materials) and hand it back if the same account rejoins this session, instead of destroying it with the player controller. Off by default: islands that build their HUD again when a player rejoins would show the kept widgets as well as the new ones. Turn it on to give a returning player their previous Verse UI back."));

TAutoConsoleVariable<float> CVarVersePerPlayerDataReturningPlayerKeepAliveSeconds(
	TEXT("verse.PerPlayerData.ReturningPlayerKeepAliveSeconds"),
	900.f,
	TEXT("Seconds a leaving player's per-player replication actor is kept for a possible return before it is destroyed. 0 keeps nothing: the actor is destroyed as soon as the player leaves."));

TAutoConsoleVariable<float> CVarVersePerPlayerDataNetUpdateFrequency(
	TEXT("verse.PerPlayerDataNetUpdateFrequency"), 100,
	TEXT("Set the update frequency of verse per-player data actors"),
	ECVF_Default);

TAutoConsoleVariable<float> CVarVersePerPlayerDataMinNetUpdateFrequency(
	TEXT("verse.PerPlayerDataMinNetUpdateFrequency"), 2,
	TEXT("Set the minimum update frequency of verse per-player data actors"),
	ECVF_Default);

TAutoConsoleVariable<float> CVarVersePerPlayerDataNetPriority(
	TEXT("verse.PerPlayerDataNetPriority"), 1.0,
	TEXT("Set the network priority of verse per-player data actors"),
	ECVF_Default);


void UVersePerPlayerDataReplicationSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	OnGameModeLogoutEventHandle = FGameModeEvents::OnGameModeLogoutEvent().AddUObject(this, &UVersePerPlayerDataReplicationSubsystem::OnGameModeLogoutEvent);
	OnGameModePostLoginEventHandle = FGameModeEvents::OnGameModePostLoginEvent().AddUObject(this, &UVersePerPlayerDataReplicationSubsystem::OnGameModePostLoginEvent);
	FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &UVersePerPlayerDataReplicationSubsystem::OnPreLevelRemovedFromWorld);
}

void UVersePerPlayerDataReplicationSubsystem::Deinitialize()
{
	FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
	FGameModeEvents::OnGameModeLogoutEvent().Remove(OnGameModeLogoutEventHandle);
	FGameModeEvents::OnGameModePostLoginEvent().Remove(OnGameModePostLoginEventHandle);

	if (UWorld* World = GetWorld())
	{
		for (TPair<FUniqueNetIdRepl, FParkedReplicationActor>& Pair : ParkedReplicationActors)
		{
			World->GetTimerManager().ClearTimer(Pair.Value.ExpiryTimerHandle);
		}
	}
	ParkedReplicationActors.Empty();
	Super::Deinitialize();
}

void UVersePerPlayerDataReplicationSubsystem::OnPreLevelRemovedFromWorld(ULevel* Level, UWorld* World)
{
	if (Level == nullptr || World == nullptr || World != GetWorld())
	{
		return;
	}

	for (const TPair<TObjectKey<APlayerController>, TWeakObjectPtr<AVersePerPlayerDataReplication>> Pair : ReplicationActors)
	{
		TWeakObjectPtr<AVersePerPlayerDataReplication> DataReplication = Pair.Value;
		if (DataReplication.IsValid() && DataReplication->GetLevel() == Level)
		{
			DataReplication->OnPreLevelRemovedFromWorld();
		}
	}

	for (const TPair<FUniqueNetIdRepl, FParkedReplicationActor>& Pair : ParkedReplicationActors)
	{
		TWeakObjectPtr<AVersePerPlayerDataReplication> DataReplication = Pair.Value.Actor;
		if (DataReplication.IsValid() && DataReplication->GetLevel() == Level)
		{
			DataReplication->OnPreLevelRemovedFromWorld();
		}
	}
}

AVersePerPlayerDataReplication* UVersePerPlayerDataReplicationSubsystem::GetOrCreateReplicationActorForPlayer(APlayerController* Player)
{
	if (IsValid(Player))
	{
		if (UVersePerPlayerDataReplicationSubsystem* RepSubsystem = UWorld::GetSubsystem<UVersePerPlayerDataReplicationSubsystem>(Player->GetWorld()))
		{
			return RepSubsystem->GetOrCreateReplicationActorForPlayerInternal(*Player);
		}
	}

	return nullptr;
}

AVersePerPlayerDataReplication* UVersePerPlayerDataReplicationSubsystem::GetReplicationActorForPlayer(APlayerController* Player)
{
	if (IsValid(Player))
	{
		if (const UVersePerPlayerDataReplicationSubsystem* RepSubsystem = UWorld::GetSubsystem<UVersePerPlayerDataReplicationSubsystem>(Player->GetWorld()))
		{
			return RepSubsystem->ReplicationActors.FindRef(Player).Get();
		}
	}

	return nullptr;
}

bool UVersePerPlayerDataReplicationSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	if (UWorld* World = Outer->GetWorld())
	{
		return World->GetNetMode() != NM_Client;
	}

	return false;
}

bool UVersePerPlayerDataReplicationSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

AVersePerPlayerDataReplication* UVersePerPlayerDataReplicationSubsystem::GetOrCreateReplicationActorForPlayerInternal(APlayerController& Player)
{
	TWeakObjectPtr<AVersePerPlayerDataReplication> DataReplicationPtr = ReplicationActors.FindRef(&Player);
	AVersePerPlayerDataReplication* DataReplication = DataReplicationPtr.Get();
	if (DataReplication == nullptr)
	{
		// A returning player gets the actor (and the Verse UI, properties and materials on it) they had before they left.
		DataReplication = ReclaimParkedReplicationActor(Player);
		if (DataReplication == nullptr)
		{
			FActorSpawnParameters SpawnParams;
			SpawnParams.Owner = &Player;
			SpawnParams.ObjectFlags = RF_Transient;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			SpawnParams.OverrideLevel = Player.GetLevel();
#if WITH_EDITOR
			SpawnParams.bHideFromSceneOutliner = true;
#endif // WITH_EDITOR

			DataReplication = GetWorldRef().SpawnActor<AVersePerPlayerDataReplication>(SpawnParams);
		}
		ReplicationActors.Add(&Player, DataReplication);
		Player.OnDestroyed.AddUniqueDynamic(this, &UVersePerPlayerDataReplicationSubsystem::OnPlayerDestroyed);
	}

	return DataReplication;
}

void UVersePerPlayerDataReplicationSubsystem::OnPlayerDestroyed(AActor* Actor)
{
	if (APlayerController* Player = Cast<APlayerController>(Actor))
	{
		if (AVersePerPlayerDataReplication* DataReplication = ReplicationActors.FindRef(Player).Get())
		{
			DataReplication->Destroy();
		}
		ReplicationActors.Remove(Player);
	}
}

AVersePerPlayerDataReplication::AVersePerPlayerDataReplication()
{
	bReplicates = true;
	bOnlyRelevantToOwner = true;
	bNetLoadOnClient = false;
	bReplicateUsingRegisteredSubObjectList = true;
	SetNetUpdateFrequency(CVarVersePerPlayerDataNetUpdateFrequency.GetValueOnGameThread());
	SetMinNetUpdateFrequency(CVarVersePerPlayerDataMinNetUpdateFrequency.GetValueOnGameThread());
	NetPriority = CVarVersePerPlayerDataNetPriority.GetValueOnGameThread();

	CVarVersePerPlayerDataNetUpdateFrequency->SetOnChangedCallback(FConsoleVariableDelegate::CreateUObject(this, &AVersePerPlayerDataReplication::OnNetUpdateFrequencyChanged));
	CVarVersePerPlayerDataMinNetUpdateFrequency->SetOnChangedCallback(FConsoleVariableDelegate::CreateUObject(this, &AVersePerPlayerDataReplication::OnMinNetUpdateFrequencyChanged));
	CVarVersePerPlayerDataNetPriority->SetOnChangedCallback(FConsoleVariableDelegate::CreateUObject(this, &AVersePerPlayerDataReplication::OnNetPriorityChanged));
}

void AVersePerPlayerDataReplication::OnPreLevelRemovedFromWorld()
{
	// Cleaning up a property interface's entries unregisters them from KeyParamMap, so iterate over a copy.
	TArray<TWeakObjectPtr<verse::parameterized_property_interface>> PropertyInterfaces;
	KeyParamMap.GenerateValueArray(PropertyInterfaces);
	for (const TWeakObjectPtr<verse::parameterized_property_interface>& PropertyInterface : PropertyInterfaces)
	{
		if (PropertyInterface.IsValid())
		{
			PropertyInterface->CleanUpClientEntries();
		}
	}
	KeyParamMap.Empty();
	UnreachableAtLastSweep.Empty();
	CancelPropertyInterfaceSweep();
}

void AVersePerPlayerDataReplication::OnNetUpdateFrequencyChanged(IConsoleVariable* Var)
{
	SetNetUpdateFrequency(Var->GetFloat());
}

void AVersePerPlayerDataReplication::OnMinNetUpdateFrequencyChanged(IConsoleVariable* Var)
{
	SetMinNetUpdateFrequency(Var->GetFloat());
}

void AVersePerPlayerDataReplication::OnNetPriorityChanged(IConsoleVariable* Var)
{
	NetPriority = Var->GetFloat();
}

void AVersePerPlayerDataReplication::Destroyed()
{
	CancelPropertyInterfaceSweep();
	OnPerPlayerDataReplicationDestroyed.Broadcast();

	Super::Destroyed();
}

void AVersePerPlayerDataReplication::RegisterPropertyInterface(FPropertyInterfaceKey Key, verse::parameterized_property_interface* PropertyInterface)
{
	check(PropertyInterface != nullptr);
	check(KeyParamMap.Find(Key) == nullptr);

	KeyParamMap.Add(Key, PropertyInterface);
}

void AVersePerPlayerDataReplication::UnregisterPropertyInterface(FPropertyInterfaceKey Key)
{
	KeyParamMap.Remove(Key);
	UnreachableAtLastSweep.Remove(Key);
}

void AVersePerPlayerDataReplication::RequestPropertyInterfaceSweep()
{
	if (SweepPropertyInterfacesHandle.IsValid())
	{
		return;
	}

	UE_LOGF(LogVersePerPlayerDataReplication, Verbose, "Scheduled a sweep of unreachable property interfaces in %f seconds", CVarVerseTimeBetweenPropertyInterfaceCleanUp.GetValueOnGameThread());
	SweepPropertyInterfacesHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
	{
		// Keeping this ticker, rather than adding a new one, runs the next sweep a full delay later: a ticker added while the core ticker
		// ticks runs in the same tick when the delay is 0.
		const bool bSweepAgain = SweepUnreachablePropertyInterfaces();
		if (!bSweepAgain)
		{
			SweepPropertyInterfacesHandle.Reset();
		}
		return bSweepAgain;
	}), CVarVerseTimeBetweenPropertyInterfaceCleanUp.GetValueOnGameThread());
}

void AVersePerPlayerDataReplication::CancelPropertyInterfaceSweep()
{
	if (SweepPropertyInterfacesHandle.IsValid())
	{
		FTSTicker::RemoveTicker(SweepPropertyInterfacesHandle);
		SweepPropertyInterfacesHandle.Reset();
	}
}

bool AVersePerPlayerDataReplication::SweepUnreachablePropertyInterfaces()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AVersePerPlayerDataReplication::SweepUnreachablePropertyInterfaces);

	TArray<FPropertyInterfaceKey> Roots;
	for (const TPair<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>>& Pair : KeyParamMap)
	{
		const verse::parameterized_property_interface* PropertyInterface = Pair.Value.Get();
		if (PropertyInterface != nullptr && PropertyInterface->AuthorityHasDirectReference(Pair.Key))
		{
			Roots.Add(Pair.Key);
		}
	}
	TSet<FPropertyInterfaceKey> Reachable;
	GatherPropertyInterfacesReachableFrom(MoveTemp(Roots), Reachable);

	// An entry found unreachable now is only destroyed if the previous sweep found it unreachable too: requests are merged into the pending sweep,
	// so without this an entry dropped just before a pending sweep would get no delay at all.
	TArray<FPropertyInterfaceKey> SecondStrike;
	TSet<FPropertyInterfaceKey> NewlyUnreachable;
	for (const TPair<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>>& Pair : KeyParamMap)
	{
		if (!Reachable.Contains(Pair.Key))
		{
			if (UnreachableAtLastSweep.Contains(Pair.Key))
			{
				SecondStrike.Add(Pair.Key);
			}
			else
			{
				NewlyUnreachable.Add(Pair.Key);
			}
		}
	}

	// An entry on its first strike survives this sweep and may be referenced again before the next one, so nothing it points at may be destroyed now:
	// its copy would keep pointing at the destroyed copy. Such entries stay marked and go with it at the next sweep, unless it is referenced again.
	TSet<FPropertyInterfaceKey> PointedAtBySurvivors = Reachable;
	GatherPropertyInterfacesReachableFrom(NewlyUnreachable.Array(), PointedAtBySurvivors);

	// Destroying an entry unregisters it, so collect first.
	TArray<TPair<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>>> Unreachable;
	for (const FPropertyInterfaceKey& Key : SecondStrike)
	{
		if (PointedAtBySurvivors.Contains(Key))
		{
			NewlyUnreachable.Add(Key);
		}
		else
		{
			Unreachable.Emplace(Key, KeyParamMap.FindRef(Key));
		}
	}
	UnreachableAtLastSweep = MoveTemp(NewlyUnreachable);

	for (const TPair<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>>& Pair : Unreachable)
	{
		if (verse::parameterized_property_interface* PropertyInterface = Pair.Value.Get())
		{
			PropertyInterface->AuthorityDestroyClientEntry(Pair.Key);
		}
		else
		{
			KeyParamMap.Remove(Pair.Key);
		}
	}

	return !UnreachableAtLastSweep.IsEmpty();
}

void AVersePerPlayerDataReplication::GatherPropertyInterfacesReachableFrom(TArray<FPropertyInterfaceKey>&& Pending, TSet<FPropertyInterfaceKey>& InOutReached) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AVersePerPlayerDataReplication::GatherPropertyInterfacesReachableFrom);

	InOutReached.Reserve(KeyParamMap.Num());

	while (!Pending.IsEmpty())
	{
		const FPropertyInterfaceKey Key = Pending.Pop(EAllowShrinking::No);

		// The visited set spans the whole walk rather than a single path, so cycles terminate and the answer does not depend on which node the walk happened to reach first.
		bool bIsAlreadyReached = false;
		InOutReached.Add(Key, &bIsAlreadyReached);
		if (bIsAlreadyReached)
		{
			continue;
		}

		if (const verse::parameterized_property_interface* PropertyInterface = KeyParamMap.FindRef(Key).Get())
		{
			PropertyInterface->AuthorityForEachChildKey(Key, [&Pending](FPropertyInterfaceKey ChildKey)
			{
				Pending.Add(ChildKey);
			});
		}
	}
}

void AVersePerPlayerDataReplication::ServerPropertyInterfaceValueChangedBool_Implementation(FPropertyInterfaceKey Key, const FName& FieldId, bool NewValue)
{
	if (verse::parameterized_property_interface* PropertyInterface = KeyParamMap.FindRef(Key).Get())
	{
		PropertyInterface->AuthorityValueChanged(FieldId, NewValue);
	}
}

void AVersePerPlayerDataReplication::ServerPropertyInterfaceValueChangedInt_Implementation(FPropertyInterfaceKey Key, const FName& FieldId, int64 NewValue)
{
	if (verse::parameterized_property_interface* PropertyInterface = KeyParamMap.FindRef(Key).Get())
	{
		PropertyInterface->AuthorityValueChanged(FieldId, NewValue);
	}
}

void AVersePerPlayerDataReplication::ServerPropertyInterfaceValueChangedDouble_Implementation(FPropertyInterfaceKey Key, const FName& FieldId, double NewValue)
{
	if (verse::parameterized_property_interface* PropertyInterface = KeyParamMap.FindRef(Key).Get())
	{
		PropertyInterface->AuthorityValueChanged(FieldId, NewValue);
	}
}

void AVersePerPlayerDataReplication::BeginPlay()
{
	Super::BeginPlay();

	if (verse::material::IsRootObjectReplicationEnabled() && HasAuthority())
	{
		for (auto& Pair : ReplicatedMaterialRefs)
		{
			const TObjectKey<verse::material>& MaterialPtr = Pair.Key;
			const int32& LinkCounter = Pair.Value;
			if (verse::material* Material = MaterialPtr.ResolveObjectPtr())
			{
				for (int32 i = 0; i < LinkCounter; ++i)
				{
					Material->CreateReplicationLink(this);
				}
			}
		}
	}
}
void AVersePerPlayerDataReplication::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (verse::material::IsRootObjectReplicationEnabled() && HasAuthority())
	{
		for (auto& Pair : ReplicatedMaterialRefs)
		{
			const TObjectKey<verse::material>& MaterialPtr = Pair.Key;
			const int32& LinkCounter = Pair.Value;
			if (verse::material* Material = MaterialPtr.ResolveObjectPtr())
			{
				for (int32 i = 0; i < LinkCounter; ++i)
				{
					Material->RemoveReplicationLink(this);
				}
			}
		}
	}
	ReplicatedMaterialRefs.Empty();
	CancelPropertyInterfaceSweep();

	Super::EndPlay(EndPlayReason);
}

void AVersePerPlayerDataReplication::AddMaterialReplicationLink(TNonNullPtr<verse::material> Material)
{
	if (verse::material::IsRootObjectReplicationEnabled() && HasAuthority())
	{
		int32& LinkCounter = ReplicatedMaterialRefs.FindOrAdd(Material.Get());
		LinkCounter++;

		if (HasActorBegunPlay())
		{
			Material->CreateReplicationLink(this);
		}
	}
}

void AVersePerPlayerDataReplication::RemoveMaterialReplicationLink(TNonNullPtr<verse::material> Material)
{
	if (verse::material::IsRootObjectReplicationEnabled() && HasAuthority())
	{
		if (int32* LinkCounter = ReplicatedMaterialRefs.Find(Material.Get()))
		{
			(*LinkCounter)--;
			if ((*LinkCounter) <= 0)
			{
				ReplicatedMaterialRefs.Remove(Material.Get());
			}

			if (HasActorBegunPlay())
			{
				Material->RemoveReplicationLink(this);
			}
		}
	}
}

void UVersePerPlayerDataReplicationSubsystem::OnGameModeLogoutEvent(AGameModeBase* GameMode, AController* Exiting)
{
	if (GameMode == nullptr || GameMode->GetWorld() != GetWorld() || !CVarVersePerPlayerDataKeepForReturningPlayers.GetValueOnGameThread())
	{
		return;
	}

	if (APlayerController* Player = Cast<APlayerController>(Exiting))
	{
		ParkReplicationActor(*Player);
	}
}

void UVersePerPlayerDataReplicationSubsystem::OnGameModePostLoginEvent(AGameModeBase* GameMode, APlayerController* NewPlayer)
{
	if (GameMode == nullptr || GameMode->GetWorld() != GetWorld() || NewPlayer == nullptr || !CVarVersePerPlayerDataKeepForReturningPlayers.GetValueOnGameThread())
	{
		return;
	}

	// Reclaim eagerly: the returning client then receives its previous per-player data even if no Verse code asks for it again.
	if (!ReplicationActors.Contains(NewPlayer))
	{
		if (AVersePerPlayerDataReplication* DataReplication = ReclaimParkedReplicationActor(*NewPlayer))
		{
			ReplicationActors.Add(NewPlayer, DataReplication);
			NewPlayer->OnDestroyed.AddUniqueDynamic(this, &UVersePerPlayerDataReplicationSubsystem::OnPlayerDestroyed);
		}
	}
}

void UVersePerPlayerDataReplicationSubsystem::ParkReplicationActor(APlayerController& Player)
{
	TWeakObjectPtr<AVersePerPlayerDataReplication> DataReplicationPtr;
	if (!ReplicationActors.RemoveAndCopyValue(&Player, DataReplicationPtr))
	{
		return;
	}

	AVersePerPlayerDataReplication* DataReplication = DataReplicationPtr.Get();
	if (DataReplication == nullptr)
	{
		return;
	}

	Player.OnDestroyed.RemoveDynamic(this, &UVersePerPlayerDataReplicationSubsystem::OnPlayerDestroyed);

	const FUniqueNetIdRepl UniqueNetId = Player.PlayerState ? Player.PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	if (!UniqueNetId.IsValid())
	{
		// Nothing to match a returning player against: keep the old behavior.
		DataReplication->Destroy();
		return;
	}

	// A keep-alive of zero (or less) means keep nothing. It is handled here because SetTimer with a rate of zero clears the
	// timer instead of scheduling it, which would leave the actor parked for good.
	const float KeepAliveSeconds = CVarVersePerPlayerDataReturningPlayerKeepAliveSeconds.GetValueOnGameThread();
	if (KeepAliveSeconds <= 0.f)
	{
		UE_LOGF(LogVersePerPlayerDataReplication, Log, "Destroying %ls for %ls (%ls): the keep-alive is 0", *GetNameSafe(DataReplication), *Player.GetName(), *UniqueNetId.ToDebugString());
		DataReplication->Destroy();
		return;
	}

	// Only one parked actor per account.
	ExpireParkedReplicationActor(UniqueNetId);

	DataReplication->SetOwningPlayerController(nullptr);

	FParkedReplicationActor& Parked = ParkedReplicationActors.Add(UniqueNetId);
	Parked.Actor = DataReplication;
	GetWorldRef().GetTimerManager().SetTimer(Parked.ExpiryTimerHandle, FTimerDelegate::CreateUObject(this, &UVersePerPlayerDataReplicationSubsystem::ExpireParkedReplicationActor, UniqueNetId), KeepAliveSeconds, false);

	UE_LOGF(LogVersePerPlayerDataReplication, Log, "Parked %ls for %ls (%ls) for up to %.0f s", *GetNameSafe(DataReplication), *Player.GetName(), *UniqueNetId.ToDebugString(), KeepAliveSeconds);
}

AVersePerPlayerDataReplication* UVersePerPlayerDataReplicationSubsystem::ReclaimParkedReplicationActor(APlayerController& Player)
{
	const FUniqueNetIdRepl UniqueNetId = Player.PlayerState ? Player.PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	if (!UniqueNetId.IsValid())
	{
		return nullptr;
	}

	FParkedReplicationActor Parked;
	if (!ParkedReplicationActors.RemoveAndCopyValue(UniqueNetId, Parked))
	{
		return nullptr;
	}

	GetWorldRef().GetTimerManager().ClearTimer(Parked.ExpiryTimerHandle);

	AVersePerPlayerDataReplication* DataReplication = Parked.Actor.Get();
	if (!IsValid(DataReplication))
	{
		return nullptr;
	}

	DataReplication->SetOwningPlayerController(&Player);

	UE_LOGF(LogVersePerPlayerDataReplication, Log, "Reclaimed %ls for returning player %ls (%ls)", *GetNameSafe(DataReplication), *Player.GetName(), *UniqueNetId.ToDebugString());
	return DataReplication;
}

void UVersePerPlayerDataReplicationSubsystem::ExpireParkedReplicationActor(FUniqueNetIdRepl UniqueNetId)
{
	FParkedReplicationActor Parked;
	if (!ParkedReplicationActors.RemoveAndCopyValue(UniqueNetId, Parked))
	{
		return;
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(Parked.ExpiryTimerHandle);
	}

	if (AVersePerPlayerDataReplication* DataReplication = Parked.Actor.Get())
	{
		UE_LOGF(LogVersePerPlayerDataReplication, Log, "Destroying parked %ls: player %ls did not return", *GetNameSafe(DataReplication), *UniqueNetId.ToDebugString());
		DataReplication->Destroy();
	}
}

void AVersePerPlayerDataReplication::SetOwningPlayerController(APlayerController* NewOwningPlayerController)
{
	if (GetOwner() == NewOwningPlayerController)
	{
		return;
	}

	SetOwner(NewOwningPlayerController);
	if (NewOwningPlayerController != nullptr)
	{
		ForceNetUpdate();
	}

	OnOwningPlayerControllerChanged.Broadcast(NewOwningPlayerController);
}
