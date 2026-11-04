// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotNavigationSubsystem.h"
#include "AI/NavigationSystemConfig.h"
#include "BotGameAdapter.h"
#include "BotMovementFeature.h"
#include "BotNavigationUpdateTrigger.h"
#include "BotsSubsystem.h"
#include "Components/BrushComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayBotsLog.h"
#include "HAL/IConsoleManager.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotNavigationSubsystem)

namespace GameplayBots
{
	static bool bRuntimeNavigation = false;
	static FAutoConsoleVariableRef CVarRuntimeNavigation(
		TEXT("GameplayBots.Nav.Runtime"),
		bRuntimeNavigation,
		TEXT("Build a navmesh when a game world without one begins play, as if its movement feature set bGenerateNavigationAtRuntime"));

	static bool bLockNavigation = true;
	static FAutoConsoleVariableRef CVarLockNavigation(
		TEXT("GameplayBots.Nav.Lock"),
		bLockNavigation,
		TEXT("Lock the runtime navmesh between update windows, so moving actors never trigger rebuilds (default true)"));

	static constexpr float UpdateRequestSettleSeconds = 0.5f;
	static constexpr float LockCheckIntervalSeconds = 0.5f;
	static constexpr double QuietSecondsBeforeLock = 2.0;
	static constexpr double MaxUpdateWindowSeconds = 5.0;

	static UNavigationSystemV1* GetNavigationSystem(UWorld* World)
	{
		return FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	}
}

UBotNavigationSubsystem* UBotNavigationSubsystem::Get(const UObject* WorldContextObject)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	return World ? World->GetSubsystem<UBotNavigationSubsystem>() : nullptr;
}

bool UBotNavigationSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBotNavigationSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	if (UBotsSubsystem* Bots = Collection.InitializeDependency<UBotsSubsystem>())
	{
		ConfigurationsLoadedHandle = Bots->OnConfigurationsLoaded.AddUObject(this, &UBotNavigationSubsystem::HandleConfigurationsLoaded);
	}
}

void UBotNavigationSubsystem::HandleConfigurationsLoaded()
{
	const UBotMovementFeature* WorldMovement = GetWorldMovement();
	if (GameplayBots::bRuntimeNavigation || (WorldMovement && WorldMovement->bGenerateNavigationAtRuntime))
	{
		EnableRuntimeNavigation(WorldMovement);
	}
}

const UBotMovementFeature* UBotNavigationSubsystem::GetWorldMovement() const
{
	const UBotsSubsystem* Bots = UBotsSubsystem::Get(this);
	const UBotGameAdapter* Adapter = Bots ? Bots->GetWorldAdapter() : nullptr;
	return Adapter ? Adapter->FindFeatureTemplate<UBotMovementFeature>() : nullptr;
}

void UBotNavigationSubsystem::EnableRuntimeNavigation(const UBotMovementFeature* WorldMovement)
{
	UWorld* World = GetWorld();
	if (IsRuntimeNavigationEnabled() || World->GetNetMode() == NM_Client)
	{
		return;
	}

	UNavigationSystemV1* NavigationSystem = GameplayBots::GetNavigationSystem(World);
	if (!NavigationSystem)
	{
		UE_LOGF(LogGameplayBots, Error, "Runtime navigation: %ls has no navigation system (World Settings > Navigation System Config is None)", *World->GetName());
		return;
	}
	if (NavigationSystem->GetDefaultNavDataInstance(FNavigationSystem::DontCreate))
	{
		UE_LOGF(LogGameplayBots, Display, "Runtime navigation: %ls already has navigation data, nothing to build", *World->GetName());
		return;
	}

	// Read by the navmesh when it registers, which happens when the bounds volume below is added
	if (UNavigationSystemConfig* Config = World->GetWorldSettings()->GetNavigationSystemConfig())
	{
		Config->DynamicRuntimeGenerationOverride = ENavConfigOverride::ForceEnabled;
	}

	StartListening(WorldMovement);
	NavigationSystem->OnNavigationGenerationFinishedDelegate.AddUniqueDynamic(this, &UBotNavigationSubsystem::HandleGenerationFinished);

	const FBox Bounds = CalculateNavigationBounds();
	UE_CLOGF(!Bounds.IsValid, LogGameplayBots, Warning, "Runtime navigation: no level bounds yet; the navmesh grows as levels are added");
	BuildStartTime = FPlatformTime::Seconds();
	SpawnBoundsVolume(Bounds);
}

