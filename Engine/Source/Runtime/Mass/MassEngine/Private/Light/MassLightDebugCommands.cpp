// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING

#include "Containers/Ticker.h"
#include "Engine/EngineTypes.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Light/MassEngineLightFragments.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassEngineTypes.h"
#include "MassEntitySubsystem.h"
#include "MassSignalSubsystem.h"
#include "Misc/NotNull.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceNull.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "UObject/ReflectedTypeAccessors.h"

// Console commands for exercising the pure-Mass light path without content.
// The change commands act on every entity carrying FMassLightFragment, whoever authored it: an owner such as a SceneGraph component overwrites the poke on its next publish.
// DestroyAll removes only the entities SpawnTestGrid created, because destroying an owned entity behind its owner's back leaves the owner writing to a dead handle.
namespace UE::MassEngine::Light::Debug
{
	FMassEntityManager* GetEntityManager(UWorld* World)
	{
		UMassEntitySubsystem* EntitySubsystem = World ? World->GetSubsystem<UMassEntitySubsystem>() : nullptr;
		return EntitySubsystem ? &EntitySubsystem->GetMutableEntityManager() : nullptr;
	}

	// The entities SpawnTestGrid created, per world, so DestroyAll never touches a light some other system owns.
	TMap<FObjectKey, TArray<FMassEntityHandle>> GSpawnedGridEntities;

	// Gathered before any mutation so the callers never iterate a chunk they are changing.
	// Only complete lights: the change commands write the radiance and transform fragments of what they collect.
	TArray<FMassEntityHandle> CollectLightEntities(FMassEntityManager& EntityManager)
	{
		FMassEntityQuery Query(EntityManager.AsShared());
		Query.AddRequirement<FMassLightFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FMassLightRadianceFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);

