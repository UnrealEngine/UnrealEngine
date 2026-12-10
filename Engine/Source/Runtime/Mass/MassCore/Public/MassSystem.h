// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ExternalSubsystemTraits.h"
#include "Concepts/DerivedFrom.h"
#include "Containers/ArrayView.h"
#include "StructUtils/StructTypeBitSet.h"
#include "Templates/UnrealTypeTraits.h"
#include "UObject/ObjectKey.h"
#include "MassSystem.generated.h"

#define UE_API MASSCORE_API

class UClass;
class UScriptStruct;

namespace UE::Mass
{
	/**
	 * A static USubsystem-class -> FMassSystem-wrapper-struct association declared via UE_DEFINE_MASS_SUBSYSTEM_WRAPPER,
	 * in its resolved form. The macro registers function-pointer accessors (&StaticClass / &StaticStruct) - the only
	 * thing safe to capture at static-init time - and those pending registrations are resolved into TObjectKeys the
	 * moment the defining module's UObjects finish registering (see ResolvePendingStaticSubsystemWrappers), so no raw
	 * code pointer outlives its module. A key that no longer resolves marks a type whose module was unloaded.
	 */
	struct FStaticSubsystemWrapperEntry
	{
		TObjectKey<const UClass> SubsystemClassKey;
		TObjectKey<const UScriptStruct> WrapperStructKey;
		bool bGameThreadOnly = true;
		bool bThreadSafeWrite = false;
	};

	/**
	 * Records a static subsystem-class -> wrapper-struct association. Called automatically by
	 * UE_DEFINE_MASS_SUBSYSTEM_WRAPPER at static-init, which runs under the loader lock before the module's own
	 * UObjects are registered - so only the function-pointer accessors are captured here, and the UObjects are
	 * resolved later (see ResolvePendingStaticSubsystemWrappers). The Mass type manager drains the resolved entries
	 * during RegisterBuiltInTypes() so each subsystem resolves to its static FMassSystem wrapper instead of a generic
	 * one - no per-subsystem OverrideSubsystemTraits<T>() call required. Lives in MassCore (not MassTypeManager) so
	 * any module that includes a wrapped subsystem header can link it, even ones that depend on MassCore but not
	 * MassEntity. Idempotent per subsystem class.
	 */
	UE_API void RegisterStaticSubsystemWrapper(UClass* (*GetSubsystemClass)(), UScriptStruct* (*GetWrapperStruct)()
		, const bool bGameThreadOnly, const bool bThreadSafeWrite);

	/**
	 * MassCore-internal machinery, public only because the callers span MassCore translation units. Resolves
	 * every pending wrapper registration's function pointers into TObjectKeys, so no thunk outlives its module's
	 * code. The ledger calls it on every terminal CompiledInUObjectsRegisteredDelegate broadcast
	 * (ProcessNewlyLoadedUObjects drains ALL pending compiled-in registrations before broadcasting, so every
	 * pending entry is resolvable there); the other call sites run from engine callbacks and manager
	 * initialization, never inside a registration broadcast. Registers the system-type unload participant on
	 * first effective resolution.
	 */
	UE_API void ResolvePendingStaticSubsystemWrappers();

	/**
	 * Returns all statically-registered subsystem wrappers, for the Mass type manager to drain. Resolves pending
	 * registrations first (covers modules loaded before the ledger existed to observe their registration), so
	 * game thread only.
	 */
	UE_API TConstArrayView<FStaticSubsystemWrapperEntry> GetStaticSubsystemWrappers();

	/**
	 * MassCore-internal machinery, public only because the callers span MassCore translation units. Registers
	 * the module-unload participant that, at the TypeInvalidation stage, quarantines the FMassSystemBitSet index
	 * of every wrapper struct defined by an unloading package and drops the package's entries from the static
	 * wrapper registry. Process-wide; a no-op once a registration has succeeded, re-attempted after a rejected
	 * one. Called on first effective wrapper resolution and by the type manager's drain - the latter matters even
	 * with no static wrappers anywhere, since a declare-only module still populates FMassSystemBitSet through
	 * requirement resolution.
	 */
	UE_API void RegisterSystemTypeUnloadParticipant();
} // namespace UE::Mass

