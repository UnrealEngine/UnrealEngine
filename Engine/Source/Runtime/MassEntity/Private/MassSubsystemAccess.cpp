// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassSubsystemAccess.h"
#include "MassEntityManager.h"
#include "MassTypeManager.h"


namespace UE::Mass::Private
{
	template<typename T>
	TSubclassOf<T> ConvertToSubsystemClass(TSubclassOf<USubsystem> SubsystemClass)
	{
		return *(reinterpret_cast<TSubclassOf<T>*>(&SubsystemClass));
	}
} // namespace UE::Mass::Private

//-----------------------------------------------------------------------------
// FMassSubsystemAccess
//-----------------------------------------------------------------------------
FMassSubsystemAccess::FMassSubsystemAccess(FMassEntityManager* InEntityManager)
	: EntityManager(InEntityManager)
{
	Subsystems.AddZeroed(FMassSystemBitSet::GetMaxNum());
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FMassSubsystemAccess::FMassSubsystemAccess(UWorld* InWorld)
	: EntityManager(nullptr)
{
	// Deprecated and non-functional: EntityManager is null, so subsystem caching will not work at runtime.
	// Warn once here, where the deprecated path is actually chosen, rather than on every subsequent access.
	ensureMsgf(InWorld == nullptr, TEXT("FMassSubsystemAccess(UWorld*) is deprecated and non-functional; "
		"use FMassSubsystemAccess(FMassEntityManager*) instead. Subsystem caching is disabled."));
	Subsystems.AddZeroed(FMassSystemBitSet::GetMaxNum());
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
		return GEngine->GetEngineSubsystemBase(UE::Mass::Private::ConvertToSubsystemClass<UEngineSubsystem>(SubsystemClass));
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
		return GEditor->GetEditorSubsystemBase(UE::Mass::Private::ConvertToSubsystemClass<UEditorSubsystem>(SubsystemClass));
	}
#endif // WITH_EDITOR
	return nullptr;
}

bool FMassSubsystemAccess::CacheSubsystemRequirements(const FMassSubsystemRequirements& SubsystemRequirements)
{
	bool bResult = true;

	if (SubsystemRequirements.IsEmpty() == false)
	{
		for (FMassSystemBitSet::FIndexIterator It = SubsystemRequirements.GetRequiredConstSystems().GetIndexIterator(); It && bResult; ++It)
		{
			bResult = bResult && CacheSubsystem(*It);
		}

		for (FMassSystemBitSet::FIndexIterator It = SubsystemRequirements.GetRequiredMutableSystems().GetIndexIterator(); It && bResult; ++It)
		{
			bResult = bResult && CacheSubsystem(*It);
		}
	}

	if (bResult)
	{
		ConstSubsystemsBitSet = SubsystemRequirements.GetRequiredConstSystems();
		MutableSubsystemsBitSet = SubsystemRequirements.GetRequiredMutableSystems();
	}

	return bResult;
}

bool FMassSubsystemAccess::CacheSubsystem(const uint32 SystemIndex)
{
	if (UNLIKELY(Subsystems.IsValidIndex(SystemIndex) == false))
	{
		Subsystems.AddZeroed(SystemIndex - Subsystems.Num() + 1);
	}

	if (Subsystems[SystemIndex])
	{
		return true;
	}

	if (!ensure(EntityManager))
	{
		return false;
	}

	// FMassSystemBitSet stores FMassSystem-derived UScriptStruct* - need to look up the original USubsystem UClass*
	const UScriptStruct* SystemStruct = FMassSystemBitSet::GetTypeAtIndex(SystemIndex);
	checkSlow(SystemStruct);

	const UClass* FoundClass = EntityManager->GetTypeManager().GetSystemToSubsystemMap().FindRef(SystemStruct);
	checkf(FoundClass, TEXT("No USubsystem UClass registered for FMassSystem wrapper %s"), *GetNameSafe(SystemStruct));
	TSubclassOf<USubsystem> SubsystemSubclass(const_cast<UClass*>(FoundClass));
	checkSlow(*SubsystemSubclass);

	if (SubsystemSubclass)
	{
		USubsystem* SystemInstance = FetchSubsystemInstance(EntityManager->GetWorld(), SubsystemSubclass);
		Subsystems[SystemIndex] = SystemInstance;

		if (SystemInstance == nullptr)
		{
			UE::Mass::ErrorReporting::GetOutputDevice().Logf(TEXT("%s "), *FoundClass->GetName());
		}

		return SystemInstance != nullptr;
	}

	return false;
}

int32 FMassSubsystemAccess::FindSubsystemIndex(const TSubclassOf<USubsystem> SubsystemClass) const
{
	if (!ensure(EntityManager))
	{
		return INDEX_NONE;
	}

	if (const UScriptStruct* SystemStruct = EntityManager->GetTypeManager().FindSystemStructForSubsystem(*SubsystemClass))
	{
		return FMassSystemBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(SystemStruct));
	}
	return INDEX_NONE;
}

void FMassSubsystemAccess::SetSubsystemRequirements(const FMassSubsystemRequirements& SubsystemRequirements)
{
	ConstSubsystemsBitSet = SubsystemRequirements.GetRequiredConstSystems();
	MutableSubsystemsBitSet = SubsystemRequirements.GetRequiredMutableSystems();
}
