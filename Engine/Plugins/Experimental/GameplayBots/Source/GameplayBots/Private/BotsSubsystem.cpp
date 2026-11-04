// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotsSubsystem.h"
#include "AIController.h"
#include "Algo/StableSort.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "BotComponent.h"
#include "BotConfiguration.h"
#include "BotContextRefreshTrigger.h"
#include "BotFeature.h"
#include "BotGameAdapter.h"
#include "BotRoster.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameSession.h"
#include "TimerManager.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"
#include "GameplayBotsLog.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Templates/Greater.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotsSubsystem)

namespace GameplayBots
{
	static int32 AutoSpawnCount = 0;
	static FAutoConsoleVariableRef CVarAutoSpawnCount(
		TEXT("GameplayBots.AutoSpawnCount"),
		AutoSpawnCount,
		TEXT("Bots spawned on the server when a game world begins play without a roster to restore (0 = none)"));
}

UBotsSubsystem* UBotsSubsystem::Get(const UObject* WorldContextObject)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	return World ? World->GetSubsystem<UBotsSubsystem>() : nullptr;
}

bool UBotsSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBotsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	SeamlessTravelHandle = FWorldDelegates::OnSeamlessTravelStart.AddUObject(this, &UBotsSubsystem::HandleSeamlessTravelStart);
	PreLoadMapHandle = FCoreUObjectDelegates::PreLoadMapWithContext.AddUObject(this, &UBotsSubsystem::HandlePreLoadMap);
}

void UBotsSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	// A game with no bot setup still gets bots that move, jump and aim; firing needs the game's own combat feature
	DefaultAdapter = NewObject<UBotGameAdapter>(this);
	for (const TSubclassOf<UBotFeature>& FeatureClass : UBotGameAdapter::GetDefaultFeatureClasses())
	{
		DefaultAdapter->Features.Add(NewObject<UBotFeature>(DefaultAdapter, FeatureClass));
	}
	if (InWorld.GetNetMode() == NM_Client)
	{
		return;
	}

	LoadConfigurations();
	StartContextRefreshTriggers();
	OnConfigurationsLoaded.Broadcast();

	InWorld.GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		const TSet<FString> TravelledNames = AdoptTravelledBots();
		const UBotRoster* Roster = GetRoster();
		if (Roster && !Roster->GetEntries().IsEmpty())
		{
			RestoreRoster(TravelledNames);
		}
		else if (GameplayBots::AutoSpawnCount > 0)
		{
			SpawnBots(GameplayBots::AutoSpawnCount);
		}
	}));
}

void UBotsSubsystem::Deinitialize()
{
	FWorldDelegates::OnSeamlessTravelStart.Remove(SeamlessTravelHandle);
	FCoreUObjectDelegates::PreLoadMapWithContext.Remove(PreLoadMapHandle);
	for (UBotContextRefreshTrigger* Trigger : ContextRefreshTriggers)
	{
		Trigger->StopListening();
	}
	ContextRefreshTriggers.Reset();
	Bots.Reset();
	SpawnedControllers.Reset();
	Super::Deinitialize();
}

void UBotsSubsystem::ClaimTarget(UBotComponent* Bot, AActor* Target)
{
	ClaimedTargets.Add(Bot, Target);
}

void UBotsSubsystem::ReleaseTarget(UBotComponent* Bot)
{
	ClaimedTargets.Remove(Bot);
}

int32 UBotsSubsystem::CountTargetClaims(const AActor* Target, const UBotComponent* IgnoredBot) const
{
	int32 Count = 0;
	for (const TPair<TWeakObjectPtr<UBotComponent>, TWeakObjectPtr<AActor>>& Claim : ClaimedTargets)
	{
		Count += Target && Claim.Value.Get() == Target && Claim.Key.IsValid() && Claim.Key.Get() != IgnoredBot;
	}
	return Count;
}

UBotRoster* UBotsSubsystem::GetRoster() const
{
	const UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UBotRoster>() : nullptr;
}

void UBotsSubsystem::HandleSeamlessTravelStart(UWorld* TravellingWorld, const FString& MapName)
{
	if (TravellingWorld == GetWorld())
	{
		SaveRoster();
		for (UBotComponent* Bot : GetBots())
		{
			Bot->PrepareForTravel();
		}
	}
}

