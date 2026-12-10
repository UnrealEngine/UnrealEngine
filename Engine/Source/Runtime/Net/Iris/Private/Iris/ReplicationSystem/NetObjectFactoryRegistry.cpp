// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/ReplicationSystem/NetObjectFactoryRegistry.h"

#include "Algo/BinarySearch.h"
#include "Iris/ReplicationSystem/NetObjectFactory.h"
#include "Iris/Core/IrisLog.h"

namespace UE::Net::Private
{
	bool bIsFactoryRegistrationAllowed = true;
} // end namespace UE::Net::Private

namespace UE::Net 
{

TArray<FNetObjectFactoryRegistry::FFactoryData, TFixedAllocator<FNetObjectFactoryRegistry::MaxFactories>>  FNetObjectFactoryRegistry::NetFactories;

void FNetObjectFactoryRegistry::SetFactoryRegistrationAllowed(bool bAllowed)
{
	using namespace UE::Net::Private;

	const bool bWasAllowed = bIsFactoryRegistrationAllowed;
	bIsFactoryRegistrationAllowed = bAllowed;

	// Canonicalize exactly when registration closes: ids become deterministic before the first
	// bridge reads the table, and the table cannot change again until registration reopens.
	if (bWasAllowed && !bAllowed)
	{
		CanonicalizeFactoryTable();
	}
}

void FNetObjectFactoryRegistry::CanonicalizeFactoryTable()
{
	NetFactories.RemoveAll([](const FFactoryData& Data)
	{
		return Data.Name.IsNone();
	});

	NetFactories.StableSort([](const FFactoryData& Lhs, const FFactoryData& Rhs)
	{
		const bool bLhsPinned = Lhs.Order == ENetObjectFactoryOrder::Pinned;
		const bool bRhsPinned = Rhs.Order == ENetObjectFactoryOrder::Pinned;
		if (bLhsPinned != bRhsPinned)
		{
			return bLhsPinned;
		}
		if (bLhsPinned)
		{
			// Stable sort keeps registration order among pinned entries.
			return false;
		}
		return FNameLexicalLess()(Lhs.Name, Rhs.Name);
	});

	for (int32 Index = 0; Index < NetFactories.Num(); ++Index)
	{
		NetFactories[Index].Id = IntCastChecked<FNetObjectFactoryId>(Index);
	}

	// The locked table is wire contract: ids ride every creation header and must be identical on
	// server and client. Always log it so a divergence can be diagnosed from any pair of logs.
	UE_LOGF(LogIris, Display, "FNetObjectFactoryRegistry locked with %d factories:", NetFactories.Num());
	for (const FFactoryData& Data : NetFactories)
	{
		UE_LOGF(LogIris, Display, "  Factory id: %u name: %ls class: %ls%ls", Data.Id, *Data.Name.ToString(), *GetNameSafe(Data.NetFactoryClass.Get()), Data.Order == ENetObjectFactoryOrder::Pinned ? TEXT(" (pinned)") : TEXT(""));
	}
}

void FNetObjectFactoryRegistry::RegisterFactory(UClass* FactoryClass, FName FactoryName, ENetObjectFactoryOrder Order)
{
	using namespace UE::Net::Private;

	// Factories cannot be modified while Iris NetDrivers exist
	if (!bIsFactoryRegistrationAllowed)
	{
		UE_LOGF(LogIris, Error, "FNetObjectFactoryRegistry::RegisterFactory cannot register factory: %ls name: %ls because it was called while Iris replication was already started", *GetNameSafe(FactoryClass), *FactoryName.ToString());
		check(bIsFactoryRegistrationAllowed);
		return;
	}

	check(FactoryClass);

	if (FactoryName.IsNone())
	{
		checkf(!FactoryName.IsNone(), TEXT("FNetObjectFactoryRegistry::RegisterFactory cannot register %s due to invalid name"), *GetNameSafe(FactoryClass));
		return;
	}

	if (NetFactories.Num() >= MaxFactories)
	{
		UE_LOGF(LogIris, Error, "FNetObjectFactoryRegistry::RegisterFactory already has %u factories registered. Cannot register factory: %ls with name: %ls", MaxFactories, *GetNameSafe(FactoryClass), *FactoryName.ToString());
		ensure(false);
		return;
	}

	// Make sure the name is unique
	for (const FFactoryData& FactoryData : NetFactories)
	{
		if (FactoryData.Name == FactoryName)
		{
			UE_LOGF(LogIris, Error, "FNetObjectFactoryRegistry::RegisterFactory cannot register factory: %ls with name: %ls. This name is already used by factory: %ls id: %u", *GetNameSafe(FactoryClass), *FactoryName.ToString(), *GetNameSafe(FactoryData.NetFactoryClass.Get()), FactoryData.Id);
			ensure(false);
			return;
		}
	}

	// Make sure the class is of the correct type
	if (!FactoryClass->IsChildOf<UNetObjectFactory>())
	{
		checkf(FactoryClass->IsChildOf<UNetObjectFactory>(), TEXT("FNetObjectFactoryRegistry::RegisterFactory factory: %s name: %s is not derived from UNetObjectFactory."), *GetNameSafe(FactoryClass), *FactoryName.ToString());
		return;
	}

	// Find an invalid factory entry
	int32 Index = NetFactories.IndexOfByPredicate([](const FFactoryData& rhs)
	{
		return rhs.Name == NAME_None;
	});

	if (Index != INDEX_NONE)
	{
		NetFactories[Index] = FFactoryData
		{
			.Name = FactoryName,
			.Id = IntCastChecked<FNetObjectFactoryId>(Index),
			.Order = Order,
			.NetFactoryClass = FactoryClass,
		};
	}
	else
	{
		Index = NetFactories.Emplace(FFactoryData
		{
			.Name = FactoryName,
			.Order = Order,
			.NetFactoryClass = FactoryClass,
		});
		NetFactories[Index].Id = IntCastChecked<FNetObjectFactoryId>(Index);
	}

	UE_LOGF(LogIris, Verbose, "FNetObjectFactoryRegistry::RegisterFactory has registered factory: %ls name: %ls id: %u", *GetNameSafe(NetFactories[Index].NetFactoryClass.Get()), *NetFactories[Index].Name.ToString(), NetFactories[Index].Id);
}

void FNetObjectFactoryRegistry::UnregisterFactory(FName FactoryName)
{
	using namespace UE::Net::Private;

	// Factories cannot be modified while Iris NetDrivers exist
	if (!bIsFactoryRegistrationAllowed)
	{
		UE_LOGF(LogIris, Error, "FNetObjectFactoryRegistry::UnregisterFactory cannot unregister factory name: %ls because it was called while Iris replication was already started", *FactoryName.ToString());
		check(bIsFactoryRegistrationAllowed);
		return;
	}

	const int32 Index = GetFactoryIndexFromName(FactoryName);
	if (Index != INDEX_NONE)
	{
		const FFactoryData& Data = NetFactories[Index];
		UE_LOGF(LogIris, Verbose, "FNetObjectFactoryRegistry::UnregisterFactory is unregistering factory: %ls name: %ls id: %u", *GetNameSafe(Data.NetFactoryClass.Get()), *Data.Name.ToString(), Data.Id);

		// Reset the entry to keep the Id's mapped to their index
		NetFactories[Index] = FFactoryData{};
		return;
	}

	UE_LOGF(LogIris, Error, "FNetObjectFactoryRegistry::UnregisterFactory could not find any factories using name: %ls", *FactoryName.ToString());
	ensure(false);
}

FNetObjectFactoryId FNetObjectFactoryRegistry::GetFactoryIdFromName(FName FactoryName)
{
	const int32 Index = GetFactoryIndexFromName(FactoryName);
	return Index != INDEX_NONE ? NetFactories[Index].Id : InvalidNetObjectFactoryId;
}

int32 FNetObjectFactoryRegistry::GetFactoryIndexFromName(FName FactoryName)
{
	using namespace UE::Net::Private;

	// While registration is open the table is in registration order and may contain holes, so a
	// linear walk is the only option.
	if (bIsFactoryRegistrationAllowed)
	{
		return NetFactories.IndexOfByPredicate([FactoryName](const FFactoryData& Data)
		{
			return Data.Name == FactoryName;
		});
	}

	// A locked table is canonical (see CanonicalizeFactoryTable): a contiguous run of pinned
	// factories in registration order, then the rest in lexical name order with no holes. Walk
	// the pinned prefix, then binary-search the name-sorted remainder.
	int32 PinnedCount = 0;
	for (; PinnedCount < NetFactories.Num() && NetFactories[PinnedCount].Order == ENetObjectFactoryOrder::Pinned; ++PinnedCount)
	{
		if (NetFactories[PinnedCount].Name == FactoryName)
		{
			return PinnedCount;
		}
	}

	const TConstArrayView<FFactoryData> NameSortedFactories = MakeConstArrayView(NetFactories.GetData() + PinnedCount, NetFactories.Num() - PinnedCount);
	const int32 SortedIndex = Algo::LowerBoundBy(NameSortedFactories, FactoryName, &FFactoryData::Name, FNameLexicalLess());
	if (SortedIndex < NameSortedFactories.Num() && NameSortedFactories[SortedIndex].Name == FactoryName)
	{
		return PinnedCount + SortedIndex;
	}

	return INDEX_NONE;
}

TConstArrayView<FNetObjectFactoryRegistry::FFactoryData> FNetObjectFactoryRegistry::GetRegisteredFactories()
{
	return MakeConstArrayView(NetFactories.GetData(), NetFactories.Num());
}

bool FNetObjectFactoryRegistry::IsValidFactoryId(FNetObjectFactoryId Id)
{
	if (NetFactories.IsValidIndex(Id))
	{
		return !NetFactories[Id].Name.IsNone();
	}

	return false;
}

} // end namespace UE::Net