		TArray<FMassEntityHandle> Entities;
		FMassExecutionContext Context(EntityManager);
		Query.ForEachEntityChunk(Context,
			[&Entities](FMassExecutionContext& ChunkContext)
			{
				Entities.Append(ChunkContext.GetEntities());
			});
		return Entities;
	}

	// Height of the grid above the surface it lights, within the attenuation radius the grid uses.
	constexpr double GridHeightCm = 300.0;

	// The grid lands on whatever the view is looking at, or failing that on the surface below a point in front of the view.
	// Without any surface it floats in front of the view as a last resort.
	FTransform GetSpawnOrigin(const TNotNull<UWorld*> World)
	{
		const APlayerController* PlayerController = World->GetFirstPlayerController();
		if (!PlayerController)
		{
			return FTransform::Identity;
		}

		FVector ViewLocation = FVector::ZeroVector;
		FRotator ViewRotation = FRotator::ZeroRotator;
		PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
		const FVector AimPoint = ViewLocation + ViewRotation.Vector() * 500.0;

		FHitResult Hit;
		const bool bHit = World->LineTraceSingleByChannel(Hit, ViewLocation, ViewLocation + ViewRotation.Vector() * 100000.0, ECC_Visibility)
			|| World->LineTraceSingleByChannel(Hit, AimPoint, AimPoint - FVector(0.0, 0.0, 100000.0), ECC_Visibility);
		if (bHit)
		{
			// Pointing straight down, the axis spot and rect lights emit along.
			return FTransform(FRotator(-90.0, 0.0, 0.0), Hit.ImpactPoint + FVector(0.0, 0.0, GridHeightCm));
		}
		return FTransform(ViewRotation, AimPoint);
	}

	EMassLightType ParseLightType(const TArray<FString>& Args, const int32 ArgIndex, FOutputDevice& Output)
	{
		if (!Args.IsValidIndex(ArgIndex))
		{
			return EMassLightType::Point;
		}
		const int64 Value = StaticEnum<EMassLightType>()->GetValueByNameString(Args[ArgIndex]);
		if (Value == INDEX_NONE)
		{
			Output.Logf(ELogVerbosity::Warning, TEXT("Unknown light type '%s'; expected Point, Spot or Rect. Spawning point lights."), *Args[ArgIndex]);
			return EMassLightType::Point;
		}
		return static_cast<EMassLightType>(Value);
	}

	void SpawnTestGrid(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		FMassEntityManager* EntityManager = GetEntityManager(World);
		if (!EntityManager)
		{
			Output.Logf(ELogVerbosity::Error, TEXT("mass.debug.Light.SpawnTestGrid: no Mass entity manager in this world."));
			return;
		}

		const int32 Count = Args.IsValidIndex(0) ? FMath::Max(FCString::Atoi(*Args[0]), 1) : 16;
		const EMassLightType LightType = ParseLightType(Args, 1, Output);

		FMassLightFragment LightFragment;
		LightFragment.LightType = LightType;
		// Shadows off so the command measures proxy plumbing rather than shadow cost, and because D3D12 runs out of command lists past a few dozen shadowed lights.
		LightFragment.bCastDynamicShadow = false;

		FMassLightInfluenceFragment InfluenceFragment;
		InfluenceFragment.AttenuationRadius = 600.0f;

		// One batched creation, so a scaling run measures the light path rather than per-entity archetype churn.
		const FMassArchetypeHandle Archetype = EntityManager->CreateArchetype(
			{
				FTransformFragment::StaticStruct(),
				FMassLightFragment::StaticStruct(),
				FMassLightRadianceFragment::StaticStruct(),
				FMassLightInfluenceFragment::StaticStruct()
			});
		TArray<FMassEntityHandle> Entities;
		// The creation context holds the observers back until it goes out of scope, so the fragments below are set before any processor sees the entities.
		const TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager->BatchCreateEntities(Archetype, Count, Entities);

		const FTransform Origin = GetSpawnOrigin(World);
		const int32 SideLength = FMath::Max(FMath::CeilToInt(FMath::Sqrt(static_cast<float>(Count))), 1);
		constexpr double Spacing = 300.0;

		for (int32 Index = 0; Index < Entities.Num(); ++Index)
		{
			const FMassEntityHandle Entity = Entities[Index];
			const double OffsetX = static_cast<double>(Index % SideLength) * Spacing;
			const double OffsetY = static_cast<double>(Index / SideLength) * Spacing;
			EntityManager->GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform()
				= FTransform(Origin.GetRotation(), Origin.GetLocation() + FVector(OffsetX, OffsetY, 0.0));
			EntityManager->GetFragmentDataChecked<FMassLightFragment>(Entity) = LightFragment;
			EntityManager->GetFragmentDataChecked<FMassLightInfluenceFragment>(Entity) = InfluenceFragment;

			// Vary the hue so a grid of identical lights is still visually separable.
			FMassLightRadianceFragment& RadianceFragment = EntityManager->GetFragmentDataChecked<FMassLightRadianceFragment>(Entity);
			RadianceFragment.LightColor = FLinearColor::MakeFromHSV8(static_cast<uint8>((Index * 255) / Count), 200, 255);
		}

		// Worlds torn down without a DestroyAll leave their entry behind; drop those before adding to this world's.
		for (TMap<FObjectKey, TArray<FMassEntityHandle>>::TIterator It(GSpawnedGridEntities); It; ++It)
		{
			if (It.Key().ResolveObjectPtr() == nullptr)
			{
				It.RemoveCurrent();
			}
		}
		GSpawnedGridEntities.FindOrAdd(FObjectKey(World)).Append(Entities);
		Output.Logf(TEXT("mass.debug.Light.SpawnTestGrid: spawned %d Mass light entities."), Entities.Num());
	}

	void DestroyAll(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		FMassEntityManager* EntityManager = GetEntityManager(World);
		if (!EntityManager)
		{
			Output.Logf(ELogVerbosity::Error, TEXT("mass.debug.Light.DestroyAll: no Mass entity manager in this world."));
			return;
		}

		TArray<FMassEntityHandle> ToDestroy;
		GSpawnedGridEntities.RemoveAndCopyValue(FObjectKey(World), ToDestroy);
		// A grid entity may already be gone, through a level change or a destroy from elsewhere.
		ToDestroy.RemoveAll([EntityManager](const FMassEntityHandle Entity)
			{
				return !EntityManager->IsEntityValid(Entity);
			});
		EntityManager->BatchDestroyEntities(ToDestroy);
		Output.Logf(TEXT("mass.debug.Light.DestroyAll: destroyed %d Mass light entities spawned by mass.debug.Light.SpawnTestGrid."), ToDestroy.Num());
	}

	// Raises Signal on every light entity, after Mutate has run on each; the shared shape of the three change commands below.
	void SignalAllLights(const TCHAR* CommandName, UWorld* World, FOutputDevice& Output, const FName Signal, TFunctionRef<void(FMassEntityManager&, FMassEntityHandle)> Mutate)
	{
		FMassEntityManager* EntityManager = GetEntityManager(World);
		UMassSignalSubsystem* SignalSubsystem = World ? World->GetSubsystem<UMassSignalSubsystem>() : nullptr;
		if (!EntityManager || !SignalSubsystem)
		{
			Output.Logf(ELogVerbosity::Error, TEXT("%s: no Mass entity manager or signal subsystem in this world."), CommandName);
			return;
		}

		const TArray<FMassEntityHandle> Entities = CollectLightEntities(*EntityManager);
		if (Entities.IsEmpty())
		{
			Output.Logf(TEXT("%s: no Mass light entities in this world."), CommandName);
			return;
		}

		for (const FMassEntityHandle Entity : Entities)
		{
			Mutate(*EntityManager, Entity);
		}
		SignalSubsystem->SignalEntities(Signal, Entities);
		Output.Logf(TEXT("%s: signalled %d Mass light entities."), CommandName, Entities.Num());
	}

	void TouchRadiance(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		SignalAllLights(TEXT("mass.debug.Light.TouchRadiance"), World, Output, UE::Mass::Signals::LightDynamicPropertyChanged,
			[](FMassEntityManager& EntityManager, const FMassEntityHandle Entity)
			{
				FMassLightRadianceFragment& RadianceFragment = EntityManager.GetFragmentDataChecked<FMassLightRadianceFragment>(Entity);
				RadianceFragment.LightColor = FLinearColor::MakeRandomColor();
				RadianceFragment.Intensity *= 2.0f;
			});
	}

	void InvalidateOnce(UWorld* World, FOutputDevice& Output)
	{
		SignalAllLights(TEXT("mass.debug.Light.Invalidate"), World, Output, UE::Mass::Signals::LightRenderStateInvalidated,
			[](FMassEntityManager& EntityManager, const FMassEntityHandle Entity)
			{
				// A construction-time field with a visible effect on the floor pools and no shadow passes behind it.
				// Toggling shadows instead would turn every grid light into a shadow caster, and D3D12 runs out of command lists past a few dozen.
				FMassLightFragment& LightFragment = EntityManager.GetFragmentDataChecked<FMassLightFragment>(Entity);
				LightFragment.bUseInverseSquaredFalloff = !LightFragment.bUseInverseSquaredFalloff;
			});
	}

	// The repeat of the last Invalidate, so a scaling run measures the rebuild churn over many frames rather than one spike.
	FTSTicker::FDelegateHandle GInvalidateRepeatHandle;

	void Invalidate(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		InvalidateOnce(World, Output);

		FTSTicker::GetCoreTicker().RemoveTicker(GInvalidateRepeatHandle);
		const int32 RepeatFrames = (Args.IsValidIndex(0) ? FCString::Atoi(*Args[0]) : 1) - 1;
		if (RepeatFrames > 0)
		{
			Output.Logf(TEXT("mass.debug.Light.Invalidate: repeating on the next %d frames."), RepeatFrames);
			GInvalidateRepeatHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[WeakWorld = TWeakObjectPtr<UWorld>(World), FramesLeft = RepeatFrames](float) mutable
				{
					UWorld* TickWorld = WeakWorld.Get();
					if (!TickWorld)
					{
						return false;
					}
					FOutputDeviceNull Quiet;
					InvalidateOnce(TickWorld, Quiet);
					return --FramesLeft > 0;
				}));
		}
	}

	void Move(const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		const double OffsetCm = Args.IsValidIndex(0) ? FCString::Atod(*Args[0]) : 100.0;
		SignalAllLights(TEXT("mass.debug.Light.Move"), World, Output, UE::Mass::Signals::TransformChanged,
			[OffsetCm](FMassEntityManager& EntityManager, const FMassEntityHandle Entity)
			{
				EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity).GetMutableTransform().AddToTranslation(FVector(OffsetCm, 0.0, 0.0));
			});
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMassLightSpawnTestGridCmd(
	TEXT("mass.debug.Light.SpawnTestGrid"),
	TEXT("Spawns a grid of pure-Mass light entities 3 m above the surface below the view. Usage: mass.debug.Light.SpawnTestGrid [Count] [Point|Spot|Rect]"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&UE::MassEngine::Light::Debug::SpawnTestGrid));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMassLightDestroyAllCmd(
	TEXT("mass.debug.Light.DestroyAll"),
	TEXT("Destroys every Mass light entity that mass.debug.Light.SpawnTestGrid created in the world."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&UE::MassEngine::Light::Debug::DestroyAll));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMassLightTouchRadianceCmd(
	TEXT("mass.debug.Light.TouchRadiance"),
	TEXT("Randomises colour and doubles intensity on every Mass light entity, exercising the in-place radiance update."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&UE::MassEngine::Light::Debug::TouchRadiance));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMassLightInvalidateCmd(
	TEXT("mass.debug.Light.Invalidate"),
	TEXT("Toggles inverse-squared falloff on every Mass light entity, exercising the destroy and recreate path. Usage: mass.debug.Light.Invalidate [Frames=1]"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&UE::MassEngine::Light::Debug::Invalidate));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMassLightMoveCmd(
	TEXT("mass.debug.Light.Move"),
	TEXT("Moves every Mass light entity along X, exercising the in-place transform update. Usage: mass.debug.Light.Move [OffsetCm=100]"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&UE::MassEngine::Light::Debug::Move));

#endif // !UE_BUILD_SHIPPING