void UBotsSubsystem::HandlePreLoadMap(const FWorldContext& WorldContext, const FString& MapName)
{
	if (WorldContext.World() == GetWorld())
	{
		SaveRoster();
	}
}

void UBotsSubsystem::SaveRoster() const
{
	UBotRoster* Roster = GetRoster();
	if (!Roster || GetWorld()->GetNetMode() == NM_Client)
	{
		return;
	}

	UBotGameAdapter* Adapter = GetWorldAdapter();
	TArray<FBotRosterEntry> Entries;
	for (const AController* Controller : SpawnedControllers)
	{
		if (IsValid(Controller) && Controller->PlayerState)
		{
			Entries.Add({ Controller->PlayerState->GetPlayerName(), Adapter->GetTeam(Controller->PlayerState) });
		}
	}
	UE_LOGF(LogGameplayBots, Display, "Saved %d bots to the roster for the next map", Entries.Num());
	Roster->SetEntries(MoveTemp(Entries));
}

TSet<FString> UBotsSubsystem::AdoptTravelledBots()
{
	// Seamless travel keeps PlayerStates and so their bot controllers: they rejoin this map's game instead of being respawned
	TSet<FString> TravelledNames;
	UBotGameAdapter* Adapter = GetWorldAdapter();
	for (TActorIterator<AController> It(GetWorld()); It; ++It)
	{
		AController* Controller = *It;
		UBotComponent* Bot = Controller->FindComponentByClass<UBotComponent>();
		if (!Bot || Bots.Contains(Bot))
		{
			continue;
		}

		Bots.Add(Bot);
		NextBotIndex = FMath::Max(NextBotIndex, Bot->GetBotIndex() + 1);
		if (Bot->IsAdopted())
		{
			// A player taken over for a test: the game already brought it into this map
			Bot->RejoinWorld();
			UE_LOGF(LogGameplayBots, Display, "Kept adopted bot %d across travel: %ls", Bot->GetBotIndex(), *Controller->GetName());
			continue;
		}
		SpawnedControllers.Add(Controller);
		const int32 Team = Adapter->JoinTeam(Controller, Adapter->GetTeam(Controller->PlayerState));
		// After seamless travel the engine starts only player controllers (HandleStartingNewPlayer): AI controllers arrive without a pawn
		if (!Controller->GetPawn())
		{
			Adapter->SpawnPawnForBot(Controller, Bot->GetBotIndex());
		}
		Bot->RejoinWorld();
		if (Controller->PlayerState)
		{
			TravelledNames.Add(Controller->PlayerState->GetPlayerName());
		}
		UE_LOGF(LogGameplayBots, Display, "Adopted travelled bot %d: %ls, team %d, pawn %ls", Bot->GetBotIndex(), *Controller->GetName(), Team, *GetNameSafe(Controller->GetPawn()));
	}
	return TravelledNames;
}

void UBotsSubsystem::RestoreRoster(const TSet<FString>& SkipNames)
{
	const TArray<FBotRosterEntry> Entries = GetRoster()->GetEntries();
	UBotGameAdapter* Adapter = GetWorldAdapter();

	// The game may give a rejoining team a new id: teammates follow the first bot of their old team
	TMap<int32, int32> TeamRemap;
	int32 Restored = 0;
	for (const FBotRosterEntry& Entry : Entries)
	{
		if (SkipNames.Contains(Entry.Name))
		{
			continue;
		}
		++Restored;
		const int32* Remapped = TeamRemap.Find(Entry.Team);
		const int32 RequestedTeam = Entry.Team < 0 ? UBotGameAdapter::AutoTeam : Remapped ? *Remapped : Entry.Team;
		const AController* Controller = SpawnBot(*Adapter, RequestedTeam, Entry.Name);
		if (Controller && Entry.Team >= 0 && !Remapped)
		{
			TeamRemap.Add(Entry.Team, Adapter->GetTeam(Controller->PlayerState));
		}
	}
	UE_LOGF(LogGameplayBots, Display, "Restored %d bots from the roster (%d travelled with the map change)", Restored, SkipNames.Num());
}