FBox UBotNavigationSubsystem::CalculateNavigationBounds() const
{
	const UBotMovementFeature* WorldMovement = GetWorldMovement();
	return WorldMovement ? WorldMovement->GetNavigationBounds() : UBotMovementFeature::CalculateNavigationGeometryBounds(GetWorld());
}

void UBotNavigationSubsystem::SpawnBoundsVolume(const FBox& Bounds)
{
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.bDeferConstruction = true;
	SpawnParameters.ObjectFlags = RF_Transient;
	BoundsVolume = GetWorld()->SpawnActor<ANavMeshBoundsVolume>(ANavMeshBoundsVolume::StaticClass(), FTransform::Identity, SpawnParameters);
	if (!BoundsVolume)
	{
		UE_LOGF(LogGameplayBots, Error, "Runtime navigation: could not spawn a NavMeshBoundsVolume");
		return;
	}

	// A volume without a brush takes its bounds from the body setup, which also survives the navigation system's RebuildAll.
	// The volume is static and stays at the origin: the box is placed through its center instead.
	UBrushComponent* Brush = BoundsVolume->GetBrushComponent();
	Brush->BrushBodySetup = NewObject<UBodySetup>(Brush, NAME_None, RF_Transient);
	Brush->BrushBodySetup->AggGeom.BoxElems.AddDefaulted();
	CurrentBounds = Bounds;
	ApplyBounds(Bounds);
	BoundsVolume->FinishSpawning(FTransform::Identity);
	UE_LOGF(LogGameplayBots, Display, "Runtime navigation: building over %ls", *Bounds.ToString());
}

void UBotNavigationSubsystem::ApplyBounds(const FBox& Bounds)
{
	FKBoxElem& Box = BoundsVolume->GetBrushComponent()->BrushBodySetup->AggGeom.BoxElems[0];
	const FVector Size = Bounds.GetSize();
	Box.Center = Bounds.IsValid ? Bounds.GetCenter() : FVector::ZeroVector;
	Box.X = Size.X;
	Box.Y = Size.Y;
	Box.Z = Size.Z;
}

void UBotNavigationSubsystem::StartListening(const UBotMovementFeature* WorldMovement)
{
	if (WorldMovement)
	{
		UpdateTriggers = WorldMovement->NavigationUpdateTriggers;
		UpdateTriggers.Remove(nullptr);
	}
	else
	{
		UpdateTriggers.Add(NewObject<UBotNavigationUpdateTrigger_LevelsChanged>(this));
	}

	for (UBotNavigationUpdateTrigger* Trigger : UpdateTriggers)
	{
		Trigger->StartListening();
	}
	UE_CLOGF(UpdateTriggers.IsEmpty(), LogGameplayBots, Warning, "Runtime navigation: no update triggers; the navmesh stays as first built");
}

void UBotNavigationSubsystem::RequestUpdateWindow(const UObject* Requester)
{
	if (BoundsVolume)
	{
		LastUpdateRequester = GetNameSafe(Requester ? Requester->GetClass() : nullptr);
		GetWorld()->GetTimerManager().SetTimer(UpdateRequestTimer, FTimerDelegate::CreateUObject(this, &UBotNavigationSubsystem::OpenUpdateWindow), GameplayBots::UpdateRequestSettleSeconds, false);
	}
}

void UBotNavigationSubsystem::OpenUpdateWindow()
{
	UNavigationSystemV1* NavigationSystem = GameplayBots::GetNavigationSystem(GetWorld());
	if (!NavigationSystem || !BoundsVolume)
	{
		return;
	}

	// Grow only: a level that unloads leaves empty tiles, which cost nothing, and a level can briefly report no geometry
	const FBox Bounds = CurrentBounds + CalculateNavigationBounds();
	const bool bBoundsGrew = !Bounds.Equals(CurrentBounds);
	if (bBoundsGrew)
	{
		UE_LOGF(LogGameplayBots, Display, "Runtime navigation: bounds grew to %ls", *Bounds.ToString());
		CurrentBounds = Bounds;
		ApplyBounds(Bounds);
		BoundsVolume->GetBrushComponent()->UpdateBounds();
		NavigationSystem->OnNavigationBoundsUpdated(BoundsVolume);
	}

	// While unlocked the dynamic navmesh picks changes up by itself and locks again once quiet
	if (!bLocked)
	{
		return;
	}

	++UpdateWindowCount;
	BuildStartTime = FPlatformTime::Seconds();
	UpdateWindowOpenTime = bBoundsGrew ? 0.0 : BuildStartTime;
	if (bBoundsGrew)
	{
		UE_LOGF(LogGameplayBots, Display, "Runtime navigation: %ls requested an update and bounds grew, rebuilding over %ls", *LastUpdateRequester, *Bounds.ToString());
		Unlock(true);
	}
	else
	{
		UE_LOGF(LogGameplayBots, Display, "Runtime navigation: %ls opened update window %d, %d changes pending", *LastUpdateRequester, UpdateWindowCount, GetNumPendingChanges());
		Unlock(false);
	}
	StartLockCheck();
}