/**
 * Base type for external systems that Mass processors can declare dependencies on.
 * Derive from FMassSystem to create a system tag that participates in the
 * FMassSystemBitSet for dependency tracking and thread-safety analysis.
 *
 * For existing USubsystem-based systems, declare a companion USTRUCT deriving from
 * FMassSystem in the same header as the subsystem, specialize TMassSystemTraits for
 * it, and add a TMassExternalSubsystemTraits bridge with `using FSystem = ...`.
 * See SmartObjectSubsystem.h for the canonical example.
 *
 * @see TMassSystemTraits for declaring per-system properties (GameThreadOnly, ThreadSafeWrite)
 */
USTRUCT()
struct FMassSystem
{
	GENERATED_BODY()
};

/**
 * Base type for dynamically created FMassSystem wrappers.
 * When a USubsystem is used with the non-template AddSubsystemRequirement overload
 * but doesn't have a pre-defined FMassSystem_Xxx companion USTRUCT, the system
 * creates a UScriptStruct at runtime that derives from FGenericSystemWrapper.
 * This allows the subsystem to participate in FMassSystemBitSet dependency tracking
 * without requiring a static USTRUCT declaration.
 *
 * @see FMassSystem, FMassSystemBitSet
 */
USTRUCT()
struct FGenericSystemWrapper : public FMassSystem
{
	GENERATED_BODY()
};

// Runtime-created wrappers are UScriptStructs fabricated without C++ struct ops, so they cannot faithfully represent
// a base carrying data or custom native behavior (no native constructor or destructor, and none of the base's
// STRUCT_*Native flags). They're used purely as identity keys in FMassSystemBitSet and are never instantiated, which
// requires this type to stay empty and trivial.
static_assert(sizeof(FGenericSystemWrapper) == 1
	&& std::is_trivially_default_constructible_v<FGenericSystemWrapper>
	&& std::is_trivially_destructible_v<FGenericSystemWrapper>
	, "FGenericSystemWrapper must remain empty and trivial - see UE::Mass::FTypeManager::GetOrCreateGenericSystemWrapper");

/**
 * Traits describing how a given external system can be used by Mass.
 * Specialize this template for each FMassSystem-derived type to declare
 * thread-safety and access properties.
 *
 * Example:
 *   template<>
 *   struct TMassSystemTraits<FMassSystem_SmartObjectSubsystem> final
 *   {
 *       enum { GameThreadOnly = false, ThreadSafeWrite = true };
 *   };
 *
 * @see TMassExternalSubsystemTraits for the legacy USubsystem-based traits (deprecated)
 */
template<typename T>
struct TMassSystemTraits final
{
	enum
	{
		// Unless configured otherwise each system will be treated as "game-thread only".
		GameThreadOnly = true,

		// If set to true all RW and RO operations will be viewed as RO when calculating processor dependencies
		ThreadSafeWrite = !GameThreadOnly,
	};
};

namespace UE::Mass
{
	/**
	 * Matches types participating in Mass system dependency tracking: FMassSystem-derived wrapper structs,
	 * and subsystem types with a declared wrapper (i.e. types for which TMassExternalSubsystemTraits<T>::FSystem
	 * exists, see UE_DECLARE_MASS_SUBSYSTEM_WRAPPER below). Replaces the Engine-bound UE::Mass::CSubsystem
	 * concept, which accepted any USubsystem type, wrapper or not.
	 */
	template<typename T>
	concept CSystem = UE::CDerivedFrom<std::remove_reference_t<T>, FMassSystem>
		|| requires { typename TMassExternalSubsystemTraits<std::remove_reference_t<T>>::FSystem; };
} // namespace UE::Mass

