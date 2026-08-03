// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassSystemAccess.h"
#include "MassRequirements.h"
#include "MassEntityManager.h"
#include "MassTypeManager.h"

namespace UE::Mass
{

std::atomic<FResolveSystemInstanceFn> ResolveSystemInstanceHook = nullptr;

//-----------------------------------------------------------------------------
// FSystemAccess
//-----------------------------------------------------------------------------
FSystemAccess::FSystemAccess(FMassEntityManager* InEntityManager)
	: EntityManager(InEntityManager)
{
	SystemInstances.AddZeroed(FMassSystemBitSet::GetMaxNum());
}

UObject* FSystemAccess::ResolveSystemInstanceSlow(const int32 SystemIndex)
{
	check(SystemIndex != INDEX_NONE);
	if (UNLIKELY(SystemInstances.IsValidIndex(SystemIndex) == false))
	{
		SystemInstances.AddZeroed(SystemIndex - SystemInstances.Num() + 1);
	}

	UObject* SystemInstance = SystemInstances[SystemIndex];
	if (SystemInstance == nullptr && EntityManager && ResolvedSystemsBitSet.IsBitSet(SystemIndex) == false)
	{
		ResolvedSystemsBitSet.AddAtIndex(SystemIndex);
		if (const FResolveSystemInstanceFn ResolveHook = ResolveSystemInstanceHook.load(std::memory_order_acquire))
		{
			SystemInstance = (*ResolveHook)(*EntityManager, SystemIndex);
			SystemInstances[SystemIndex] = SystemInstance;
		}
		else
		{
			// Distinct from the legitimate "this world provides no such system" null: with the hook unbound
			// every requirement fails to cache and queries silently skip their bodies, so report it loudly.
			ensureMsgf(false, TEXT("%hs: UE::Mass::ResolveSystemInstanceHook is unbound (MassEntity module not started or"
				" already shut down) - system instances cannot be resolved and dependent processors will not run"), __FUNCTION__);
		}
	}
	return SystemInstance;
}

bool FSystemAccess::CacheSystemRequirements(const FMassSubsystemRequirements& SubsystemRequirements)
{
	bool bResult = true;

	if (SubsystemRequirements.IsEmpty() == false)
	{
		for (FMassSystemBitSet::FIndexIterator It = SubsystemRequirements.GetRequiredConstSystems().GetIndexIterator(); It && bResult; ++It)
		{
			bResult = bResult && CacheSystem(*It);
		}

		for (FMassSystemBitSet::FIndexIterator It = SubsystemRequirements.GetRequiredMutableSystems().GetIndexIterator(); It && bResult; ++It)
		{
			bResult = bResult && CacheSystem(*It);
		}
	}

	if (bResult)
	{
		ConstSystemsBitSet = SubsystemRequirements.GetRequiredConstSystems();
		MutableSystemsBitSet = SubsystemRequirements.GetRequiredMutableSystems();
	}

	return bResult;
}

bool FSystemAccess::CacheSystem(const uint32 SystemIndex)
{
	if (SystemInstances.IsValidIndex(SystemIndex) && SystemInstances[SystemIndex])
	{
		return true;
	}

	if (!ensure(EntityManager))
	{
		return false;
	}

	if (GetOrResolveSystemInstance(SystemIndex) == nullptr)
	{
		// Report the missing system on this eager caching path only; the lazy per-access path
		// (GetOrResolveSystemInstance via the typed getters) stays silent, since a null result there is
		// a legitimate answer the caller is expected to handle.
		if (const UScriptStruct* SystemStruct = FMassSystemBitSet::GetTypeAtIndex(SystemIndex))
		{
			const UClass* SubsystemClass = EntityManager->GetTypeManager().GetSystemToSubsystemMap().FindRef(SystemStruct);
			UE::Mass::ErrorReporting::GetOutputDevice().Logf(TEXT("%s "), SubsystemClass ? *SubsystemClass->GetName() : *SystemStruct->GetName());
		}
		return false;
	}
	return true;
}

int32 FSystemAccess::FindSystemIndex(const UClass* SystemClass) const
{
	if (!ensure(EntityManager))
	{
		return INDEX_NONE;
	}

	if (const UScriptStruct* SystemStruct = EntityManager->GetTypeManager().FindSystemStructForSubsystem(SystemClass))
	{
		return FMassSystemBitSet::GetTypeIndex(TNotNull<const UScriptStruct*>(SystemStruct));
	}
	return INDEX_NONE;
}

void FSystemAccess::SetSystemRequirements(const FMassSubsystemRequirements& SubsystemRequirements)
{
	ConstSystemsBitSet = SubsystemRequirements.GetRequiredConstSystems();
	MutableSystemsBitSet = SubsystemRequirements.GetRequiredMutableSystems();
}

} // namespace UE::Mass