UBotGameAdapter* UBotsSubsystem::GetWorldAdapter() const
{
	UObject* WorldContext = nullptr;
	UBotGameAdapter* Adapter = nullptr;
	ResolveConfiguration(nullptr, WorldContext, Adapter);
	return Adapter;
}

void UBotsSubsystem::LoadConfigurations()
{
	Configurations.Reset();

	const IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FAssetData> ConfigurationAssets;
	AssetRegistry.GetAssetsByClass(UBotConfiguration::StaticClass()->GetClassPathName(), ConfigurationAssets, true);
	for (const FAssetData& AssetData : ConfigurationAssets)
	{
		AddConfiguration(Cast<UBotConfiguration>(AssetData.GetAsset()));
	}
	Algo::StableSortBy(Configurations, &UBotConfiguration::Priority, TGreater<>());

#if !UE_BUILD_SHIPPING
	FString CommandLineConfigurationPath;
	if (FParse::Value(FCommandLine::Get(), TEXT("-BotConfig="), CommandLineConfigurationPath))
	{
		const UBotConfiguration* Asset = LoadObject<UBotConfiguration>(nullptr, *CommandLineConfigurationPath);
		CommandLineConfiguration = Asset ? DuplicateConfiguration(*Asset) : nullptr;
		bCommandLineConfigurationFailed = !CommandLineConfiguration;
		UE_CLOGF(bCommandLineConfigurationFailed, LogGameplayBots, Error, "-BotConfig=%ls did not load a UBotConfiguration: bots get no configuration",
			*CommandLineConfigurationPath);
	}
#endif

	for (const UBotConfiguration* Configuration : Configurations)
	{
		UE_LOGF(LogGameplayBots, Display, "Bot configuration %ls: context %ls, priority %d, %d behaviors",
			*Configuration->GetName(), *Configuration->ContextClass.ToString(), Configuration->Priority, Configuration->Behaviors.Num());
	}
}

void UBotsSubsystem::StartContextRefreshTriggers()
{
	if (const UBotGameAdapter* Adapter = GetWorldAdapter())
	{
		ContextRefreshTriggers = Adapter->ContextRefreshTriggers;
		ContextRefreshTriggers.Remove(nullptr);
	}
	for (UBotContextRefreshTrigger* Trigger : ContextRefreshTriggers)
	{
		Trigger->StartListening();
	}
}

void UBotsSubsystem::RefreshAllContexts()
{
	for (UBotComponent* Bot : GetBots())
	{
		Bot->RefreshContext();
	}
}

void UBotsSubsystem::AddConfiguration(const UBotConfiguration* Asset)
{
	if (!Asset)
	{
		return;
	}
	if (Asset->ContextClass.IsNull())
	{
		UE_CLOGF(!Asset->GameAdapter, LogGameplayBots, Warning, "Bot configuration %ls has no ContextClass and is ignored", *Asset->GetName());
		UE_CLOGF(Asset->GameAdapter, LogGameplayBots, Warning, "Bot configuration %ls has no ContextClass: it never matches, it only supplies its game adapter when no matching configuration has one",
			*Asset->GetName());
		if (!Asset->GameAdapter)
		{
			return;
		}
	}

	Asset->ContextClass.LoadSynchronous();
	Configurations.Add(DuplicateConfiguration(*Asset));
}

UBotConfiguration* UBotsSubsystem::DuplicateConfiguration(const UBotConfiguration& Asset)
{
	// Assets in different folders can share a name; a copy under a taken name would replace the first copy in place
	const bool bNameTaken = StaticFindObjectFast(nullptr, this, Asset.GetFName()) != nullptr;
	const FName CopyName = bNameTaken ? MakeUniqueObjectName(this, Asset.GetClass(), Asset.GetFName()) : Asset.GetFName();
	return DuplicateObject<UBotConfiguration>(&Asset, this, CopyName);
}

