// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"
#include "MassSystem.h"
#include "Mass/ExternalSubsystemTraits.h"
#include <atomic>

#define UE_API MASSCORE_API

class UClass;
class UObject;
struct FMassEntityManager;
struct FMassSubsystemRequirements;

namespace UE::Mass
{

/**
 * Function pointer resolving a FMassSystemBitSet index to a live system instance for the given entity
 * manager. The resolution requires world/engine knowledge, so the implementation is bound by world-aware
 * code (see MassSubsystemAccess.cpp) at MassEntity module startup and cleared at shutdown. Returns null
 * when no instance is available (e.g. the manager has no world context providing the system).
 * Published atomically (release-store on bind, acquire-load on read), following the same publication
 * discipline as UE::Mass::Logging's hooks, since a module teardown (hot reload, plugin/module unload) can
 * overlap in-flight readers.
 */
using FResolveSystemInstanceFn = UObject* (*)(FMassEntityManager& EntityManager, int32 SystemIndex);
extern UE_API std::atomic<FResolveSystemInstanceFn> ResolveSystemInstanceHook;

/**
 * Tracks which systems a given calculation has declared access to (split into read-only and read-write sets)
 * and hands out lazily-resolved, cached system instances while verifying every access against those
 * declarations. Instance resolution is delegated to ResolveSystemInstanceHook.
 * Null InEntityManager results in an inert instance: access checks still apply, but no instance will ever
 * get resolved. Such instances exist transiently (FMassExecutionContext's copy constructor builds one
 * right before copy-assigning over it) and through the Engine-side FMassSubsystemAccess's deprecated
 * construction paths.
 */
struct FSystemAccess
{
	UE_API explicit FSystemAccess(FMassEntityManager* InEntityManager);

	/** Skips the instance-cache preallocation, leaving a fully inert instance; meant for objects that are
	 *  copy-assigned over immediately after construction. */
	explicit FSystemAccess(ENoInit)
	{
	}

	//-----------------------------------------------------------------------------
	// Statically-typed systems
	//-----------------------------------------------------------------------------
	template<typename T>
	T* GetMutableSystem()
	{
		const int32 SystemIndex = GetSystemIndexForType<T>();
		if (SystemIndex != INDEX_NONE && ensureMsgf(MutableSystemsBitSet.IsBitSet(SystemIndex)
			, TEXT("Undeclared read/write access to system %s"), *GetNameSafe(T::StaticClass())))
		{
			// Deliberate trade: in DO_CHECK configurations (including Development) every access pays a
			// validating Cast, and a type mismatch - which means broken traits/wrapper registration - is
			// fatal there. Test/Shipping compile down to a plain static_cast.
			return CastChecked<T>(GetOrResolveSystemInstance(SystemIndex), ECastCheckedType::NullAllowed);
		}

		return nullptr;
	}

	template<typename T>
	T& GetMutableSystemChecked()
	{
		T* InstancePtr = GetMutableSystem<T>();
		check(InstancePtr);
		return *InstancePtr;
	}

	template<typename T>
	const T* GetSystem()
	{
		const int32 SystemIndex = GetSystemIndexForType<T>();
		if (SystemIndex != INDEX_NONE && ensureMsgf(ConstSystemsBitSet.IsBitSet(SystemIndex) || MutableSystemsBitSet.IsBitSet(SystemIndex)
			, TEXT("Undeclared read-only access to system %s"), *GetNameSafe(T::StaticClass())))
		{
			return CastChecked<T>(GetOrResolveSystemInstance(SystemIndex), ECastCheckedType::NullAllowed);
		}
		return nullptr;
	}

	template<typename T>
	const T& GetSystemChecked()
	{
		const T* InstancePtr = GetSystem<T>();
		check(InstancePtr);
		return *InstancePtr;
	}

	//-----------------------------------------------------------------------------
	// UClass-provided systems
	//-----------------------------------------------------------------------------
	template<typename T>
	T* GetMutableSystem(const UClass* SystemClass)
	{
		check(SystemClass);
		const int32 SystemIndex = FindSystemIndex(SystemClass);
		if (SystemIndex != INDEX_NONE && ensureMsgf(MutableSystemsBitSet.IsBitSet(SystemIndex)
			, TEXT("Undeclared read/write access to system %s"), *GetNameSafe(SystemClass)))
		{
			return Cast<T>(GetOrResolveSystemInstance(SystemIndex));
		}

		return nullptr;
	}

	template<typename T>
	T& GetMutableSystemChecked(const UClass* SystemClass)
	{
		T* InstancePtr = GetMutableSystem<T>(SystemClass);
		check(InstancePtr);
		return *InstancePtr;
	}

	template<typename T>
	const T* GetSystem(const UClass* SystemClass)
	{
		check(SystemClass);
		const int32 SystemIndex = FindSystemIndex(SystemClass);
		if (SystemIndex != INDEX_NONE && ensureMsgf(ConstSystemsBitSet.IsBitSet(SystemIndex) || MutableSystemsBitSet.IsBitSet(SystemIndex)
			, TEXT("Undeclared read-only access to system %s"), *GetNameSafe(SystemClass)))
		{
			return Cast<T>(GetOrResolveSystemInstance(SystemIndex));
		}
		return nullptr;
	}

