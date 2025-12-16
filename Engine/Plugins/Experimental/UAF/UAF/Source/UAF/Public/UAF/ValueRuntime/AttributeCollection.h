// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/MemStack.h"
#include "UAF/Attributes/AttributeNamedSet.h"
#include "UAF/ValueRuntime/AttributeMappingKey.h"
#include "UAF/ValueRuntime/BoundValueMap.h"
#include "UAF/ValueRuntime/IndirectAllocator.h"
#include "UAF/ValueRuntime/UnboundValueMap.h"
#include "UAF/ValueRuntime/ValueSpace.h"

#include "AttributeCollection.generated.h"

#define UE_API UAF_API

namespace UE::UAF
{
	// A iterator that iterates over all set maps within an attribute collection
	template<class ContainerType>
	class TAttributeCollectionSetMapIterator
	{
	public:
		static constexpr bool bIsContainerConst = std::is_const_v<ContainerType>;

		using EntryPtrType = typename std::conditional<bIsContainerConst, const typename ContainerType::FSetMapEntry*, typename ContainerType::FSetMapEntry*>::type;
		using MapType = typename std::conditional<bIsContainerConst, const FBoundValueMap*, FBoundValueMap*>::type;

		// Creates an empty iterator
		[[nodiscard]] TAttributeCollectionSetMapIterator() = default;

		// Creates an iterator over the set map entries within the specified collection
		[[nodiscard]] TAttributeCollectionSetMapIterator(ContainerType& Collection);

		// Increments and moves the iterator to the next set map entry
		TAttributeCollectionSetMapIterator& operator++();

		// Returns whether or not the iterator still contains values
		[[nodiscard]] explicit operator bool() const;

		// Returns the mapping key of the current set map entry
		[[nodiscard]] const FAttributeMappingKey& GetKey() const;

		// Returns the attribute type of the current set map entry
		[[nodiscard]] UScriptStruct* GetAttributeType() const;

		// Returns the value type of the current set map entry
		[[nodiscard]] UScriptStruct* GetValueType() const;

		// Returns the set map from the current entry
		[[nodiscard]] MapType GetMap() const;

	private:
		// Current set map entry
		EntryPtrType EntryPtr = nullptr;

		// One past the last set map entry
		EntryPtrType EntryEndPtr = nullptr;
	};

	// A iterator that iterates over all name/value maps within an attribute collection
	template<class ContainerType>
	class TAttributeCollectionMapIterator
	{
	public:
		static constexpr bool bIsContainerConst = std::is_const_v<ContainerType>;

		using EntryPtrType = typename std::conditional<bIsContainerConst, const typename ContainerType::FMapEntry*, typename ContainerType::FMapEntry*>::type;
		using MapType = typename std::conditional<bIsContainerConst, const FUnboundValueMap*, FUnboundValueMap*>::type;

		// Creates an empty iterator
		[[nodiscard]] TAttributeCollectionMapIterator() = default;

		// Creates an iterator over the name/value map entries within the specified collection
		[[nodiscard]] TAttributeCollectionMapIterator(ContainerType& Collection);

		// Increments and moves the iterator to the next name/value map entry
		TAttributeCollectionMapIterator& operator++();

		// Returns whether or not the iterator still contains values
		[[nodiscard]] explicit operator bool() const;

		// Returns the value type of the current name/value map entry
		[[nodiscard]] UScriptStruct* GetValueType() const;

		// Returns the name/value map from the current entry
		[[nodiscard]] MapType GetMap() const;

	private:
		// Current name/value map entry
		EntryPtrType EntryPtr = nullptr;

		// One past the last name/value map entry
		EntryPtrType EntryEndPtr = nullptr;
	};

	/*
	 * Attribute Collection
	 *
	 * This struct holds attributes produced by UAF. They come in two flavors: static (set map) and dynamic (map).
	 * Static attributes are fast and defined up front in the skeleton set binding asset.
	 * Dynamic attributes are slower but produced on demand during evaluation.
	 */
	class FAttributeCollection
	{
	private:
		struct FSetMapEntry
		{
			// The mapping key that identifies this entry
			FAttributeMappingKey Key;

			// The set map containing our values
			FBoundValueMap* Map = nullptr;
		};

		struct FMapEntry
		{
			// The value type (key) that identifies this entry
			UScriptStruct* ValueType = nullptr;

			// The map containing our values
			FUnboundValueMap* Map = nullptr;
		};