UBotConfiguration* UBotsSubsystem::ResolveConfiguration(UBotComponent* Bot, UObject*& OutContext, UBotGameAdapter*& OutAdapter) const
{
	OutContext = nullptr;
	OutAdapter = nullptr;
	UBotConfiguration* Winner = nullptr;
	bool bWinnerChosen = bCommandLineConfigurationFailed;

	if (CommandLineConfiguration)
	{
		Winner = CommandLineConfiguration;
		bWinnerChosen = true;
		CommandLineConfiguration->TryMatch(Bot, OutContext);
		OutAdapter = CommandLineConfiguration->GameAdapter;
	}

	for (UBotConfiguration* Configuration : Configurations)
	{
		if (bWinnerChosen && OutAdapter)
		{
			break;
		}

		UObject* MatchedContext = nullptr;
		if (!Configuration->TryMatch(Bot, MatchedContext))
		{
			continue;
		}
		if (!bWinnerChosen)
		{
			Winner = Configuration;
			bWinnerChosen = true;
			OutContext = MatchedContext;
		}
		if (!OutAdapter)
		{
			OutAdapter = Configuration->GameAdapter;
		}
	}

	if (!OutAdapter)
	{
		// Configurations without a context class never match; the first with an adapter is the game's fallback
		const TObjectPtr<UBotConfiguration>* AdapterOnly = Configurations.FindByPredicate([](const UBotConfiguration* Configuration)
		{
			return Configuration->ContextClass.IsNull() && Configuration->GameAdapter;
		});
		OutAdapter = AdapterOnly ? (*AdapterOnly)->GameAdapter : DefaultAdapter;
	}
	return Winner;
}

TArray<AController*> UBotsSubsystem::SpawnBots(int32 Count, int32 Team)
{
	TArray<AController*> Spawned;
	UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_Client)
	{
		UE_LOGF(LogGameplayBots, Error, "SpawnBots must run on the server");
		return Spawned;
	}

	UBotGameAdapter* Adapter = GetWorldAdapter();
	for (int32 Iteration = 0; Iteration < Count; ++Iteration)
	{
		AController* Controller = SpawnBot(*Adapter, Team, FString());
		if (!Controller)
		{
			continue;
		}
		Spawned.Add(Controller);

		const int32 JoinedTeam = Adapter->GetTeam(Controller->PlayerState);
		if (Team == UBotGameAdapter::NewTeam && JoinedTeam >= 0)
		{
			Team = JoinedTeam;
		}
	}
	return Spawned;
}

TArray<AController*> UBotsSubsystem::EnsureTeams(int32 TeamCount, int32 PlayersPerTeam)
{
	TArray<AController*> Spawned;
	TMap<int32, int32> TeamSizes = GetTeamSizes();
	TeamSizes.KeySort(TLess<int32>());

	int32 TeamsSeen = 0;
	for (const TPair<int32, int32>& TeamSize : TeamSizes)
	{
		if (TeamsSeen >= TeamCount)
		{
			UE_LOGF(LogGameplayBots, Warning, "EnsureTeams: %d teams exist, more than %d; none are removed", TeamSizes.Num(), TeamCount);
			break;
		}
		++TeamsSeen;
		Spawned.Append(SpawnBots(PlayersPerTeam - TeamSize.Value, TeamSize.Key));
	}
	for (; TeamsSeen < TeamCount; ++TeamsSeen)
	{
		Spawned.Append(SpawnBots(PlayersPerTeam, UBotGameAdapter::NewTeam));
	}

	UE_LOGF(LogGameplayBots, Display, "EnsureTeams(%d, %d): spawned %d bots\n%ls", TeamCount, PlayersPerTeam, Spawned.Num(), *DescribeTeams());
	return Spawned;
}

TMap<int32, int32> UBotsSubsystem::GetTeamSizes() const
{
	TMap<int32, int32> TeamSizes;
	const AGameStateBase* GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	if (!GameState)
	{
		return TeamSizes;
	}

	UBotGameAdapter* Adapter = GetWorldAdapter();
	for (APlayerState* Player : GameState->PlayerArray)
	{
		const int32 Team = Player && !Player->IsOnlyASpectator() ? Adapter->GetTeam(Player) : INDEX_NONE;
		if (Team >= 0)
		{
			++TeamSizes.FindOrAdd(Team);
		}
	}
	return TeamSizes;
}