/**
 * Specializes TMassSystemTraits for a FMassSystem-derived wrapper struct that represents a USubsystem
 * in the Mass dependency tracking system. Use alongside a manually declared USTRUCT and a
 * TMassExternalSubsystemTraits bridge.
 *
 * Note: the companion USTRUCT must be declared separately (UHT doesn't process USTRUCT inside macros).
 *
 * Usage:
 *   USTRUCT()
 *   struct FMassSystem_SmartObjectSubsystem : public FMassSystem { GENERATED_BODY() };
 *   UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(USmartObjectSubsystem, FMassSystem_SmartObjectSubsystem, false, true);
 *
 * This macro only declares the traits. To make the subsystem resolve to its static FMassSystem wrapper at
 * runtime (instead of a generic one), pair it with UE_DEFINE_MASS_SUBSYSTEM_WRAPPER in the subsystem's .cpp.
 * The header may be included by modules that don't link MassEntity, so the runtime registration must live in
 * the .cpp (which links MassCore) - see UE_DEFINE_MASS_SUBSYSTEM_WRAPPER.
 *
 * @param SubsystemClass       The USubsystem-derived class this wrapper represents
 * @param SystemType           The FMassSystem-derived USTRUCT wrapper (must be declared above)
 * @param GameThreadOnlyValue  true if the subsystem must only be accessed on the game thread
 * @param ThreadSafeWriteValue true if concurrent read/write operations are safe
 */
#define UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(SubsystemClass, SystemType, GameThreadOnlyValue, ThreadSafeWriteValue) \
template<> \
struct TMassSystemTraits<SystemType> final \
{ \
	using FSubsystemClass = SubsystemClass; \
	enum \
	{ \
		GameThreadOnly = GameThreadOnlyValue, \
		ThreadSafeWrite = ThreadSafeWriteValue \
	}; \
}; \
template<> \
struct TMassExternalSubsystemTraits<SubsystemClass> \
{ \
	using FSystem = SystemType; \
	enum \
	{ \
		GameThreadOnly = TMassSystemTraits<FSystem>::GameThreadOnly, \
		ThreadSafeWrite = TMassSystemTraits<FSystem>::ThreadSafeWrite \
	}; \
}

/**
 * Registers the subsystem-class -> FMassSystem-wrapper-struct association with the Mass type system so every
 * FTypeManager resolves the subsystem to its static wrapper (no per-subsystem OverrideSubsystemTraits<T>()
 * call needed). Place this in the subsystem's .cpp (NOT the header): it references the MassCore symbol
 * UE::Mass::RegisterStaticSubsystemWrapper, and emitting it from the header would leak a MassCore link
 * dependency onto every module that merely includes the subsystem header. The GameThreadOnly / ThreadSafeWrite
 * values are read from TMassSystemTraits<SystemType> (declared by UE_DECLARE_MASS_SUBSYSTEM_WRAPPER), so the
 * runtime registration cannot disagree with the compile-time traits. Registration happens at static-init; only
 * the function-pointer accessors (&StaticClass / &StaticStruct) are captured then - the UObjects are resolved
 * later, at drain time.
 */
#define UE_DEFINE_MASS_SUBSYSTEM_WRAPPER(SubsystemClass, SystemType) \
	static const int GMassSystemWrapperReg_##SystemType = (UE::Mass::RegisterStaticSubsystemWrapper( \
		&SubsystemClass::StaticClass, &SystemType::StaticStruct \
		, TMassSystemTraits<SystemType>::GameThreadOnly, TMassSystemTraits<SystemType>::ThreadSafeWrite), 0)

 /** Bitset keyed on FMassSystem-derived wrapper structs (see MassSystem.h), tracking system/subsystem dependencies. */
DECLARE_STRUCTTYPEBITSET_EXPORTED(UE_API, FMassSystemBitSet, FMassSystem);

#undef UE_API