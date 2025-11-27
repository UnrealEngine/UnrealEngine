// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/AttributeCollection.h"

#include "Algo/BinarySearch.h"
#include "UAF/Attributes/AttributeRuntimeRegistry.h"

namespace UE::UAF
{
	FAttributeCollection::FAttributeCollection(const FAttributeCollection& Other)
		: NamedSet(Other.NamedSet)
		, ValueSpace(Other.ValueSpace)
		, SetMapCount(Other.SetMapCount)
		, SetMapCapacity(Other.SetMapCount)
		, MapCount(Other.MapCount)
		, MapCapacity(Other.MapCount)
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

		if (Other.Maps != nullptr)
		{
			const int32 BufferSize = sizeof(FMapEntry) * Other.MapCount;
			Maps = reinterpret_cast<FMapEntry*>((*Other.ReallocFun)(nullptr, 0, BufferSize));
			FMemory::Memcpy(Maps, Other.Maps, BufferSize);

			for (int32 MapIndex = 0; MapIndex < Other.MapCount; ++MapIndex)
			{
				Maps[MapIndex].Map = Other.Maps[MapIndex].Map->Duplicate(Other.ReallocFun);
			}
		}
		else
		{
			Maps = nullptr;
		}
	}

	FAttributeCollection::FAttributeCollection(FAttributeCollection&& Other)
		: NamedSet(MoveTemp(Other.NamedSet))
		, ValueSpace(Other.ValueSpace)
		, SetMaps(Other.SetMaps)
		, SetMapCount(Other.SetMapCount)
		, SetMapCapacity(Other.SetMapCapacity)
		, Maps(Other.Maps)
		, MapCount(Other.MapCount)
		, MapCapacity(Other.MapCapacity)
		, ReallocFun(Other.ReallocFun)
	{
		Other.SetMaps = nullptr;
		Other.SetMapCount = 0;
		Other.SetMapCapacity = 0;
		Other.Maps = nullptr;
		Other.MapCount = 0;
		Other.MapCapacity = 0;
	}

	FAttributeCollection::FAttributeCollection(const FAttributeNamedSetPtr& InNamedSet, FReallocFun InReallocFun)
		: NamedSet(InNamedSet)
		, ReallocFun(InReallocFun)
	{
		check(InReallocFun != nullptr);
	}

	FAttributeCollection::~FAttributeCollection()
	{
		Empty();
	}

	FAttributeCollection& FAttributeCollection::operator=(const FAttributeCollection& Other)
	{
		if (this != &Other)
		{
			checkf(ReallocFun != nullptr, TEXT("When we copy from another collection, we retain our original allocator"));

			// Free anything we might be holding
			Empty();

			NamedSet = Other.NamedSet;
			ValueSpace = Other.ValueSpace;
			SetMapCount = Other.SetMapCount;
			SetMapCapacity = Other.SetMapCount;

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

			MapCount = Other.MapCount;
			MapCapacity = Other.MapCount;

			if (Other.Maps != nullptr)
			{
				const int32 BufferSize = sizeof(FMapEntry) * Other.MapCount;
				Maps = reinterpret_cast<FMapEntry*>((*ReallocFun)(nullptr, 0, BufferSize));
				FMemory::Memcpy(Maps, Other.Maps, BufferSize);

				for (int32 MapIndex = 0; MapIndex < Other.MapCount; ++MapIndex)
				{
					Maps[MapIndex].Map = Other.Maps[MapIndex].Map->Duplicate(ReallocFun);
				}
			}
			else
			{
				Maps = nullptr;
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
			Empty();

			NamedSet = MoveTemp(Other.NamedSet);
			ValueSpace = Other.ValueSpace;
			SetMaps = Other.SetMaps;
			SetMapCount = Other.SetMapCount;
			SetMapCapacity = Other.SetMapCapacity;
			Maps = Other.Maps;
			MapCount = Other.MapCount;
			MapCapacity = Other.MapCapacity;

			Other.SetMaps = nullptr;
			Other.SetMapCount = 0;
			Other.SetMapCapacity = 0;
			Other.Maps = nullptr;
			Other.MapCount = 0;
			Other.MapCapacity = 0;
		}

		return *this;
	}

	bool FAttributeCollection::IsEmpty() const
	{
		return SetMapCount == 0 && MapCount == 0;
	}

	const FAttributeNamedSetPtr& FAttributeCollection::GetNamedSet() const
	{
		return NamedSet;
	}

	FValueSpace FAttributeCollection::GetValueSpace() const
	{
		return ValueSpace;
	}

	void FAttributeCollection::SetValueSpace(FValueSpace InValueSpace)
	{
		ValueSpace = InValueSpace;
	}

	void FAttributeCollection::InitWithValueSpace(FValueSpace InValueSpace)
	{
		if (!NamedSet)
		{
			// Nothing to initialize if we have no named set
			return;
		}

		// Empty the collection
		Reset(NamedSet);

		const bool bIsAdditive = InValueSpace.IsAdditive();

		bool bIsInitialized = false;
		if (!bIsAdditive)
		{
			const EValueSpaceType SpaceType = InValueSpace.GetType();
			switch (SpaceType)
			{
			case EValueSpaceType::Local:
				// From local space reference pose
				*this = *NamedSet->GetDefaultAttributeValues();
				bIsInitialized = true;
				break;
			case EValueSpaceType::Component:
				// From component space reference pose
				checkf(false, TEXT("Not yet supported"));
				break;
			}
		}

		if (!bIsInitialized)
		{
			for (auto It = NamedSet->CreateTypedSetIterator(); It; ++It)
			{
				const FAttributeTypedSetPtr TypedSet = *It;

				// By default, attributes map to values of their type
				const FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo(TypedSet->GetType());

				FAttributeSetMap* Copy = AddSetMap(MappingKey);
				Copy->FillWithIdentity(bIsAdditive);
			}
		}

		ValueSpace = InValueSpace;
	}

	bool FAttributeCollection::IsAdditive() const
	{
		return ValueSpace.IsAdditive();
	}

	void FAttributeCollection::Reset(const FAttributeNamedSetPtr& InNamedSet)
	{
		// Free our maps but retain the arrays that contains them
		for (int32 MapIndex = 0; MapIndex < SetMapCount; ++MapIndex)
		{
			ReleaseAttributeSetMap(SetMaps[MapIndex].Map);
		}
		SetMapCount = 0;

		for (int32 MapIndex = 0; MapIndex < MapCount; ++MapIndex)
		{
			ReleaseAttributeMap(Maps[MapIndex].Map);
		}
		MapCount = 0;

		NamedSet = InNamedSet;
		ValueSpace = FValueSpace();
	}

	void FAttributeCollection::Empty()
	{
		if (SetMaps != nullptr)
		{
			for (int32 MapIndex = 0; MapIndex < SetMapCount; ++MapIndex)
			{
				ReleaseAttributeSetMap(SetMaps[MapIndex].Map);
			}

			(*ReallocFun)(reinterpret_cast<uint8*>(SetMaps), sizeof(FSetMapEntry) * SetMapCapacity, 0);
			SetMaps = nullptr;
			SetMapCount = 0;
			SetMapCapacity = 0;
		}

		if (Maps != nullptr)
		{
			for (int32 MapIndex = 0; MapIndex < MapCount; ++MapIndex)
			{
				ReleaseAttributeMap(Maps[MapIndex].Map);
			}

			(*ReallocFun)(reinterpret_cast<uint8*>(Maps), sizeof(FMapEntry) * MapCapacity, 0);
			Maps = nullptr;
			MapCount = 0;
			MapCapacity = 0;
		}

		NamedSet = nullptr;
		ValueSpace = FValueSpace();
	}

	FReallocFun FAttributeCollection::GetAllocator() const
	{
		return ReallocFun;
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
		FAttributeSetMap** SetMap = AddSetMapImpl(Args, bConstructSetMap);
		return SetMap != nullptr ? *SetMap : nullptr;
	}

	FAttributeSetMap** FAttributeCollection::AddSetMapImpl(const FAttributeSetMap::FConstructArgs& Args, bool bConstructSetMap)
	{
		UScriptStruct* AttributeType = Args.TypedSet->GetType();
		UScriptStruct* ValueType = Args.ValueType;

		const FAttributeMappingKey Key(AttributeType, ValueType);

		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FSetMapEntry>(SetMaps, SetMapCount), Key, [](const FSetMapEntry& Entry) { return Entry.Key; });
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
			const int32 DesiredCapacity = SetMapCapacity == 0 ? (NamedSet->NumTypedSets() + 4) : (SetMapCapacity + 1);
			const int32 NewCapacity = DefaultCalculateSlackGrow(DesiredCapacity, SetMapCapacity, sizeof(FSetMapEntry), bAllowQuantize);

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

	bool FAttributeCollection::AddSetMap(FAttributeSetMap* Map)
	{
		if (Map == nullptr)
		{
			// Invalid set map
			return false;
		}
		else if (Map->GetAllocator() != ReallocFun)
		{
			// Allocator mismatch
			return false;
		}

		const FAttributeMappingKey Key = Map->GetMappingKey();

		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FSetMapEntry>(SetMaps, SetMapCount), Key, [](const FSetMapEntry& Entry) { return Entry.Key; });
		if (MapIndex < SetMapCount && SetMaps[MapIndex].Key == Key)
		{
			// A map already exists that matches the specified types
			return false;
		}

		if (SetMapCount >= SetMapCapacity)
		{
			// The first time we add a set, we reserve space for an entry per typed set plus some extra room
			const bool bAllowQuantize = true;
			const int32 DesiredCapacity = SetMapCapacity == 0 ? (NamedSet->NumTypedSets() + 4) : (SetMapCapacity + 1);
			const int32 NewCapacity = DefaultCalculateSlackGrow(DesiredCapacity, SetMapCapacity, sizeof(FSetMapEntry), bAllowQuantize);

			SetMaps = reinterpret_cast<FSetMapEntry*>((*ReallocFun)(
				reinterpret_cast<uint8*>(SetMaps),
				sizeof(FSetMapEntry) * SetMapCapacity,
				sizeof(FSetMapEntry) * NewCapacity));

			SetMapCapacity = NewCapacity;
		}

		const int32 NumToMove = SetMapCount - MapIndex;
		FMemory::Memmove(SetMaps + MapIndex + 1, SetMaps + MapIndex, sizeof(FSetMapEntry) * NumToMove);
		SetMaps[MapIndex].Key = Key;
		SetMaps[MapIndex].Map = Map;
		SetMapCount++;

		return true;
	}

	bool FAttributeCollection::AppendSetMap(FAttributeSetMap* Map)
	{
		if (Map == nullptr)
		{
			// Invalid set map
			return false;
		}
		else if (Map->GetAllocator() != ReallocFun)
		{
			// Allocator mismatch
			return false;
		}

		const FAttributeMappingKey Key = Map->GetMappingKey();

		if (SetMapCount != 0 && !(SetMaps[SetMapCount - 1].Key < Key))
		{
			// We don't belong at the end of the set maps
			return false;
		}

		if (SetMapCount >= SetMapCapacity)
		{
			// The first time we add a set, we reserve space for an entry per typed set plus some extra room
			const bool bAllowQuantize = true;
			const int32 DesiredCapacity = SetMapCapacity == 0 ? (NamedSet->NumTypedSets() + 4) : (SetMapCapacity + 1);
			const int32 NewCapacity = DefaultCalculateSlackGrow(DesiredCapacity, SetMapCapacity, sizeof(FSetMapEntry), bAllowQuantize);

			SetMaps = reinterpret_cast<FSetMapEntry*>((*ReallocFun)(
				reinterpret_cast<uint8*>(SetMaps),
				sizeof(FSetMapEntry) * SetMapCapacity,
				sizeof(FSetMapEntry) * NewCapacity));

			SetMapCapacity = NewCapacity;
		}

		SetMaps[SetMapCount].Key = Key;
		SetMaps[SetMapCount].Map = Map;
		SetMapCount++;

		return true;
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
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FSetMapEntry>(SetMaps, SetMapCount), MappingKey, [](const FSetMapEntry& Entry) { return Entry.Key; });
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
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FSetMapEntry>(SetMaps, SetMapCount), MappingKey, [](const FSetMapEntry& Entry) { return Entry.Key; });
		if (MapIndex >= SetMapCount || SetMaps[MapIndex].Key != MappingKey)
		{
			// No map found that matches the desired types
			return nullptr;
		}

		return SetMaps[MapIndex].Map;
	}

	const FAttributeSetMap* FAttributeCollection::FindSetMap(const FAttributeMappingKey& MappingKey) const
	{
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FSetMapEntry>(SetMaps, SetMapCount), MappingKey, [](const FSetMapEntry& Entry) { return Entry.Key; });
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

	int32 FAttributeCollection::NumMaps() const
	{
		return MapCount;
	}

	FAttributeMap* FAttributeCollection::AddMap(UScriptStruct* ValueType)
	{
		if (!NamedSet)
		{
			// We are not initialized
			return nullptr;
		}

		// We don't know the concrete type of the attribute map, use indirection to construct it
		constexpr bool bConstructMap = true;
		FAttributeMap** Map = AddMapImpl(ValueType, bConstructMap);
		return Map != nullptr ? *Map : nullptr;
	}

	FAttributeMap** FAttributeCollection::AddMapImpl(UScriptStruct* ValueType, bool bConstructMap)
	{
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FMapEntry>(Maps, MapCount), ValueType, [](const FMapEntry& Entry) { return Entry.ValueType; });
		if (MapIndex < MapCount && Maps[MapIndex].ValueType == ValueType)
		{
			// A map already exists that matches the specified type
			return nullptr;
		}

		FAttributeMap* Map = nullptr;
		if (bConstructMap)
		{
			Map = FAttributeRuntimeRegistry::Get().ConstructMap(ValueType, ReallocFun);

			if (Map == nullptr)
			{
				// Failed to construct a map, the type has probably not been registered
				return nullptr;
			}
		}

		if (MapCount >= MapCapacity)
		{
			const bool bAllowQuantize = true;
			const int32 DesiredCapacity = MapCapacity + 1;
			const int32 NewCapacity = DefaultCalculateSlackGrow(DesiredCapacity, MapCapacity, sizeof(FMapEntry), bAllowQuantize);

			Maps = reinterpret_cast<FMapEntry*>((*ReallocFun)(
				reinterpret_cast<uint8*>(Maps),
				sizeof(FMapEntry) * MapCapacity,
				sizeof(FMapEntry) * NewCapacity));

			MapCapacity = NewCapacity;
		}

		const int32 NumToMove = MapCount - MapIndex;
		FMemory::Memmove(Maps + MapIndex + 1, Maps + MapIndex, sizeof(FMapEntry) * NumToMove);
		Maps[MapIndex].ValueType = ValueType;
		Maps[MapIndex].Map = Map;
		MapCount++;

		return &Maps[MapIndex].Map;
	}

	bool FAttributeCollection::AddMap(FAttributeMap* Map)
	{
		if (Map == nullptr)
		{
			// Invalid set map
			return false;
		}
		else if (Map->GetAllocator() != ReallocFun)
		{
			// Allocator mismatch
			return false;
		}

		UScriptStruct* ValueType = Map->GetValueType();

		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FMapEntry>(Maps, MapCount), ValueType, [](const FMapEntry& Entry) { return Entry.ValueType; });
		if (MapIndex < MapCount && Maps[MapIndex].ValueType == ValueType)
		{
			// A map already exists that matches the specified types
			return false;
		}

		if (MapCount >= MapCapacity)
		{
			const bool bAllowQuantize = true;
			const int32 DesiredCapacity = MapCapacity + 1;
			const int32 NewCapacity = DefaultCalculateSlackGrow(DesiredCapacity, MapCapacity, sizeof(FMapEntry), bAllowQuantize);

			Maps = reinterpret_cast<FMapEntry*>((*ReallocFun)(
				reinterpret_cast<uint8*>(Maps),
				sizeof(FMapEntry) * MapCapacity,
				sizeof(FMapEntry) * NewCapacity));

			MapCapacity = NewCapacity;
		}

		const int32 NumToMove = MapCount - MapIndex;
		FMemory::Memmove(Maps + MapIndex + 1, Maps + MapIndex, sizeof(FMapEntry) * NumToMove);
		Maps[MapIndex].ValueType = ValueType;
		Maps[MapIndex].Map = Map;
		MapCount++;

		return true;
	}

	bool FAttributeCollection::AppendMap(FAttributeMap* Map)
	{
		if (Map == nullptr)
		{
			// Invalid set map
			return false;
		}
		else if (Map->GetAllocator() != ReallocFun)
		{
			// Allocator mismatch
			return false;
		}

		UScriptStruct* ValueType = Map->GetValueType();

		if (MapCount != 0 && !(Maps[MapCount - 1].ValueType < ValueType))
		{
			// We don't belong at the end of the name/value maps
			return false;
		}

		if (MapCount >= MapCapacity)
		{
			const bool bAllowQuantize = true;
			const int32 DesiredCapacity = MapCapacity + 1;
			const int32 NewCapacity = DefaultCalculateSlackGrow(DesiredCapacity, MapCapacity, sizeof(FMapEntry), bAllowQuantize);

			Maps = reinterpret_cast<FMapEntry*>((*ReallocFun)(
				reinterpret_cast<uint8*>(Maps),
				sizeof(FMapEntry) * MapCapacity,
				sizeof(FMapEntry) * NewCapacity));

			MapCapacity = NewCapacity;
		}

		Maps[MapCount].ValueType = ValueType;
		Maps[MapCount].Map = Map;
		MapCount++;

		return true;
	}

	bool FAttributeCollection::RemoveMap(FAttributeMap* Map)
	{
		if (Map == nullptr)
		{
			// Invalid map
			return false;
		}

		return RemoveMap(Map->GetValueType());
	}

	bool FAttributeCollection::RemoveMap(UScriptStruct* ValueType)
	{
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FMapEntry>(Maps, MapCount), ValueType, [](const FMapEntry& Entry) { return Entry.ValueType; });
		if (MapIndex >= MapCount || Maps[MapIndex].ValueType != ValueType)
		{
			// No map found that matches the desired types
			return false;
		}

		// Destroy and free our map
		ReleaseAttributeMap(Maps[MapIndex].Map);

		// Remove our entry
		const int32 NumToMove = MapCount - MapIndex - 1;
		FMemory::Memmove(Maps + MapIndex, Maps + MapIndex + 1, sizeof(FMapEntry) * NumToMove);
		MapCount--;

		return true;
	}

	FAttributeMap* FAttributeCollection::FindMap(UScriptStruct* ValueType)
	{
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FMapEntry>(Maps, MapCount), ValueType, [](const FMapEntry& Entry) { return Entry.ValueType; });
		if (MapIndex >= MapCount || Maps[MapIndex].ValueType != ValueType)
		{
			// No map found that matches the desired types
			return nullptr;
		}

		return Maps[MapIndex].Map;
	}

	const FAttributeMap* FAttributeCollection::FindMap(UScriptStruct* ValueType) const
	{
		const int32 MapIndex = Algo::LowerBoundBy(TArrayView<const FMapEntry>(Maps, MapCount), ValueType, [](const FMapEntry& Entry) { return Entry.ValueType; });
		if (MapIndex >= MapCount || Maps[MapIndex].ValueType != ValueType)
		{
			// No map found that matches the desired types
			return nullptr;
		}

		return Maps[MapIndex].Map;
	}

	FAttributeMap* FAttributeCollection::FindOrAddMap(UScriptStruct* ValueType)
	{
		if (FAttributeMap* Map = FindMap(ValueType))
		{
			return Map;
		}

		return AddMap(ValueType);
	}
}
