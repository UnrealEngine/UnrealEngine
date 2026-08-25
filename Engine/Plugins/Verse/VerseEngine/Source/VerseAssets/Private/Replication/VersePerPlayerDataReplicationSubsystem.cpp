// Copyright Epic Games, Inc. All Rights Reserved.


#include "Replication/VersePerPlayerDataReplicationSubsystem.h"

#include "Assets/AssetTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VersePerPlayerDataReplicationSubsystem)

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
	FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &UVersePerPlayerDataReplicationSubsystem::OnPreLevelRemovedFromWorld);
}

void UVersePerPlayerDataReplicationSubsystem::Deinitialize()
{
	FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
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
		FActorSpawnParameters SpawnParams;
		SpawnParams.Owner = &Player;
		SpawnParams.ObjectFlags = RF_Transient;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		SpawnParams.OverrideLevel = Player.GetLevel();
#if WITH_EDITOR
		SpawnParams.bHideFromSceneOutliner = true;
#endif // WITH_EDITOR

		DataReplication = GetWorldRef().SpawnActor<AVersePerPlayerDataReplication>(SpawnParams);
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
	for(const TPair<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>> Pair : KeyParamMap)
	{
		TWeakObjectPtr<verse::parameterized_property_interface> PropertyInterface = Pair.Value;
		if (PropertyInterface.IsValid())
		{
			PropertyInterface->CleanUpClientEntries();
		}
	}
	KeyParamMap.Empty();
	ReachablePropertyInterfaces.Reset();
	ReachablePropertyInterfacesFrame = 0;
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
	OnPerPlayerDataReplicationDestroyed.Broadcast();
	
	Super::Destroyed();
}

void AVersePerPlayerDataReplication::RegisterPropertyInterface(FPropertyInterfaceKey Key, verse::parameterized_property_interface* PropertyInterface)
{
	check(PropertyInterface != nullptr);
	check(KeyParamMap.Find(Key) == nullptr);

	KeyParamMap.Add(Key, PropertyInterface);
	ReachablePropertyInterfacesFrame = 0;
}

void AVersePerPlayerDataReplication::UnregisterPropertyInterface(FPropertyInterfaceKey Key)
{
	KeyParamMap.Remove(Key);
	ReachablePropertyInterfacesFrame = 0;
}

bool AVersePerPlayerDataReplication::IsPropertyInterfaceEntryReachable(FPropertyInterfaceKey Key)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AVersePerPlayerDataReplication::IsPropertyInterfaceEntryReachable);

	// A cache miss here is what actually pays for RebuildReachablePropertyInterfaces below.
	if (ReachablePropertyInterfacesFrame != GFrameCounter + 1)
	{
		RebuildReachablePropertyInterfaces();
		ReachablePropertyInterfacesFrame = GFrameCounter + 1;
	}

	return ReachablePropertyInterfaces.Contains(Key);
}

void AVersePerPlayerDataReplication::RebuildReachablePropertyInterfaces()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AVersePerPlayerDataReplication::RebuildReachablePropertyInterfaces);

	ReachablePropertyInterfaces.Reset();
	ReachablePropertyInterfaces.Reserve(KeyParamMap.Num());

	TArray<FPropertyInterfaceKey> Pending;
	Pending.Reserve(KeyParamMap.Num());

	for (const TPair<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>>& Pair : KeyParamMap)
	{
		const verse::parameterized_property_interface* PropertyInterface = Pair.Value.Get();
		if (PropertyInterface != nullptr && PropertyInterface->AuthorityHasDirectReference(Pair.Key))
		{
			Pending.Add(Pair.Key);
		}
	}

	while (!Pending.IsEmpty())
	{
		const FPropertyInterfaceKey Key = Pending.Pop(EAllowShrinking::No);

		// The visited set spans the whole walk rather than a single path, so cycles terminate and the answer does not depend on which node the walk happened to reach first.
		bool bIsAlreadyReachable = false;
		ReachablePropertyInterfaces.Add(Key, &bIsAlreadyReachable);
		if (bIsAlreadyReachable)
		{
			continue;
		}

		if (verse::parameterized_property_interface* PropertyInterface = KeyParamMap.FindRef(Key).Get())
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