AController* UBotsSubsystem::SpawnBot(UBotGameAdapter& Adapter, int32 Team, const FString& Name)
{
	const int32 BotIndex = NextBotIndex++;
	AController* Controller = SpawnBotController(Adapter, BotIndex, Name);
	if (!Controller)
	{
		return nullptr;
	}

	Adapter.ConfigureBot(Controller, BotIndex);
	const int32 JoinedTeam = Adapter.JoinTeam(Controller, Team);
	Adapter.SpawnPawnForBot(Controller, BotIndex);
	AddBotComponent(Controller)->InitializeBot(BotIndex);
	SpawnedControllers.Add(Controller);
	UE_LOGF(LogGameplayBots, Display, "Spawned bot %d: %ls, team %d (asked %d), pawn %ls",
		BotIndex, *Controller->GetName(), JoinedTeam, Team, *GetNameSafe(Controller->GetPawn()));
	return Controller;
}

AController* UBotsSubsystem::SpawnBotController(const UBotGameAdapter& Adapter, int32 BotIndex, const FString& Name)
{
	UClass* ControllerClass = Adapter.BotControllerClass ? Adapter.BotControllerClass.Get() : AAIController::StaticClass();
	AController* Controller = GetWorld()->SpawnActorDeferred<AController>(ControllerClass, FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Controller)
	{
		UE_LOGF(LogGameplayBots, Error, "Could not spawn bot controller %ls", *GetNameSafe(ControllerClass));
		return nullptr;
	}

	if (AAIController* AIController = Cast<AAIController>(Controller))
	{
		AIController->bWantsPlayerState = true;
	}
	Controller->FinishSpawning(FTransform::Identity);

	if (APlayerState* PlayerState = Controller->PlayerState)
	{
		// Players get theirs when the game session registers them; games and UI tell players apart by it
		const AGameModeBase* GameMode = GetWorld()->GetAuthGameMode();
		if (GameMode && GameMode->GameSession)
		{
			PlayerState->SetPlayerId(GameMode->GameSession->GetNextPlayerID());
		}
		PlayerState->SetPlayerName(Name.IsEmpty() ? FString::Printf(TEXT("Bot%02d"), BotIndex) : Name);
		PlayerState->SetIsABot(true);
	}
	return Controller;
}

UBotComponent* UBotsSubsystem::AdoptController(AController* Controller)
{
	if (!Controller)
	{
		return nullptr;
	}
	UBotComponent* Bot = Controller->FindComponentByClass<UBotComponent>();
	if (Bot && Bots.Contains(Bot))
	{
		return Bot;
	}

	if (Bot)
	{
		Bots.Add(Bot);
	}
	else
	{
		Bot = AddBotComponent(Controller);
	}
	Bot->InitializeBot(NextBotIndex++, true);
	UE_LOGF(LogGameplayBots, Display, "Adopted %ls as bot %d", *Controller->GetName(), Bot->GetBotIndex());
	return Bot;
}

bool UBotsSubsystem::ReleaseController(AController* Controller)
{
	UBotComponent* Bot = Controller ? Controller->FindComponentByClass<UBotComponent>() : nullptr;
	if (!Bot || !Bot->IsAdopted())
	{
		return false;
	}

	UE_LOGF(LogGameplayBots, Display, "Released bot %d: %ls", Bot->GetBotIndex(), *Controller->GetName());
	Bots.Remove(Bot);
	ReleaseTarget(Bot);
	// Ends the behavior and shuts the features down (EndPlay)
	Bot->DestroyComponent();
	return true;
}

UBotComponent* UBotsSubsystem::AddBotComponent(AController* Controller)
{
	UBotComponent* Bot = NewObject<UBotComponent>(Controller, TEXT("BotComponent"));
	Bot->RegisterComponent();
	Bots.Add(Bot);
	return Bot;
}

void UBotsSubsystem::RemoveSpawnedBots()
{
	UBotGameAdapter* Adapter = GetWorldAdapter();
	for (AController* Controller : SpawnedControllers)
	{
		if (!IsValid(Controller))
		{
			continue;
		}
		Adapter->LeaveGame(Controller);
		if (APawn* Pawn = Controller->GetPawn())
		{
			Pawn->Destroy();
		}
		Controller->Destroy();
	}
	SpawnedControllers.Reset();
	if (UBotRoster* Roster = GetRoster())
	{
		Roster->Clear();
	}
	Bots.RemoveAll([](const UBotComponent* Bot) { return !IsValid(Bot) || !IsValid(Bot->GetOwner()) || Bot->GetOwner()->IsActorBeingDestroyed(); });
}