	public:
		UE_API FAttributeCollection(const FAttributeNamedSetPtr& NamedSet, FReallocFun InReallocFun);
		UE_API FAttributeCollection(const FAttributeCollection& Other);
		UE_API FAttributeCollection(FAttributeCollection&& Other);
		UE_API ~FAttributeCollection();

		UE_API FAttributeCollection& operator=(const FAttributeCollection& Other);
		UE_API FAttributeCollection& operator=(FAttributeCollection&& Other);

		// Returns whether or not we are empty
		[[nodiscard]] UE_API bool IsEmpty() const;

		// Returns the named set this collection maps to
		[[nodiscard]] UE_API const FAttributeNamedSetPtr& GetNamedSet() const;

		// Returns the space our values live in
		[[nodiscard]] UE_API FValueSpace GetValueSpace() const;

		// Sets the space our values live in
		// Note that care must be taken when changing the value space as all values within the collection must be migrated accordingly
		UE_API void SetValueSpace(FValueSpace ValueSpace);

		// Sets the space our values line in and default initializes this collection
		// For local/component space, we initialize with the reference pose
		// For additive space, we initialize with the additive identity
		// Other spaces initialize to their identity
		// Note that only bound values are default initialized
		UE_API void InitWithValueSpace(FValueSpace ValueSpace);

		// Returns whether or not the space our values live in is additive
		[[nodiscard]] UE_API bool IsAdditive() const;

		// Resets the collection with the specified named set
		UE_API void Reset(const FAttributeNamedSetPtr& NamedSet);

		// Clears the collection of any content
		UE_API void Empty();

		// Returns the allocator function this collection was initialized with
		[[nodiscard]] UE_API FReallocFun GetAllocator() const;

		// Returns the number of set maps contained within
		[[nodiscard]] UE_API int32 NumSetMaps() const;

		// Constructs and adds a new mapping of ValueType to a set of AttributeType to this collection.
		// Returns nullptr if we fail to add an entry (e.g. duplicate mapping)
		template <class ValueType, typename... TArgs> [[nodiscard]] TBoundValueMap<ValueType>* AddSetMap(const FAttributeMappingKey& MappingKey, TArgs... Args);

		// Constructs and adds a new set mapping to this collection.
		// Returns nullptr if we fail to add an entry (e.g. duplicate mapping)
		[[nodiscard]] UE_API FBoundValueMap* AddSetMap(const FAttributeMappingKey& MappingKey);

		// Adds a new set mapping to this collection.
		// Returns false if we fail to add an entry (e.g. duplicate mapping, mismatched allocator)
		UE_API bool AddSetMap(FBoundValueMap* Map);

		// Appends a new set mapping to this collection (the input must belong at the end of the sorted set maps).
		// Returns false if we fail to add an entry (e.g. duplicate mapping, mismatched allocator, not sorted)
		UE_API bool AppendSetMap(FBoundValueMap* Map);

		// Removes the specified value set mapping from this collection
		// Returns whether or not the entry was successfully removed
		UE_API bool RemoveSetMap(FBoundValueMap* Map);

		// Removes the specified set mapping from this collection
		// Returns whether or not the entry was successfully removed
		UE_API bool RemoveSetMap(const FAttributeMappingKey& MappingKey);

		// Finds the mapping of ValueType to a set of AttributeType in this collection
		// Returns nullptr if this collection does not contain such a mapping
		template <class ValueType> [[nodiscard]] TBoundValueMap<ValueType>* FindSetMap(const FAttributeMappingKey& MappingKey);

		// Finds the mapping of ValueType to a set of AttributeType in this collection
		// Returns nullptr if this collection does not contain such a mapping
		template <class ValueType> [[nodiscard]] const TBoundValueMap<ValueType>* FindSetMap(const FAttributeMappingKey& MappingKey) const;

		// Finds the mapping of ValueType to a set of AttributeType in this collection
		// Returns nullptr if this collection does not contain such a mapping
		[[nodiscard]] UE_API FBoundValueMap* FindSetMap(const FAttributeMappingKey& MappingKey);

		// Finds the mapping of ValueType to a set of AttributeType in this collection
		// Returns nullptr if this collection does not contain such a mapping
		[[nodiscard]] UE_API const FBoundValueMap* FindSetMap(const FAttributeMappingKey& MappingKey) const;