	template<typename T>
	const T& GetSystemChecked(const UClass* SystemClass)
	{
		const T* InstancePtr = GetSystem<T>(SystemClass);
		check(InstancePtr);
		return *InstancePtr;
	}

	//-----------------------------------------------------------------------------
	// remaining API
	//-----------------------------------------------------------------------------
	UE_API bool CacheSystemRequirements(const FMassSubsystemRequirements& SubsystemRequirements);
	UE_API void SetSystemRequirements(const FMassSubsystemRequirements& SubsystemRequirements);

	void GetSystemRequirementBits(FMassSystemBitSet& OutConstSystemsBitSet, FMassSystemBitSet& OutMutableSystemsBitSet)
	{
		OutConstSystemsBitSet = ConstSystemsBitSet;
		OutMutableSystemsBitSet = MutableSystemsBitSet;
	}

	void SetSystemRequirementBits(const FMassSystemBitSet& InConstSystemsBitSet, const FMassSystemBitSet& InMutableSystemsBitSet)
	{
		ConstSystemsBitSet = InConstSystemsBitSet;
		MutableSystemsBitSet = InMutableSystemsBitSet;
	}

protected:
	/** Returns the cached instance for the given system index, resolving and caching it on first access.
	 *  The cache-hit half is header-inline on purpose: it's the warm path, called from processors' chunk
	 *  iteration, and must fold to an array load plus a branch. */
	UObject* GetOrResolveSystemInstance(const int32 SystemIndex)
	{
		if (SystemInstances.IsValidIndex(SystemIndex) && SystemInstances[SystemIndex])
		{
			return SystemInstances[SystemIndex];
		}
		return ResolveSystemInstanceSlow(SystemIndex);
	}

	/** Cold half of GetOrResolveSystemInstance: grows the cache, resolves through the hook, and records the
	 *  resolution in ResolvedSystemsBitSet - but only when the hook actually dispatched - so null answers
	 *  don't re-walk the chain on every access while an unbound hook still retries. */
	UE_API UObject* ResolveSystemInstanceSlow(const int32 SystemIndex);

	UE_API bool CacheSystem(const uint32 SystemIndex);
	UE_API int32 FindSystemIndex(const UClass* SystemClass) const;

	/** Helper: resolve the FMassSystemBitSet index for a system type.
	 *  Uses TMassExternalSubsystemTraits<T>::FSystem if available, otherwise falls back
	 *  to a dynamic lookup via FindSystemIndex (for old-style specializations). */
	template<typename T>
	int32 GetSystemIndexForType()
	{
		if constexpr (requires { typename TMassExternalSubsystemTraits<T>::FSystem; })
		{
			return FMassSystemBitSet::GetTypeIndex<typename TMassExternalSubsystemTraits<T>::FSystem>();
		}
		else
		{
			// Legacy specialization without FSystem - emit deprecation warning
			NotifyLegacySubsystemTraits<T>();
			return FindSystemIndex(T::StaticClass());
		}
	}

private:
	// Templated on the (otherwise unused) system type so the deprecated call is type-dependent: diagnosed only
	// when the wrapper-less branch is actually instantiated for a concrete T, not at parse time in every FORGAME
	// translation unit that includes this header.
	template<typename T>
	UE_DEPRECATED_FORGAME(5.8, "TMassExternalSubsystemTraits<T> must define 'using FSystem = ...'. "
		"Use UE_DECLARE_MASS_SUBSYSTEM_WRAPPER() to declare the FMassSystem wrapper. See MassSystem.h.")
	void NotifyLegacySubsystemTraits()
	{
	}

protected:
	FMassSystemBitSet ConstSystemsBitSet;
	FMassSystemBitSet MutableSystemsBitSet;

	/** Lazily-resolved instance cache, indexed by FMassSystemBitSet type index. Stored as UObject* since
	 *  system instances are not required to be USubsystem-derived; the Engine-side binding resolves them
	 *  through ResolveSystemInstanceHook. */
	TArray<UObject*> SystemInstances;

	/** Marks indices whose resolution has actually run for this instance, whatever the hook answered, so
	 *  systems that legitimately resolve to null don't re-run the resolution chain on every access. Accesses
	 *  made while the hook was unbound are deliberately not recorded - see ResolveSystemInstanceSlow. */
	FMassSystemBitSet ResolvedSystemsBitSet;

	/** Non-owning. Lifetime is guaranteed by the owning FMassExecutionContext which holds
	 *  a TSharedRef<FMassEntityManager>. We use a raw pointer to avoid unnecessary atomic
	 *  ref-count overhead on construction and copy (FSystemAccess is deep-copied
	 *  when FMassExecutionContext is copied). */
	FMassEntityManager* EntityManager = nullptr;
};

} // namespace UE::Mass

#undef UE_API
