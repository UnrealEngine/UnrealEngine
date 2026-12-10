// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassSubsystemAccess.h"
#include "MassEntityHooks.h"
#include "Mass/EntityManager.h"
#include "Mass/TypeManager.h"


namespace UE::Mass::Private
{
	template<typename T>
	TSubclassOf<T> ConvertToSubsystemClass(TSubclassOf<USubsystem> SubsystemClass)
	{
		return *(reinterpret_cast<TSubclassOf<T>*>(&SubsystemClass));
	}

	/** Bound to UE::Mass::ResolveSystemInstanceHook: maps the system index back to the registered USubsystem
	 *  class via the type manager and fetches the live instance from the manager's world/engine context. */
	UObject* ResolveSystemInstance(FMassEntityManager& EntityManager, const int32 SystemIndex)
	{
		// FMassSystemBitSet stores FMassSystem-derived UScriptStruct* - need to look up the original USubsystem UClass*
		const UScriptStruct* SystemStruct = FMassSystemBitSet::GetTypeAtIndex(SystemIndex);
		checkSlow(SystemStruct);

		const UClass* FoundClass = EntityManager.GetTypeManager().FindSubsystemForSystemStruct(SystemStruct);
		if (FoundClass == nullptr)
		{
			// Unlike a world that simply doesn't provide a given system (a legitimate null), a wrapper struct
			// that's referenced by a live requirement bitset yet has no UClass registered with this manager's
			// type manager is a wiring bug (wrapper created against another manager, game-feature churn,
			// trait-override ordering) - and its downstream symptom is queries silently skipping their bodies.
			ensureMsgf(false, TEXT("No USubsystem UClass registered with this entity manager for FMassSystem wrapper %s"
				" - dependent processors will not run"), *GetNameSafe(SystemStruct));
			return nullptr;
		}
		TSubclassOf<USubsystem> SubsystemSubclass(const_cast<UClass*>(FoundClass));
		checkSlow(*SubsystemSubclass);

		return SubsystemSubclass
			? FMassSubsystemAccess::FetchSubsystemInstance(EntityManager.GetWorld(), SubsystemSubclass)
			: nullptr;
	}
} // namespace UE::Mass::Private

namespace UE::Mass
{
	void BindSystemAccessHooks()
	{
		ResolveSystemInstanceHook.store(&UE::Mass::Private::ResolveSystemInstance, std::memory_order_release);
	}

	void UnbindSystemAccessHooks()
	{
		ResolveSystemInstanceHook.store(nullptr, std::memory_order_release);
	}
} // namespace UE::Mass

//-----------------------------------------------------------------------------
// FMassSubsystemAccess
//-----------------------------------------------------------------------------
FMassSubsystemAccess::FMassSubsystemAccess(FMassEntityManager* InEntityManager)
	: FSystemAccess(InEntityManager)
{
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FMassSubsystemAccess::FMassSubsystemAccess(UWorld* InWorld)
	: FSystemAccess(nullptr)
{
	// Deprecated and non-functional: EntityManager is null, so subsystem caching will not work at runtime.
	// Warn once here, where the deprecated path is actually chosen, rather than on every subsequent access.
	ensureMsgf(false, TEXT("FMassSubsystemAccess(UWorld*) is deprecated and non-functional; "
		"use FMassSubsystemAccess(FMassEntityManager*) instead. Subsystem caching is disabled."));
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

UWorld* FMassSubsystemAccess::GetWorld() const
{
	return EntityManager ? EntityManager->GetWorld() : nullptr;
}

USubsystem* FMassSubsystemAccess::FetchSubsystemInstance(UWorld* World, TSubclassOf<USubsystem> SubsystemClass)
{
	QUICK_SCOPE_CYCLE_COUNTER(Mass_FetchSubsystemInstance);

	check(SubsystemClass);
	if (SubsystemClass->IsChildOf<UWorldSubsystem>())
	{
		return World
			? World->GetSubsystemBase(UE::Mass::Private::ConvertToSubsystemClass<UWorldSubsystem>(SubsystemClass))
			: nullptr;
	}
	if (SubsystemClass->IsChildOf<UEngineSubsystem>())
	{
		return GEngine
			? GEngine->GetEngineSubsystemBase(UE::Mass::Private::ConvertToSubsystemClass<UEngineSubsystem>(SubsystemClass))
			: nullptr;
	}
	if (SubsystemClass->IsChildOf<UGameInstanceSubsystem>())
	{
		return (World && World->GetGameInstance())
			? World->GetGameInstance()->GetSubsystemBase(UE::Mass::Private::ConvertToSubsystemClass<UGameInstanceSubsystem>(SubsystemClass))
			: nullptr;
	}
	if (SubsystemClass->IsChildOf<ULocalPlayerSubsystem>())
	{
		const ULocalPlayer* LocalPlayer = World ? World->GetFirstLocalPlayerFromController() : nullptr;
		return LocalPlayer
			? LocalPlayer->GetSubsystemBase(UE::Mass::Private::ConvertToSubsystemClass<ULocalPlayerSubsystem>(SubsystemClass))
			: nullptr;
	}
#if WITH_EDITOR
	if (SubsystemClass->IsChildOf<UEditorSubsystem>())
	{
		return GEditor
			? GEditor->GetEditorSubsystemBase(UE::Mass::Private::ConvertToSubsystemClass<UEditorSubsystem>(SubsystemClass))
			: nullptr;
	}
#endif // WITH_EDITOR
	return nullptr;
}