		// Finds or adds a mapping of ValueType to a set of AttributeType in this collection
		// Returns nullptr if we fail to add an entry (e.g. duplicate mapping)
		template <class ValueType, typename... TArgs> [[nodiscard]] TBoundValueMap<ValueType>* FindOrAddSetMap(const FAttributeMappingKey& MappingKey, TArgs... Args);

		// Finds or adds a mapping of ValueType to a set of AttributeType in this collection
		// Returns nullptr if we fail to add an entry (e.g. duplicate mapping)
		[[nodiscard]] UE_API FBoundValueMap* FindOrAddSetMap(const FAttributeMappingKey& MappingKey);

		// Iterators
		using FSetMapIterator = TAttributeCollectionSetMapIterator<FAttributeCollection>;
		using FConstSetMapIterator = TAttributeCollectionSetMapIterator<const FAttributeCollection>;

		// Returns an iterator over all set maps contained within, sorted by their key (value type first, then attribute type)
		[[nodiscard]] FSetMapIterator CreateSetMapIterator();
		[[nodiscard]] FConstSetMapIterator CreateConstSetMapIterator() const;

		// Returns the number of name/value maps contained within
		[[nodiscard]] UE_API int32 NumMaps() const;

		// Constructs and adds a new name/value map to this collection.
		// Returns nullptr if we fail to add an entry (e.g. duplicate mapping)
		template <class ValueType> [[nodiscard]] TUnboundValueMap<ValueType>* AddMap();

		// Constructs and adds a new name/value mapping to this collection.
		// Returns nullptr if we fail to add an entry (e.g. duplicate mapping)
		[[nodiscard]] UE_API FUnboundValueMap* AddMap(UScriptStruct* ValueType);

		// Adds a new name/value mapping to this collection.
		// Returns false if we fail to add an entry (e.g. duplicate mapping, mismatched allocator)
		UE_API bool AddMap(FUnboundValueMap* Map);

		// Appends a new name/value mapping to this collection (the input must belong at the end of the sorted maps).
		// Returns false if we fail to add an entry (e.g. duplicate mapping, mismatched allocator, not sorted)
		UE_API bool AppendMap(FUnboundValueMap* Map);

		// Removes the specified name/value mapping from this collection
		// Returns whether or not the entry was successfully removed
		UE_API bool RemoveMap(FUnboundValueMap* Map);

		// Removes the specified name/value mapping from this collection
		// Returns whether or not the entry was successfully removed
		UE_API bool RemoveMap(UScriptStruct* ValueType);

		// Finds the name/value mapping of the specified ValueType in this collection
		// Returns nullptr if this collection does not contain such a mapping
		template <class ValueType> [[nodiscard]] TUnboundValueMap<ValueType>* FindMap();

		// Finds the name/value mapping of the specified ValueType in this collection
		// Returns nullptr if this collection does not contain such a mapping
		template <class ValueType> [[nodiscard]] const TUnboundValueMap<ValueType>* FindMap() const;

		// Finds the name/value mapping of the specified ValueType in this collection
		// Returns nullptr if this collection does not contain such a mapping
		[[nodiscard]] UE_API FUnboundValueMap* FindMap(UScriptStruct* ValueType);

		// Finds the name/value mapping of the specified ValueType in this collection
		// Returns nullptr if this collection does not contain such a mapping
		[[nodiscard]] UE_API const FUnboundValueMap* FindMap(UScriptStruct* ValueType) const;

		// Finds or adds the name/value mapping of the specified ValueType in this collection
		// Returns nullptr if we fail to add an entry (e.g. duplicate mapping)
		template <class ValueType> [[nodiscard]] TUnboundValueMap<ValueType>* FindOrAddMap();

		// Finds or adds the name/value mapping of the specified ValueType in this collection
		// Returns nullptr if we fail to add an entry (e.g. duplicate mapping)
		[[nodiscard]] UE_API FUnboundValueMap* FindOrAddMap(UScriptStruct* ValueType);

		// Iterators
		using FMapIterator = TAttributeCollectionMapIterator<FAttributeCollection>;
		using FConstMapIterator = TAttributeCollectionMapIterator<const FAttributeCollection>;

		// Returns an iterator over all name/value maps contained within, sorted by their key (value type)
		[[nodiscard]] FMapIterator CreateMapIterator();
		[[nodiscard]] FConstMapIterator CreateConstMapIterator() const;

	private:
		UE_API FBoundValueMap** AddSetMapImpl(const FBoundValueMap::FConstructArgs& Args, bool bConstructSetMap);
		UE_API FUnboundValueMap** AddMapImpl(UScriptStruct* ValueType, bool bConstructMap);

