// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/NavigationBakingVolume.h"
#include "Components/BrushComponent.h"
#include "Containers/Ticker.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavMesh/RecastNavMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigationBakingVolume)

#if WITH_EDITOR
namespace UE::Navigation::Private
{
	// Loading a map registers every volume in turn. Collect the worlds and refresh once on the next tick, so the
	// cost is one TActorIterator walk per world rather than one per volume.
	static TSet<TWeakObjectPtr<UWorld>> WorldsPendingBakingVolumeRefresh;
	static FTSTicker::FDelegateHandle BakingVolumeRefreshTickerHandle;

	static void FlushBakingVolumeRefresh()
	{
		// Take WorldsPendingBakingVolumeRefresh first. A refresh requested while flushing then lands in the next
		// tick rather than being cleared here, and an insertion cannot invalidate the loop below.
		TSet<TWeakObjectPtr<UWorld>> WorldsToRefresh = MoveTemp(WorldsPendingBakingVolumeRefresh);
		WorldsPendingBakingVolumeRefresh.Reset();

		for (const TWeakObjectPtr<UWorld>& WeakWorld : WorldsToRefresh)
		{
			UWorld* World = WeakWorld.Get();
			if (World == nullptr || World->bIsTearingDown)
			{
				continue;
			}

#if WITH_RECAST
			for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
			{
				It->RefreshBakingVolumeTiles();
			}
#endif // WITH_RECAST
		}
	}

	static void RequestBakingVolumeRefresh(UWorld* World)
	{
		// Refresh only in editor worlds, and not while one is tearing down, since the flush iterates other actors.
		if (World == nullptr || World->IsGameWorld() || World->bIsTearingDown)
		{
			return;
		}

		WorldsPendingBakingVolumeRefresh.Add(World);

		if (BakingVolumeRefreshTickerHandle.IsValid())
		{
			return;
		}

		BakingVolumeRefreshTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([](float /*DeltaTime*/)
			{
				BakingVolumeRefreshTickerHandle.Reset();
				FlushBakingVolumeRefresh();
				return false;
			}));
	}
}
#endif // WITH_EDITOR

ANavigationBakingVolume::ANavigationBakingVolume(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	GetBrushComponent()->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	GetBrushComponent()->Mobility = EComponentMobility::Static;

	BrushColor = FColor(100, 220, 120, 255);
	SupportedAgents.MarkInitialized();

	bColored = true;

#if WITH_EDITORONLY_DATA
	bIsSpatiallyLoaded = false;
#endif
}

void ANavigationBakingVolume::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();

#if WITH_EDITOR
	RequestNavigationRefresh();
#endif // WITH_EDITOR
}

void ANavigationBakingVolume::PostUnregisterAllComponents()
{
	Super::PostUnregisterAllComponents();

#if WITH_EDITOR
	RequestNavigationRefresh();
#endif // WITH_EDITOR
}

#if WITH_EDITOR

void ANavigationBakingVolume::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	RequestNavigationRefresh();
}

void ANavigationBakingVolume::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);

	// Refresh only when the drag ends, so dragging a volume does not rebuild tiles on every mouse move.
	if (bFinished)
	{
		RequestNavigationRefresh();
	}
}

void ANavigationBakingVolume::PostEditUndo()
{
	Super::PostEditUndo();
	RequestNavigationRefresh();
}

void ANavigationBakingVolume::RequestNavigationRefresh() const
{
	UE::Navigation::Private::RequestBakingVolumeRefresh(GetWorld());
}

void ANavigationBakingVolume::CancelPendingNavigationRefresh()
{
	using namespace UE::Navigation::Private;

	if (BakingVolumeRefreshTickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(BakingVolumeRefreshTickerHandle);
		BakingVolumeRefreshTickerHandle.Reset();
	}

	WorldsPendingBakingVolumeRefresh.Reset();
}

#endif // WITH_EDITOR
