// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Needed for the EProcessorExecutionFlags::None default argument below; the enumerator isn't available
// through an opaque enum declaration.
#include "Mass/ProcessingTypes.h"
#include "Templates/SharedPointerFwd.h"

#define UE_API MASSENTITY_API

class FText;
class UObject;
class USubsystem;
class UWorld;
enum ENetMode : int;
struct FMassEntityManager;
template <typename T> class TSubclassOf;

/**
 * World-bound utility functions. These live separately from MassEntityUtils.h because their implementations
 * depend on the Engine module (UWorld, subsystems, editor state), unlike the world-agnostic helpers.
 */
namespace UE::Mass::Utils
{

/** returns the current execution mode for the processors calculated from the world network mode */
UE_API extern EProcessorExecutionFlags GetProcessorExecutionFlagsForWorld(const UWorld& World);

/**
 * Inverse of GetProcessorExecutionFlagsForWorld's net-mode mapping: Standalone, Server, Client and Client | Server map to
 * NM_Standalone, NM_DedicatedServer, NM_Client and NM_ListenServer. Any other value fails a check.
 */
UE_API extern ENetMode GetNetModeForExecutionFlags(EProcessorExecutionFlags ExecutionFlags);

/** Display name of the net mode GetNetModeForExecutionFlags maps the flags to, for user-facing diagnostics. */
UE_API extern FText GetExecutionTargetDisplayName(EProcessorExecutionFlags ExecutionFlags);

/** based on the given World (which can be null) and 'ExecutionFlagsOverride', the function determines the execution flags to use */
UE_API extern EProcessorExecutionFlags DetermineProcessorExecutionFlags(const UWorld* World, EProcessorExecutionFlags ExecutionFlagsOverride = EProcessorExecutionFlags::None);

/** based on the given World (which can be null), the function determines additional level tick types for the processing phases */
UE_API extern uint8 DetermineProcessorSupportedTickTypes(const UWorld* World);

/**
 * Checks the Mass system traits registered for the given USubsystem-derived class and reports whether the
 * subsystem is game-thread-only. Returns true (the safer option) when no traits are registered for the class.
 */
UE_API extern bool IsGameThreadOnlySubsystem(const TSubclassOf<USubsystem> SubsystemClass, const TSharedRef<FMassEntityManager>& EntityManager);

UE_API extern FMassEntityManager* GetEntityManager(const UObject* WorldContextObject);
UE_API extern FMassEntityManager* GetEntityManager(const UWorld* World);
UE_API extern FMassEntityManager& GetEntityManagerChecked(const UWorld& World);

} // namespace UE::Mass::Utils

#undef UE_API