		// The named set we are based on, every set mapping uses a typed set within it
		FAttributeNamedSetPtr NamedSet;

		// The space in which our values live
		FValueSpace ValueSpace;

		// An array of set mappings (sorted by mapping key)
		FSetMapEntry* SetMaps = nullptr;

		// How many set mappings are contained within this collection
		int32 SetMapCount = 0;

		// How many set mappings we can contain within this collection
		int32 SetMapCapacity = 0;

		// An array of name/value mappings (sorted by value type)
		FMapEntry* Maps = nullptr;

		// How many mappings are contained within this collection
		int32 MapCount = 0;

		// How many mappings we can contain within this collection
		int32 MapCapacity = 0;

		// The indirect allocator function pointer
		FReallocFun ReallocFun = nullptr;

		friend FSetMapIterator;
		friend FConstSetMapIterator;
		friend FMapIterator;
		friend FConstMapIterator;
	};

	// A heap allocated attribute collection
	class FAttributeCollectionHeap : public FAttributeCollection
	{
	public:
		// Constructs an empty collection
		FAttributeCollectionHeap();

		// Constructs an empty collection based on the specified named set
		explicit FAttributeCollectionHeap(const FAttributeNamedSetPtr& NamedSet);

		using FAttributeCollection::operator=;
	};

	// A Mem-Stack allocated attribute collection
	class FAttributeCollectionStack : public FAttributeCollection
	{
	public:
		// Constructs an empty collection
		FAttributeCollectionStack();

		// Constructs an empty collection based on the specified named set
		explicit FAttributeCollectionStack(const FAttributeNamedSetPtr& NamedSet);

		using FAttributeCollection::operator=;
	};

	using FAttributeCollectionPtr = TSharedPtr<FAttributeCollection, ESPMode::ThreadSafe>;

	// An operator structure to join attribute collections using InnerJoin/OuterJoin/etc
	struct FAttributeCollectionSetMapJoinOp
	{
		const FAttributeMappingKey& GetLargestKey() const { return FAttributeMappingKey::LARGEST_VALUE; }

		const FAttributeMappingKey& GetKey(const FAttributeCollection::FSetMapIterator& It) const { return It.GetKey(); }
		const FAttributeMappingKey& GetKey(const FAttributeCollection::FConstSetMapIterator& It) const { return It.GetKey(); }

		FBoundValueMap* GetValue(const FAttributeCollection::FSetMapIterator& It) const { return It.GetMap(); }
		const FBoundValueMap* GetValue(const FAttributeCollection::FConstSetMapIterator& It) const { return It.GetMap(); }
	};

	// An operator structure to join attribute collections using InnerJoin/OuterJoin/etc
	struct FAttributeCollectionMapJoinOp
	{
		// Key sorting uses signed comparison, use the largest signed value regardless of pointer size
		static constexpr intptr_t LARGEST_KEY_VALUE = static_cast<intptr_t>(static_cast<uintptr_t>(~0ULL) >> 1);

		UScriptStruct* GetLargestKey() const { return reinterpret_cast<UScriptStruct*>(LARGEST_KEY_VALUE); }

		UScriptStruct* GetKey(const FAttributeCollection::FMapIterator& It) const { return It.GetValueType(); }
		UScriptStruct* GetKey(const FAttributeCollection::FConstMapIterator& It) const { return It.GetValueType(); }

		FUnboundValueMap* GetValue(const FAttributeCollection::FMapIterator& It) const { return It.GetMap(); }
		const FUnboundValueMap* GetValue(const FAttributeCollection::FConstMapIterator& It) const { return It.GetMap(); }
	};
}

/*
 * Attribute Collection
 *
 * This struct holds attributes produced by UAF. They come in two flavors: static (set map) and dynamic (map).
 * Static attributes are fast and defined up front in the skeleton set binding asset.
 * Dynamic attributes are slower but produced on demand during evaluation.
 */
USTRUCT(BlueprintType, meta = (DisplayName = "Attribute Collection"))
struct FUAFAttributeCollection
#if CPP
	: public UE::UAF::FAttributeCollectionHeap
#endif
{
	GENERATED_BODY()

	// Equivalent to FAnimNextGraphLODPose
};

//////////////////////////////////////////////////////////////////////////
// Implementation

