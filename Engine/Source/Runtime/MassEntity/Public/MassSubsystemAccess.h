// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Mass/SystemAccess.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/Requirements.h"
#include "MassSystem.h"
#include "Subsystems/EngineSubsystem.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameInstance.h"

#include <type_traits>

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
	template<UE::CDerivedFrom<USubsystem> T>
	T* GetMutableSubsystem()
	{
		return GetMutableSystem<T>();
	}

	template<UE::CDerivedFrom<USubsystem> T>
	T& GetMutableSubsystemChecked()
	{
		return GetMutableSystemChecked<T>();
	}

	template<UE::CDerivedFrom<USubsystem> T>
	const T* GetSubsystem()
	{
		return GetSystem<T>();
	}

	template<UE::CDerivedFrom<USubsystem> T>
	const T& GetSubsystemChecked()
	{
		return GetSystemChecked<T>();
	}

	//-----------------------------------------------------------------------------
	// UClass-provided subsystems
	//-----------------------------------------------------------------------------
	template<UE::CDerivedFrom<USubsystem> T>
	T* GetMutableSubsystem(const TSubclassOf<USubsystem> SubsystemClass)
	{
		return GetMutableSystem<T>(SubsystemClass.Get());
	}

	template<UE::CDerivedFrom<USubsystem> T>
	T& GetMutableSubsystemChecked(const TSubclassOf<USubsystem> SubsystemClass)
	{
		return GetMutableSystemChecked<T>(SubsystemClass.Get());
	}

	template<UE::CDerivedFrom<USubsystem> T>
	const T* GetSubsystem(const TSubclassOf<USubsystem> SubsystemClass)
	{
		return GetSystem<T>(SubsystemClass.Get());
	}

	template<UE::CDerivedFrom<USubsystem> T>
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
		constexpr bool bIsWorldSubsystem = std::is_base_of_v<UWorldSubsystem, T>;
		constexpr bool bIsGameInstanceSubsystem = std::is_base_of_v<UGameInstanceSubsystem, T>;
		constexpr bool bIsLocalPlayerSubsystem = std::is_base_of_v<ULocalPlayerSubsystem, T>;

		return (bIsWorldSubsystem || bIsGameInstanceSubsystem || bIsLocalPlayerSubsystem);
	}

	template<UE::CDerivedFrom<USubsystem> T>
	UE_DEPRECATED_FORGAME(5.9, "The Mass subsystem access path no longer consults FetchSubsystemInstance<T>; specializations have no effect."
		" Bind UE::Mass::ResolveSystemInstanceHook-level behavior instead.")
	static T* FetchSubsystemInstance(UWorld* World)
	{
		check(World);
		if constexpr (std::is_base_of_v<UWorldSubsystem, T>)
		{
			return UWorld::GetSubsystem<T>(World);
		}
		else if constexpr (std::is_base_of_v<UGameInstanceSubsystem, T>)
		{
			return UGameInstance::GetSubsystem<T>(World->GetGameInstance());
		}
		else if constexpr (std::is_base_of_v<ULocalPlayerSubsystem, T>)
		{
			// note that this default implementation will work only for the first player in a local-coop game
			return ULocalPlayer::GetSubsystem<T>(World->GetFirstLocalPlayerFromController());
		}
		else
		{
			checkf(false, TEXT("FMassSubsystemAccess::FetchSubsystemInstance: Unhandled world-related USubsystem class %s"), *T::StaticClass()->GetName());
		}
	}

	template<UE::CDerivedFrom<USubsystem> T>
	UE_DEPRECATED_FORGAME(5.9, "The Mass subsystem access path no longer consults FetchSubsystemInstance<T>; specializations have no effect."
		" Bind UE::Mass::ResolveSystemInstanceHook-level behavior instead.")
	static T* FetchSubsystemInstance()
	{
		if constexpr (std::is_base_of_v<UEngineSubsystem, T>)
		{
			return GEngine->GetEngineSubsystem<T>();
		}
#if WITH_EDITOR
		else if constexpr (std::is_base_of_v<UEditorSubsystem, T>)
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
//-----------------------------------------------------------------------------
// FMassExecutionContext::SubsystemAccess - defined here (not in MassCore) because the deprecated return
// type is the Engine-side FMassSubsystemAccess. The member is the base type; the derived type adds no data
// nor virtual functions, so exposing it as the derived type is safe - guarded by the static_assert.
//-----------------------------------------------------------------------------
#include "Mass/ExecutionContext.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS
inline FMassSubsystemAccess& FMassExecutionContext::SubsystemAccess()
{
	static_assert(sizeof(FMassSubsystemAccess) == sizeof(UE::Mass::FSystemAccess)
		, "FMassSubsystemAccess must not add data members - FMassExecutionContext::SubsystemAccess relies on it");
	return static_cast<FMassSubsystemAccess&>(GetSystemAccess());
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