void UBotNavigationSubsystem::RequestRebuild()
{
	UNavigationSystemV1* NavigationSystem = GameplayBots::GetNavigationSystem(GetWorld());
	if (!NavigationSystem || !BoundsVolume)
	{
		return;
	}

	// Removing the lock is the public way to a full rebuild
	BuildStartTime = FPlatformTime::Seconds();
	UpdateWindowOpenTime = 0.0;
	if (!bLocked)
	{
		NavigationSystem->AddNavigationBuildLock(ENavigationBuildLock::Custom);
	}
	Unlock(true);
}

void UBotNavigationSubsystem::Unlock(bool bRebuild)
{
	bLocked = false;
	if (UNavigationSystemV1* NavigationSystem = GameplayBots::GetNavigationSystem(GetWorld()))
	{
		// Changes reported while locked stay queued as dirty areas; without a rebuild only those are rebuilt
		NavigationSystem->RemoveNavigationBuildLock(ENavigationBuildLock::Custom,
			bRebuild ? UNavigationSystemV1::ELockRemovalRebuildAction::Rebuild : UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
	}
}

int32 UBotNavigationSubsystem::GetNumPendingChanges() const
{
	const UNavigationSystemV1* NavigationSystem = GameplayBots::GetNavigationSystem(GetWorld());
	return NavigationSystem ? NavigationSystem->GetNumDirtyAreas() : 0;
}

void UBotNavigationSubsystem::HandleGenerationFinished(ANavigationData* NavData)
{
	// Also fires for navigation data the system drops (a duplicate agent) and per navigation data while others still build
	UNavigationSystemV1* NavigationSystem = GameplayBots::GetNavigationSystem(GetWorld());
	const bool bWholeBuildFinished = NavigationSystem && NavData == NavigationSystem->GetDefaultNavDataInstance() && !NavigationSystem->IsNavigationBuildInProgress();
	if (!bWholeBuildFinished)
	{
		return;
	}

	++BuildCount;
	LastBuildSeconds = FPlatformTime::Seconds() - BuildStartTime;
	const ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavData);
	UE_LOGF(LogGameplayBots, Display, "Runtime navigation: build %d finished in %.2fs, %d tiles",
		BuildCount, LastBuildSeconds, NavMesh ? NavMesh->GetNumActiveTiles() : 0);

	StartLockCheck();
}

void UBotNavigationSubsystem::StartLockCheck()
{
	if (GameplayBots::bLockNavigation && !bLocked)
	{
		LastNavigationActivityTime = FPlatformTime::Seconds();
		GetWorld()->GetTimerManager().SetTimer(LockCheckTimer, FTimerDelegate::CreateUObject(this, &UBotNavigationSubsystem::LockWhenQuiet), GameplayBots::LockCheckIntervalSeconds, true);
	}
}

void UBotNavigationSubsystem::LockWhenQuiet()
{
	// A level's geometry reaches the navigation octree over several frames after the level is added, so a build can finish
	// before all of it arrived. Locking then would drop the rest: lock only once nothing changed for a while.
	// Locking during a build would also pause it: the lock stops the async build tick.
	UWorld* World = GetWorld();
	UNavigationSystemV1* NavigationSystem = GameplayBots::GetNavigationSystem(World);
	if (!NavigationSystem || bLocked)
	{
		World->GetTimerManager().ClearTimer(LockCheckTimer);
		return;
	}

	// A match never goes quiet (doors, pickups, physics keep the build busy for minutes): an update window locks once it is old enough,
	// even mid-build. Finished tiles stay; the rest waits for the next window, which only opens while locked
	const double Now = FPlatformTime::Seconds();
	const bool bWindowExpired = UpdateWindowOpenTime > 0.0 && Now - UpdateWindowOpenTime >= GameplayBots::MaxUpdateWindowSeconds;
	const bool bNavigationBusy = !bWindowExpired
		&& (NavigationSystem->IsNavigationBuildInProgress() || NavigationSystem->GetNumDirtyAreas() > 0 || World->GetTimerManager().IsTimerActive(UpdateRequestTimer));
	if (bNavigationBusy)
	{
		LastNavigationActivityTime = Now;
		return;
	}
	if (!bWindowExpired && Now - LastNavigationActivityTime < GameplayBots::QuietSecondsBeforeLock)
	{
		return;
	}

	bLocked = true;
	UpdateWindowOpenTime = 0.0;
	NavigationSystem->AddNavigationBuildLock(ENavigationBuildLock::Custom);
	World->GetTimerManager().ClearTimer(LockCheckTimer);
	const ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavigationSystem->GetDefaultNavDataInstance());
	UE_LOGF(LogGameplayBots, Display, "Runtime navigation: locked with %d tiles", NavMesh ? NavMesh->GetNumActiveTiles() : 0);
}