namespace UE::UAF
{
	template <class ValueType, typename... TArgs>
	inline TBoundValueMap<ValueType>* FAttributeCollection::AddSetMap(const FAttributeMappingKey& MappingKey, TArgs... Args)
	{
		if (!NamedSet)
		{
			// We are not initialized
			return nullptr;
		}

		UScriptStruct* ValueTypeStruct = ValueType::StaticStruct();
		if (!ensureMsgf(ValueTypeStruct == MappingKey.GetValueType(), TEXT("Mismatch between the return value type and mapping key value type")))
		{
			return nullptr;
		}

		FAttributeTypedSetPtr TypedSet = NamedSet->FindTypedSet(MappingKey.GetAttributeType());
		if (!TypedSet)
		{
			// Unknown attribute type, it isn't contained within our named set
			return nullptr;
		}

		// Forward the extra arguments
		typename TBoundValueMap<ValueType>::FConstructArgs ConstructArgs(TypedSet, ValueTypeStruct, ReallocFun, Args...);

		// Don't construct the set map internally, it'll have to use indirection to do so and here we know the concrete type
		constexpr bool bConstructSetMap = false;

		FBoundValueMap** SetMapPtr = AddSetMapImpl(ConstructArgs, bConstructSetMap);
		if (SetMapPtr == nullptr)
		{
			return nullptr;
		}

		TBoundValueMap<ValueType>* SetMap = MakeBoundValueMap<ValueType>(ConstructArgs);

		check(*SetMapPtr == nullptr);
		*SetMapPtr = SetMap;

		return SetMap;
	}

	template <class ValueType>
	inline TBoundValueMap<ValueType>* FAttributeCollection::FindSetMap(const FAttributeMappingKey& MappingKey)
	{
		UScriptStruct* ValueTypeStruct = ValueType::StaticStruct();
		if (!ensureMsgf(ValueTypeStruct == MappingKey.GetValueType(), TEXT("Mismatch between the return value type and mapping key value type")))
		{
			return nullptr;
		}

		return Cast<ValueType>(FindSetMap(MappingKey));
	}

	template <class ValueType>
	inline const TBoundValueMap<ValueType>* FAttributeCollection::FindSetMap(const FAttributeMappingKey& MappingKey) const
	{
		UScriptStruct* ValueTypeStruct = ValueType::StaticStruct();
		if (!ensureMsgf(ValueTypeStruct == MappingKey.GetValueType(), TEXT("Mismatch between the return value type and mapping key value type")))
		{
			return nullptr;
		}

		return Cast<ValueType>(FindSetMap(MappingKey));
	}

	template <class ValueType, typename... TArgs>
	inline TBoundValueMap<ValueType>* FAttributeCollection::FindOrAddSetMap(const FAttributeMappingKey& MappingKey, TArgs... Args)
	{
		UScriptStruct* ValueTypeStruct = ValueType::StaticStruct();
		if (!ensureMsgf(ValueTypeStruct == MappingKey.GetValueType(), TEXT("Mismatch between the return value type and mapping key value type")))
		{
			return nullptr;
		}

		if (FBoundValueMap* Map = FindSetMap(MappingKey))
		{
			return Cast<ValueType>(Map);
		}

		return AddSetMap<ValueType>(MappingKey, Args...);
	}

	inline typename FAttributeCollection::FSetMapIterator FAttributeCollection::CreateSetMapIterator()
	{
		return FSetMapIterator(*this);
	}

	inline typename FAttributeCollection::FConstSetMapIterator FAttributeCollection::CreateConstSetMapIterator() const
	{
		return FConstSetMapIterator(*this);
	}

	template <class ValueType>
	inline TUnboundValueMap<ValueType>* FAttributeCollection::AddMap()
	{
		if (!NamedSet)
		{
			// We are not initialized
			return nullptr;
		}

		UScriptStruct* ValueTypeStruct = ValueType::StaticStruct();

		// Don't construct the map internally, it'll have to use indirection to do so and here we know the concrete type
		constexpr bool bConstructMap = false;

		FUnboundValueMap** MapPtr = AddMapImpl(ValueTypeStruct, bConstructMap);
		if (MapPtr == nullptr)
		{
			return nullptr;
		}

		TUnboundValueMap<ValueType>* Map = MakeUnboundValueMap<ValueType>(ReallocFun);

		check(*MapPtr == nullptr);
		*MapPtr = Map;

		return Map;
	}

	template <class ValueType>
	inline TUnboundValueMap<ValueType>* FAttributeCollection::FindMap()
	{
		return Cast<ValueType>(FindMap(ValueType::StaticStruct()));
	}