TArray<UBotComponent*> UBotsSubsystem::GetBots() const
{
	TArray<UBotComponent*> ValidBots;
	for (UBotComponent* Bot : Bots)
	{
		if (IsValid(Bot))
		{
			ValidBots.Add(Bot);
		}
	}
	return ValidBots;
}

FString UBotsSubsystem::DescribeBots() const
{
	TArray<FString> Lines;
	for (const UBotComponent* Bot : GetBots())
	{
		Lines.Add(Bot->DescribeState());
	}
	return Lines.IsEmpty() ? TEXT("No bots") : FString::Join(Lines, TEXT("\n"));
}

FString UBotsSubsystem::DescribeTeams() const
{
	TMap<int32, int32> TeamSizes = GetTeamSizes();
	TeamSizes.KeySort(TLess<int32>());
	TArray<FString> Lines;
	for (const TPair<int32, int32>& TeamSize : TeamSizes)
	{
		Lines.Add(FString::Printf(TEXT("Team %d: %d players"), TeamSize.Key, TeamSize.Value));
	}
	return Lines.IsEmpty() ? TEXT("No teams") : FString::Join(Lines, TEXT("\n"));
}

namespace GameplayBots
{
	static UBotsSubsystem* GetServerSubsystem(UWorld* World)
	{
		UBotsSubsystem* Subsystem = World ? World->GetSubsystem<UBotsSubsystem>() : nullptr;
		UE_CLOGF(!Subsystem, LogGameplayBots, Error, "No bots subsystem in this world (game worlds only)");
		return Subsystem;
	}

	static FAutoConsoleCommandWithWorldAndArgs SpawnCommand(
		TEXT("GameplayBots.Spawn"),
		TEXT("GameplayBots.Spawn [Count=1] [Team=-1]: spawn bots that follow the active UBotConfiguration (Team -1 = the game picks, -2 = one new team)"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
		{
			if (UBotsSubsystem* Subsystem = GetServerSubsystem(World))
			{
				Subsystem->SpawnBots(Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 1, Args.Num() > 1 ? FCString::Atoi(*Args[1]) : UBotGameAdapter::AutoTeam);
			}
		}), ECVF_Cheat);

	static FAutoConsoleCommandWithWorldAndArgs EnsureTeamsCommand(
		TEXT("GameplayBots.EnsureTeams"),
		TEXT("GameplayBots.EnsureTeams <TeamCount> <PlayersPerTeam>: fill teams with bots, then add bot teams, until there are TeamCount teams of PlayersPerTeam"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
		{
			if (Args.Num() < 2)
			{
				UE_LOGF(LogGameplayBots, Error, "Usage: GameplayBots.EnsureTeams <TeamCount> <PlayersPerTeam>");
				return;
			}
			if (UBotsSubsystem* Subsystem = GetServerSubsystem(World))
			{
				Subsystem->EnsureTeams(FCString::Atoi(*Args[0]), FCString::Atoi(*Args[1]));
			}
		}), ECVF_Cheat);

	static FAutoConsoleCommandWithWorldAndArgs RemoveCommand(
		TEXT("GameplayBots.Remove"),
		TEXT("GameplayBots.Remove: destroy every spawned bot and its pawn"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
		{
			if (UBotsSubsystem* Subsystem = GetServerSubsystem(World))
			{
				Subsystem->RemoveSpawnedBots();
			}
		}), ECVF_Cheat);

	static FAutoConsoleCommandWithWorldAndArgs StatusCommand(
		TEXT("GameplayBots.Status"),
		TEXT("GameplayBots.Status: log every bot's configuration, context and behavior"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
		{
			if (UBotsSubsystem* Subsystem = GetServerSubsystem(World))
			{
				UE_LOGF(LogGameplayBots, Display, "%ls\n%ls", *Subsystem->DescribeBots(), *Subsystem->DescribeTeams());
			}
		}));
}
