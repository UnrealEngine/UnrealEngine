// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassWorldUtils.h"
#include "MassEntityHooks.h"
#include "Mass/EntityUtils.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "Mass/TypeManager.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "Internationalization/Text.h"
#include "UObject/Class.h"
#if WITH_EDITOR
#include "Editor.h"
#endif // WITH_EDITOR

namespace UE::Mass::Utils
{
EProcessorExecutionFlags GetProcessorExecutionFlagsForWorld(const UWorld& World)
{
#if WITH_EDITOR
	if (World.IsEditorWorld() && !World.IsGameWorld())
	{
		return EProcessorExecutionFlags::EditorWorld;
	}
#endif // WITH_EDITOR

	switch (const ENetMode NetMode = World.GetNetMode())
	{
	case NM_ListenServer:
		return EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server;
	case NM_DedicatedServer:
		return EProcessorExecutionFlags::Server;
	case NM_Client:
		return EProcessorExecutionFlags::Client;
	case NM_Standalone:
		return EProcessorExecutionFlags::Standalone;
	default:
		checkf(false, TEXT("Unsupported ENetMode type (%i) found while determining MASS processor execution flags."), NetMode);
		return EProcessorExecutionFlags::None;
	}
}

ENetMode GetNetModeForExecutionFlags(const EProcessorExecutionFlags ExecutionFlags)
{
	switch (ExecutionFlags)
	{
	case EProcessorExecutionFlags::Standalone:
		return NM_Standalone;
	case EProcessorExecutionFlags::Server:
		return NM_DedicatedServer;
	case EProcessorExecutionFlags::Client:
		return NM_Client;
	case EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server:
		return NM_ListenServer;
	default:
		checkf(false, TEXT("Execution flags %i do not describe a single world's net mode."), static_cast<int32>(ExecutionFlags));
		break;
	}
	return NM_Standalone;
}

FText GetExecutionTargetDisplayName(const EProcessorExecutionFlags ExecutionFlags)
{
	return UEnum::GetDisplayValueAsText(GetNetModeForExecutionFlags(ExecutionFlags));
}

EProcessorExecutionFlags DetermineProcessorExecutionFlags(const UWorld* World, EProcessorExecutionFlags ExecutionFlagsOverride)
{
	if (ExecutionFlagsOverride != EProcessorExecutionFlags::None)
	{
		return ExecutionFlagsOverride;
	}
	if (World)
	{
		return GetProcessorExecutionFlagsForWorld(*World);
	}

#if WITH_EDITOR
	if (GEditor)
	{
		return EProcessorExecutionFlags::Editor;
	}
#endif // WITH_EDITOR
	return EProcessorExecutionFlags::All;
}

uint8 DetermineProcessorSupportedTickTypes(const UWorld* World)
{
#if WITH_EDITOR
	if (World != nullptr && GetProcessorExecutionFlagsForWorld(*World) == EProcessorExecutionFlags::EditorWorld)
	{
		return MAX_uint8;
	}
#endif // WITH_EDITOR
	return (1 << LEVELTICK_All) | (1 << LEVELTICK_TimeOnly);
}

FMassEntityManager* GetEntityManager(const UObject* WorldContextObject)
{
	return WorldContextObject
		? GetEntityManager(WorldContextObject->GetWorld())
		: nullptr;
}

FMassEntityManager* GetEntityManager(const UWorld* World)
{
	UMassEntitySubsystem* EntityManager = UWorld::GetSubsystem<UMassEntitySubsystem>(World);
	return EntityManager
		? &EntityManager->GetMutableEntityManager()
		: nullptr;
}

FMassEntityManager& GetEntityManagerChecked(const UWorld& World)
{
	UMassEntitySubsystem* EntityManager = UWorld::GetSubsystem<UMassEntitySubsystem>(&World);
	check(EntityManager);
	return EntityManager->GetMutableEntityManager();
}

bool IsGameThreadOnlySubsystem(const TSubclassOf<USubsystem> SubsystemClass, const TSharedRef<FMassEntityManager>& EntityManager)
{
	const UE::Mass::FTypeInfo* TypeInfo = EntityManager->GetTypeManager().GetTypeInfo(SubsystemClass);
	if (ensureMsgf(TypeInfo, TEXT("Failed to find type information for %s"), *GetNameSafe(SubsystemClass)))
	{
		const UE::Mass::FSystemTypeTraits* SystemTraits = TypeInfo->GetAsSystemTraits();
		if (ensureMsgf(SystemTraits, TEXT("Type information for %s doesn't represent subsystem traits"), *GetNameSafe(SubsystemClass)))
		{
			return SystemTraits->bGameThreadOnly;
		}
	}
	// using `true` as default as the safer one of the options
	// since it's safer to run everything on GT rather than on an arbitrary thread
	return true;
}

namespace Private
{
	EProcessorExecutionFlags DetermineOwnerExecutionFlags(const UObject* Owner, const EProcessorExecutionFlags ExecutionFlagsOverride)
	{
		return DetermineProcessorExecutionFlags(Owner ? Owner->GetWorld() : nullptr, ExecutionFlagsOverride);
	}

#if WITH_MASSENTITY_DEBUG
	FString DebugGetOwnerNetModeDescription(const UObject* Owner)
	{
		const UWorld* World = Owner ? Owner->GetWorld() : nullptr;
		return World ? ToString(World->GetNetMode()) : FString(TEXT("None"));
	}
#endif // WITH_MASSENTITY_DEBUG
} // namespace Private

void BindWorldUtilsHooks()
{
	DetermineOwnerExecutionFlagsHook.store(&UE::Mass::Utils::Private::DetermineOwnerExecutionFlags, std::memory_order_release);
#if WITH_MASSENTITY_DEBUG
	DebugGetOwnerNetModeDescriptionHook.store(&UE::Mass::Utils::Private::DebugGetOwnerNetModeDescription, std::memory_order_release);
#endif // WITH_MASSENTITY_DEBUG
}

void UnbindWorldUtilsHooks()
{
	DetermineOwnerExecutionFlagsHook.store(nullptr, std::memory_order_release);
#if WITH_MASSENTITY_DEBUG
	DebugGetOwnerNetModeDescriptionHook.store(nullptr, std::memory_order_release);
#endif // WITH_MASSENTITY_DEBUG
}

} // namespace UE::Mass::Utils