FString UBotNavigationSubsystem::DescribeNavigation() const
{
	const UNavigationSystemV1* NavigationSystem = GameplayBots::GetNavigationSystem(GetWorld());
	const ANavigationData* NavData = NavigationSystem ? NavigationSystem->GetDefaultNavDataInstance() : nullptr;
	const ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavData);
	const FString NavDataText = NavData
		? FString::Printf(TEXT("%s (%s), %d tiles"), *NavData->GetName(), *UEnum::GetValueAsString(NavData->GetRuntimeGenerationMode()), NavMesh ? NavMesh->GetNumActiveTiles() : 0)
		: TEXT("none");

	if (!IsRuntimeNavigationEnabled())
	{
		return FString::Printf(TEXT("Navigation: %s; runtime navigation off"), *NavDataText);
	}
	return FString::Printf(TEXT("Navigation: %s; runtime builds %d, last %.2fs, update windows %d, %s, %d changes pending, %d triggers; bounds %s"),
		*NavDataText, BuildCount, LastBuildSeconds, UpdateWindowCount, bLocked ? TEXT("locked") : TEXT("unlocked"),
		GetNumPendingChanges(), UpdateTriggers.Num(), *CurrentBounds.ToString());
}

void UBotNavigationSubsystem::Deinitialize()
{
	if (UBotsSubsystem* Bots = UBotsSubsystem::Get(this))
	{
		Bots->OnConfigurationsLoaded.Remove(ConfigurationsLoadedHandle);
	}
	for (UBotNavigationUpdateTrigger* Trigger : UpdateTriggers)
	{
		Trigger->StopListening();
	}
	UpdateTriggers.Reset();
	Super::Deinitialize();
}

namespace GameplayBots
{
	static FAutoConsoleCommandWithWorldAndArgs NavStatusCommand(
		TEXT("GameplayBots.Nav.Status"),
		TEXT("GameplayBots.Nav.Status: log the navigation data, runtime builds and lock state"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
		{
			const UBotNavigationSubsystem* Navigation = World ? World->GetSubsystem<UBotNavigationSubsystem>() : nullptr;
			UE_LOGF(LogGameplayBots, Display, "%ls", Navigation ? *Navigation->DescribeNavigation() : TEXT("No bot navigation in this world (game worlds only)"));
		}));

	static UBotNavigationSubsystem* GetRuntimeNavigation(UWorld* World)
	{
		UBotNavigationSubsystem* Navigation = World ? World->GetSubsystem<UBotNavigationSubsystem>() : nullptr;
		UE_CLOGF(!Navigation, LogGameplayBots, Error, "No bot navigation in this world (game worlds only)");
		UE_CLOGF(Navigation && !Navigation->IsRuntimeNavigationEnabled(), LogGameplayBots, Error,
			"Runtime navigation is off in this world: enable GameplayBots.Nav.Runtime or the movement feature's bGenerateNavigationAtRuntime before play");
		return Navigation && Navigation->IsRuntimeNavigationEnabled() ? Navigation : nullptr;
	}

	static FAutoConsoleCommandWithWorldAndArgs NavRebuildCommand(
		TEXT("GameplayBots.Nav.Rebuild"),
		TEXT("GameplayBots.Nav.Rebuild: rebuild the runtime navmesh now (it locks again when done)"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
		{
			if (UBotNavigationSubsystem* Navigation = GetRuntimeNavigation(World))
			{
				Navigation->RequestRebuild();
			}
		}), ECVF_Cheat);

	static FAutoConsoleCommandWithWorldAndArgs NavUpdateCommand(
		TEXT("GameplayBots.Nav.Update"),
		TEXT("GameplayBots.Nav.Update: open an update window, applying the changes the locked navmesh skipped"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
		{
			if (UBotNavigationSubsystem* Navigation = GetRuntimeNavigation(World))
			{
				Navigation->RequestUpdateWindow(nullptr);
			}
		}), ECVF_Cheat);
}
