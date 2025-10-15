// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/AttributeCollection.h"

#include "Algo/BinarySearch.h"
#include "UAF/Attributes/AttributeRuntimeRegistry.h"

namespace UE::UAF
{
	FAttributeCollection::FAttributeCollection(const FAttributeCollection& Other)
		: NamedSet(Other.NamedSet)
		, SetMapCount(Other.SetMapCount)
		, SetMapCapacity(Other.SetMapCapacity)
		, ReallocFun(Other.ReallocFun)
	{
		if (Other.SetMaps != nullptr)
		{
			const int32 BufferSize = sizeof(FSetMapEntry) * Other.SetMapCount;
			SetMaps = reinterpret_cast<FSetMapEntry*>((*Other.ReallocFun)(nullptr, 0, BufferSize));
			FMemory::Memcpy(SetMaps, Other.SetMaps, BufferSize);

			for (int32 MapIndex = 0; MapIndex < Other.SetMapCount; ++MapIndex)
			{
				SetMaps[MapIndex].Map = Other.SetMaps[MapIndex].Map->Duplicate(Other.ReallocFun);
			}
		}
		else
		{
			SetMaps = nullptr;
		}
	}

	FAttributeCollection::FAttributeCollection(FAttributeCollection&& Other)
		: NamedSet(MoveTemp(Other.NamedSet))
		, SetMaps(Other.SetMaps)
		, SetMapCount(Other.SetMapCount)
		, SetMapCapacity(Other.SetMapCapacity)
		, ReallocFun(Other.ReallocFun)
	{
		Other.SetMaps = nullptr;
		Other.SetMapCount = 0;
		Other.SetMapCapacity = 0;
	}

	FAttributeCollection::FAttributeCollection(const FAttributeNamedSetPtr& InNamedSet, FReallocFun InReallocFun)
		: NamedSet(InNamedSet)
		, SetMaps(nullptr)
		, SetMapCount(0)
		, SetMapCapacity(0)
		, ReallocFun(InReallocFun)
	{
		check(InReallocFun != nullptr);
	}

	FAttributeCollection::~FAttributeCollection()
	{
		if (SetMaps != nullptr)
		{
			for (int32 MapIndex = 0; MapIndex < SetMapCount; ++MapIndex)
			{
				ReleaseAttributeSetMap(SetMaps[MapIndex].Map);
			}

			(*ReallocFun)(reinterpret_cast<uint8*>(SetMaps), sizeof(FSetMapEntry) * SetMapCapacity, 0);
			SetMaps = nullptr;
		}
	}

	FAttributeCollection& FAttributeCollection::operator=(const FAttributeCollection& Other)
	{
		if (this != &Other)
		{
			checkf(ReallocFun != nullptr, TEXT("When we copy from another collection, we retain our original allocator"));

			// Free anything we might be holding
			this->~FAttributeCollection();

			NamedSet = Other.NamedSet;
			SetMapCount = Other.SetMapCount;
			SetMapCapacity = Other.SetMapCapacity;

			if (Other.SetMaps != nullptr)
			{
				const int32 BufferSize = sizeof(FSetMapEntry) * Other.SetMapCount;
				SetMaps = reinterpret_cast<FSetMapEntry*>((*ReallocFun)(nullptr, 0, BufferSize));
				FMemory::Memcpy(SetMaps, Other.SetMaps, BufferSize);

				for (int32 MapIndex = 0; MapIndex < Other.SetMapCount; ++MapIndex)
				{
					SetMaps[MapIndex].Map = Other.SetMaps[MapIndex].Map->Duplicate(ReallocFun);
				}
			}
			else
			{
				SetMaps = nullptr;
			}
		}

		return *this;
	}

	FAttributeCollection& FAttributeCollection::operator=(FAttributeCollection&& Other)
	{
		if (this != &Other)
		{
			checkf(ReallocFun == Other.ReallocFun, TEXT("When we move from another collection, our allocators must match"));

			// Free anything we might be holding
			this->~FAttributeCollection();

			NamedSet = MoveTemp(Other.NamedSet);
			SetMaps = Other.SetMaps;
			SetMapCount = Other.SetMapCount;
			SetMapCapacity = Other.SetMapCapacity;

			Other.SetMaps = nullptr;
			Other.SetMapCount = 0;
			Other.SetMapCapacity = 0;
		}

		return *this;
	}

	bool FAttributeCollection::IsEmpty() const
	{
		return SetMapCount == 0;
	}

	const FAttributeNamedSetPtr& FAttributeCollection::GetNamedSet() const
	{
		return NamedSet;
	}

	int32 FAttributeCollection::NumSetMaps() const
	{
		return SetMapCount;
	}