	template <class ValueType>
	inline const TUnboundValueMap<ValueType>* FAttributeCollection::FindMap() const
	{
		return Cast<ValueType>(FindMap(ValueType::StaticStruct()));
	}

	template <class ValueType>
	inline TUnboundValueMap<ValueType>* FAttributeCollection::FindOrAddMap()
	{
		if (TUnboundValueMap<ValueType>* Map = FindMap<ValueType>())
		{
			return Map;
		}

		return AddMap<ValueType>();
	}

	inline typename FAttributeCollection::FMapIterator FAttributeCollection::CreateMapIterator()
	{
		return FMapIterator(*this);
	}

	inline typename FAttributeCollection::FConstMapIterator FAttributeCollection::CreateConstMapIterator() const
	{
		return FConstMapIterator(*this);
	}

	inline FAttributeCollectionHeap::FAttributeCollectionHeap()
		: FAttributeCollection(nullptr, &FAllocatorTypeTrait<FDefaultAllocator>::Realloc)
	{
	}

	inline FAttributeCollectionHeap::FAttributeCollectionHeap(const FAttributeNamedSetPtr& InNamedSet)
		: FAttributeCollection(InNamedSet, &FAllocatorTypeTrait<FDefaultAllocator>::Realloc)
	{
	}

	inline FAttributeCollectionStack::FAttributeCollectionStack()
		: FAttributeCollection(nullptr, &FAllocatorTypeTrait<TMemStackAllocator<>>::Realloc)
	{
	}

	inline FAttributeCollectionStack::FAttributeCollectionStack(const FAttributeNamedSetPtr& InNamedSet)
		: FAttributeCollection(InNamedSet, &FAllocatorTypeTrait<TMemStackAllocator<>>::Realloc)
	{
	}

	template<class ContainerType>
	inline TAttributeCollectionSetMapIterator<ContainerType>::TAttributeCollectionSetMapIterator(ContainerType& Collection)
		: EntryPtr(Collection.SetMaps)
		, EntryEndPtr(Collection.SetMaps + Collection.SetMapCount)
	{
	}

	template<class ContainerType>
	inline TAttributeCollectionSetMapIterator<ContainerType>& TAttributeCollectionSetMapIterator<ContainerType>::operator++()
	{
		++EntryPtr;
		return *this;
	}

	template<class ContainerType>
	inline TAttributeCollectionSetMapIterator<ContainerType>::operator bool() const
	{
		return EntryPtr != EntryEndPtr;
	}

	template<class ContainerType>
	inline const FAttributeMappingKey& TAttributeCollectionSetMapIterator<ContainerType>::GetKey() const
	{
		return EntryPtr->Key;
	}

	template<class ContainerType>
	inline UScriptStruct* TAttributeCollectionSetMapIterator<ContainerType>::GetAttributeType() const
	{
		return EntryPtr->Key.GetAttributeType();
	}

	template<class ContainerType>
	inline UScriptStruct* TAttributeCollectionSetMapIterator<ContainerType>::GetValueType() const
	{
		return EntryPtr->Key.GetValueType();
	}

	template<class ContainerType>
	inline typename TAttributeCollectionSetMapIterator<ContainerType>::MapType TAttributeCollectionSetMapIterator<ContainerType>::GetMap() const
	{
		return EntryPtr->Map;
	}

	template<class ContainerType>
	inline TAttributeCollectionMapIterator<ContainerType>::TAttributeCollectionMapIterator(ContainerType& Collection)
		: EntryPtr(Collection.Maps)
		, EntryEndPtr(Collection.Maps + Collection.MapCount)
	{
	}

	template<class ContainerType>
	inline TAttributeCollectionMapIterator<ContainerType>& TAttributeCollectionMapIterator<ContainerType>::operator++()
	{
		++EntryPtr;
		return *this;
	}

	template<class ContainerType>
	inline TAttributeCollectionMapIterator<ContainerType>::operator bool() const
	{
		return EntryPtr != EntryEndPtr;
	}

	template<class ContainerType>
	inline UScriptStruct* TAttributeCollectionMapIterator<ContainerType>::GetValueType() const
	{
		return EntryPtr->ValueType;
	}

	template<class ContainerType>
	inline typename TAttributeCollectionMapIterator<ContainerType>::MapType TAttributeCollectionMapIterator<ContainerType>::GetMap() const
	{
		return EntryPtr->Map;
	}
}

#undef UE_API
