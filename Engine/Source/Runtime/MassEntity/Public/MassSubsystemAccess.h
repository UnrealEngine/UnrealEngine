// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassSystemAccess.h"
#include "MassEntityTypes.h"
#include "MassRequirements.h"
#include "MassSystem.h"
#include "Subsystems/EngineSubsystem.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameInstance.h"

#if WITH_EDITOR
#include "Editor.h"
#include "EditorSubsystem.h"
#else
#include "Engine/Engine.h"
#endif // WITH_EDITOR

struct FMassEntityManager;

/**
 * World/engine-aware binding of UE::Mass::FSystemAccess. The access-tracking and instance-caching logic lives
 * in the base class; this type adds the subsystem-fetching helpers that need the Engine module (world,
 * game instance, local player, editor).
 */
struct FMassSubsystemAccess : UE::Mass::FSystemAccess
{
	MASSENTITY_API explicit FMassSubsystemAccess(FMassEntityManager* InEntityManager = nullptr);

	UE_DEPRECATED(5.8, "Use FMassSubsystemAccess(FMassEntityManager*) constructor instead. "
		"FMassSubsystemAccess no longer stores a UWorld* directly.")
	MASSENTITY_API explicit FMassSubsystemAccess(UWorld* InWorld);

	//-----------------------------------------------------------------------------
	// Statically-typed subsystems
	//-----------------------------------------------------------------------------
	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	T* GetMutableSubsystem()
	{
		return GetMutableSystem<T>();
	}

	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	T& GetMutableSubsystemChecked()
	{
		return GetMutableSystemChecked<T>();
	}

	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	const T* GetSubsystem()
	{
		return GetSystem<T>();
	}

	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	const T& GetSubsystemChecked()
	{
		return GetSystemChecked<T>();
	}

	//-----------------------------------------------------------------------------
	// UClass-provided subsystems
	//-----------------------------------------------------------------------------
	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	T* GetMutableSubsystem(const TSubclassOf<USubsystem> SubsystemClass)
	{
		return GetMutableSystem<T>(SubsystemClass.Get());
	}

	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	T& GetMutableSubsystemChecked(const TSubclassOf<USubsystem> SubsystemClass)
	{
		return GetMutableSystemChecked<T>(SubsystemClass.Get());
	}

	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	const T* GetSubsystem(const TSubclassOf<USubsystem> SubsystemClass)
	{
		return GetSystem<T>(SubsystemClass.Get());
	}

	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	const T& GetSubsystemChecked(const TSubclassOf<USubsystem> SubsystemClass)
	{
		return GetSystemChecked<T>(SubsystemClass.Get());
	}

	//-----------------------------------------------------------------------------
	// remaining Subsystem-themed API, forwarding to the System-themed base implementations
	//-----------------------------------------------------------------------------
	bool CacheSubsystemRequirements(const FMassSubsystemRequirements& SubsystemRequirements)
	{
		return CacheSystemRequirements(SubsystemRequirements);
	}

	void SetSubsystemRequirements(const FMassSubsystemRequirements& SubsystemRequirements)
	{
		SetSystemRequirements(SubsystemRequirements);
	}

	void GetSubsystemRequirementBits(FMassSystemBitSet& OutConstSubsystemsBitSet, FMassSystemBitSet& OutMutableSubsystemsBitSet)
	{
		GetSystemRequirementBits(OutConstSubsystemsBitSet, OutMutableSubsystemsBitSet);
	}

	void SetSubsystemRequirementBits(const FMassSystemBitSet& InConstSubsystemsBitSet, const FMassSystemBitSet& InMutableSubsystemsBitSet)
	{
		SetSystemRequirementBits(InConstSubsystemsBitSet, InMutableSubsystemsBitSet);
	}

	/**
	 * Static helpers for fetching subsystem instances of the various USubsystem categories. The Mass
	 * system-access path (FMassExecutionContext's typed getters) no longer routes through the templated
	 * overloads - it resolves instances via UE::Mass::ResolveSystemInstanceHook - so specializing these
	 * templates does not affect it; the deprecation turns that silent behavior loss into a compile-time
	 * signal for code that did specialize them.
	 */
	template<typename T>
	UE_DEPRECATED_FORGAME(5.9, "The Mass subsystem access path no longer consults DoesRequireWorld; specializations have no effect.")
	static constexpr bool DoesRequireWorld()
	{
		constexpr bool bIsWorldSubsystem = TIsDerivedFrom<T, UWorldSubsystem>::IsDerived;
		constexpr bool bIsGameInstanceSubsystem = TIsDerivedFrom<T, UGameInstanceSubsystem>::IsDerived;
		constexpr bool bIsLocalPlayerSubsystem = TIsDerivedFrom<T, ULocalPlayerSubsystem>::IsDerived;

		return (bIsWorldSubsystem || bIsGameInstanceSubsystem || bIsLocalPlayerSubsystem);
	}

	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	UE_DEPRECATED_FORGAME(5.9, "The Mass subsystem access path no longer consults FetchSubsystemInstance<T>; specializations have no effect."
		" Bind UE::Mass::ResolveSystemInstanceHook-level behavior instead.")
	static T* FetchSubsystemInstance(UWorld* World)
	{
		check(World);
		if constexpr (TIsDerivedFrom<T, UWorldSubsystem>::IsDerived)
		{
			return UWorld::GetSubsystem<T>(World);
		}
		else if constexpr (TIsDerivedFrom<T, UGameInstanceSubsystem>::IsDerived)
		{
			return UGameInstance::GetSubsystem<T>(World->GetGameInstance());
		}
		else if constexpr (TIsDerivedFrom<T, ULocalPlayerSubsystem>::IsDerived)
		{
			// note that this default implementation will work only for the first player in a local-coop game
			return ULocalPlayer::GetSubsystem<T>(World->GetFirstLocalPlayerFromController());
		}
		else
		{
			checkf(false, TEXT("FMassSubsystemAccess::FetchSubsystemInstance: Unhandled world-related USubsystem class %s"), *T::StaticClass()->GetName());
		}
	}

	template<typename T, typename = typename TEnableIf<TIsDerivedFrom<T, USubsystem>::IsDerived>::Type>
	UE_DEPRECATED_FORGAME(5.9, "The Mass subsystem access path no longer consults FetchSubsystemInstance<T>; specializations have no effect."
		" Bind UE::Mass::ResolveSystemInstanceHook-level behavior instead.")
	static T* FetchSubsystemInstance()
	{
		if constexpr (TIsDerivedFrom<T, UEngineSubsystem>::IsDerived)
		{
			return GEngine->GetEngineSubsystem<T>();
		}
#if WITH_EDITOR
		else if constexpr (TIsDerivedFrom<T, UEditorSubsystem>::IsDerived)
		{
			return GEditor->GetEditorSubsystem<T>();
		}
#endif // WITH_EDITOR
		else
		{
			checkf(false, TEXT("FMassSubsystemAccess::FetchSubsystemInstance: Unhandled world-less USubsystem class %s"), *T::StaticClass()->GetName());
		}
	}

	static MASSENTITY_API USubsystem* FetchSubsystemInstance(UWorld* World, TSubclassOf<USubsystem> SubsystemClass);

protected:
	MASSENTITY_API UWorld* GetWorld() const;
};