	FAttributeSetMap* FAttributeCollection::AddSetMap(const FAttributeMappingKey& MappingKey)
	{
		if (!NamedSet)
		{
			// We are not initialized
			return nullptr;
		}

		FAttributeTypedSetPtr TypedSet = NamedSet->FindTypedSet(MappingKey.GetAttributeType());
		if (!TypedSet)
		{
			// Unknown attribute type, it isn't contained within our named set
			return nullptr;
		}

		// Use default construction arguments
		const FAttributeSetMap::FConstructArgs Args(TypedSet, MappingKey.GetValueType(), ReallocFun);

		// We don't know the concrete type of the set map, use indirection to construct it
		constexpr bool bConstructSetMap = true;
		return *AddSetMapImpl(Args, bConstructSetMap);
	}

	FAttributeSetMap** FAttributeCollection::AddSetMapImpl(const FAttributeSetMap::FConstructArgs& Args, bool bConstructSetMap)
	{
		UScriptStruct* AttributeType = Args.TypedSet->GetType();
		UScriptStruct* ValueType = Args.ValueType;

		const FAttributeMappingKey Key(AttributeType, ValueType);

		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<FSetMapEntry>(SetMaps, SetMapCount), Key, [](const FSetMapEntry& Entry) { return Entry.Key; });
		if (MapIndex < SetMapCount && SetMaps[MapIndex].Key == Key)
		{
			// A map already exists that matches the specified types
			return nullptr;
		}

		FAttributeSetMap* SetMap = nullptr;
		if (bConstructSetMap)
		{
			SetMap = FAttributeRuntimeRegistry::Get().ConstructSetMap(Args);

			if (SetMap == nullptr)
			{
				// Failed to construct a set map, the type has probably not been registered
				return nullptr;
			}
		}

		if (SetMapCount >= SetMapCapacity)
		{
			// The first time we add a set, we reserve space for an entry per typed set plus some extra room
			const bool bAllowQuantize = true;
			const int32 DesiredCapasity = SetMapCapacity == 0 ? (NamedSet->NumTypedSets() + 4) : (SetMapCapacity + 1);
			const int32 NewCapacity = DefaultCalculateSlackGrow(DesiredCapasity, SetMapCapacity, sizeof(FAttributeSetMap*), bAllowQuantize);

			SetMaps = reinterpret_cast<FSetMapEntry*>((*ReallocFun)(
				reinterpret_cast<uint8*>(SetMaps),
				sizeof(FSetMapEntry) * SetMapCapacity,
				sizeof(FSetMapEntry) * NewCapacity));

			SetMapCapacity = NewCapacity;
		}

		const int32 NumToMove = SetMapCount - MapIndex;
		FMemory::Memmove(SetMaps + MapIndex + 1, SetMaps + MapIndex, sizeof(FSetMapEntry) * NumToMove);
		SetMaps[MapIndex].Key = Key;
		SetMaps[MapIndex].Map = SetMap;
		SetMapCount++;

		return &SetMaps[MapIndex].Map;
	}

	bool FAttributeCollection::RemoveSetMap(FAttributeSetMap* Map)
	{
		if (Map == nullptr)
		{
			// Invalid set map
			return false;
		}

		return RemoveSetMap(Map->GetMappingKey());
	}

	bool FAttributeCollection::RemoveSetMap(const FAttributeMappingKey& MappingKey)
	{
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<FSetMapEntry>(SetMaps, SetMapCount), MappingKey, [](const FSetMapEntry& Entry) { return Entry.Key; });
		if (MapIndex >= SetMapCount || SetMaps[MapIndex].Key != MappingKey)
		{
			// No map found that matches the desired types
			return false;
		}

		// Destroy and free our set map
		ReleaseAttributeSetMap(SetMaps[MapIndex].Map);

		// Remove our entry
		const int32 NumToMove = SetMapCount - MapIndex - 1;
		FMemory::Memmove(SetMaps + MapIndex, SetMaps + MapIndex + 1, sizeof(FSetMapEntry) * NumToMove);
		SetMapCount--;

		return true;
	}

	FAttributeSetMap* FAttributeCollection::FindSetMap(const FAttributeMappingKey& MappingKey)
	{
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<FSetMapEntry>(SetMaps, SetMapCount), MappingKey, [](const FSetMapEntry& Entry) { return Entry.Key; });
		if (MapIndex >= SetMapCount || SetMaps[MapIndex].Key != MappingKey)
		{
			// No map found that matches the desired types
			return nullptr;
		}

		return SetMaps[MapIndex].Map;
	}

	const FAttributeSetMap* FAttributeCollection::FindSetMap(const FAttributeMappingKey& MappingKey) const
	{
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<FSetMapEntry>(SetMaps, SetMapCount), MappingKey, [](const FSetMapEntry& Entry) { return Entry.Key; });
		if (MapIndex >= SetMapCount || SetMaps[MapIndex].Key != MappingKey)
		{
			// No map found that matches the desired types
			return nullptr;
		}

		return SetMaps[MapIndex].Map;
	}

	FAttributeSetMap* FAttributeCollection::FindOrAddSetMap(const FAttributeMappingKey& MappingKey)
	{
		if (FAttributeSetMap* SetMap = FindSetMap(MappingKey))
		{
			return SetMap;
		}

		return AddSetMap(MappingKey);
	}
}
