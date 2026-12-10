// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	UObjectHash.cpp: Unreal object name hashes
=============================================================================*/

#include "UObject/UObjectHash.h"
#include "Containers/CompactSet.h"
#include "HAL/LowLevelMemTracker.h"
#include "Misc/AssertionMacros.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "UObject/Class.h"
#include "UObject/GarbageCollectionGlobals.h"
#include "UObject/Package.h"
#include "UObject/RemoteObjectPrivate.h"
#include "UObject/ObjectHandlePrivate.h"
#include "UObject/UObjectIterator.h"
#include "UObject/ObjectVisibility.h"
#include "Templates/Casts.h"
#include "Misc/AsciiSet.h"
#include "Misc/PackageName.h"
#include "Async/ParallelFor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemStats.h"
#include "ProfilingDebugging/MetadataTrace.h"
#include "AutoRTFM.h"

#include <atomic>

#ifndef UE_UOBJECT_HASH_USES_ARRAYS
#	define UE_UOBJECT_HASH_USES_ARRAYS 0
#endif

#if UE_STORE_OBJECT_LIST_INTERNAL_INDEX
	static_assert(sizeof(FName) == 4, "Internal object index optimization depends exploits 4 bytes padding after the FName");
	static_assert(sizeof(UObjectBase) == 40, "UObjectBase size has changed! This optimization relies on a 4 bytes padding after NamePrivate.Please make sure that the new binary layout it optimal");
#endif

DEFINE_LOG_CATEGORY_STATIC(LogUObjectHash, Log, All);

DECLARE_CYCLE_STAT( TEXT( "GetObjectsOfClass" ), STAT_Hash_GetObjectsOfClass, STATGROUP_UObjectHash );

#if !UE_BUILD_TEST && !UE_BUILD_SHIPPING
	DECLARE_CYCLE_STAT( TEXT( "HashObject" ), STAT_Hash_HashObject, STATGROUP_UObjectHash );
	DECLARE_CYCLE_STAT( TEXT( "UnhashObject" ), STAT_Hash_UnhashObject, STATGROUP_UObjectHash );
	DEFINE_STAT( STAT_Hash_NumObjects );
#endif // !UE_BUILD_TEST && !UE_BUILD_SHIPPING

LLM_DEFINE_TAG(UObjectHash, TEXT("UObject hashtables"));

// Global UObject array instance
alignas(PLATFORM_CACHE_LINE_SIZE) FUObjectArray GUObjectArray;

static EInternalObjectFlags GetMandatoryInternalExclusionFlags()
{
	// Common EInternalObjectFlags used in this file to filter out objects.
	static constexpr EInternalObjectFlags MandatoryInternalExclusionFlags =
		EInternalObjectFlags::Unreachable | EInternalObjectFlags::AutoRTFMConstructionAborted;

	return MandatoryInternalExclusionFlags | UE::GetAsyncLoadingInternalFlagsExclusion();
}

static FORCENOINLINE void OnHashFailure(UObjectBaseUtility* Object, const TCHAR* HashName, const TCHAR* FailureKind)
{
	UE_LOGF(LogUObjectHash, Error, "UObject %ls consistency failure (%ls). Checking for memory corruption", HashName, FailureKind);
	UE_CLOGF(!Object->IsValidLowLevelFast(false), LogUObjectHash, Fatal, "IsValidLowLevelFast failure");
	UE_CLOGF(!Object->IsValidLowLevel(), LogUObjectHash, Fatal, "IsValid failure");
	UObjectBaseUtility* Outer = Object->GetOuter();
	UE_CLOGF(Outer && !Outer->IsValidLowLevelFast(false), LogUObjectHash, Fatal, "Outer IsValidLowLevelFast failure");
	UObjectBaseUtility* Class = Object->GetClass();
	UE_CLOGF(Class && !Class->IsValidLowLevelFast(false), LogUObjectHash, Fatal, "Class IsvalidLowLevelFast failure");
	
	UE_LOGF(LogUObjectHash, Fatal, "Unidentified failure for object %ls, hash itself may be corrupted or buggy.", *Object->GetFullName());
}

/**
 * This implementation will use more space than the UE3 implementation. The goal was to make UObjects smaller to save L2 cache space. 
 * The hash is rarely used at runtime. A more space-efficient implementation is possible.
 */

template <typename T>
struct THashBucketIterator;

/*
 * Special hash bucket to conserve memory.
 * Contains a pointer to head element and an optional list of items if more than one element exists in the bucket.
 * The item list is only allocated if needed.
 */
struct FSetHashBucket
{
	typedef TCompactSet<UObjectBase*>::TIterator TIterator;

	/** This always empty set is used to get an iterator if the bucket doesn't use a TCompactSet (has only 1 element) */
	static TCompactSet<UObjectBase*> EmptyBucket;

	/*
	* Acts like an alias for either 1-2 elements or a pointer to a TCompactSet
	* If these are both null, this bucket is empty
	* If the first one is null, but the second one is non-null, then the second one is a TCompactSet pointer
	* If the first one is not null, then it is a uobject ptr, and the second ptr is either null or a second element
	*/
	void* Elements[2];

	FORCEINLINE TCompactSet<UObjectBase*>* GetItems()
	{
		if (Elements[1] && !Elements[0])
		{
			return (TCompactSet<UObjectBase*>*)Elements[1];
		}
		return nullptr;
	}

	FORCEINLINE const TCompactSet<UObjectBase*>* GetItems() const
	{
		if (Elements[1] && !Elements[0])
		{
			return (TCompactSet<UObjectBase*>*)Elements[1];
		}
		return nullptr;
	}

	/** Constructor */
	FORCEINLINE FSetHashBucket()
	{
		Elements[0] = nullptr;
		Elements[1] = nullptr;
	}

	FORCEINLINE ~FSetHashBucket()
	{
		delete GetItems();
	}

	/** Adds an Object to the bucket */
	FORCEINLINE void Add(UObjectBase* Object)
	{
		TCompactSet<UObjectBase*>* Items = GetItems();
		if (Items)
		{
			Items->Add(Object);
		}
		else if (Elements[0] && Elements[1])
		{
			Items = new TCompactSet<UObjectBase*>();
			Items->Add((UObjectBase*)Elements[0]);
			Items->Add((UObjectBase*)Elements[1]);
			Items->Add(Object);
			Elements[0] = nullptr;
			Elements[1] = Items;
		}
		else if (Elements[0])
		{
			Elements[1] = Object;
		}
		else
		{
			Elements[0] = Object;
			checkSlow(!Elements[1]);
		}
	}

	/** Removes an Object from the bucket */
	FORCEINLINE int32 Remove(UObjectBase* Object)
	{
		int32 Result = 0;
		TCompactSet<UObjectBase*>* Items = GetItems();
		if (Items)
		{
			Result = Items->Remove(Object);
			if (Items->Num() <= 2)
			{
				auto It = TCompactSet<UObjectBase*>::TIterator(*Items);
				Elements[0] = *It;
				checkSlow((bool)It);
				++It;
				Elements[1] = *It;
				delete Items;
			}
		}
		else if (Object == Elements[1])
		{
			Result = 1;
			Elements[1] = nullptr;
		}
		else if (Object == Elements[0])
		{
			Result = 1;
			Elements[0] = Elements[1];
			Elements[1] = nullptr;
		}
		return Result;
	}

	/** Checks if an Object exists in this bucket */
	FORCEINLINE bool Contains(UObjectBase* Object) const
	{
		const TCompactSet<UObjectBase*>* Items = GetItems();
		if (Items)
		{
			return Items->Contains(Object);
		}
		return Object == Elements[0] || Object == Elements[1];
	}

	/** Returns the number of Objects in this bucket */
	FORCEINLINE int32 Num() const
	{
		const TCompactSet<UObjectBase*>* Items = GetItems();
		if (Items)
		{
			return Items->Num();
		}
		return !!Elements[0] + !!Elements[1];
	}

	/** Returns the amount of memory allocated for and by Items TCompactSet */
	FORCEINLINE SIZE_T GetAllocatedSize() const
	{
		const TCompactSet<UObjectBase*>* Items = GetItems();
		if (Items)
		{
			return sizeof(*Items) + Items->GetAllocatedSize();
		}
		return 0;
	}

	void Shrink()
	{
		TCompactSet<UObjectBase*>* Items = GetItems();
		if (Items)
		{
			Items->Compact();
		}
	}

	FORCEINLINE struct THashBucketIterator<FSetHashBucket> CreateIterator();

	/** Gets an iterator for the TCompactSet in this bucket or for the EmptyBucker if Items is null */
	FORCEINLINE TCompactSet<UObjectBase*>::TIterator GetIterator()
	{
		TCompactSet<UObjectBase*>* Items = GetItems();
		return Items ? Items->CreateIterator() : EmptyBucket.CreateIterator();
	}
};

TCompactSet<UObjectBase*> FSetHashBucket::EmptyBucket;


/*
 * Special hash bucket to conserve memory.
 * Contains a pointer to head element or an optional array of items if more than one element exists in the bucket.
 */
struct FArrayHashBucket
{
	struct FObjectsArray : public TArray<UObjectBase*>
	{
		FORCEINLINE bool Remove(UObjectBase* Object)
		{
			const uint32 Index = TArray<UObjectBase*>::Find(Object);
			if (Index != INDEX_NONE)
			{
				RemoveAt(Index, 1);

				return true;
			}

			return false;
		}

		FObjectsArray()
		{
			static_assert(offsetof(FObjectsArray, ArrayNum) == sizeof(UObjectBase*));	// make sure that offset of ArrayNum and ArrayMax for TArray is at 8 bytes, to be aliased with Elements[1]
		}
	};

	typedef FObjectsArray::TIterator TIterator;

	/** This always empty array is used to get an iterator if the bucket doesn't use a TArray (has only 1 element) */
	static FObjectsArray EmptyBucket;

	/*
	 * A union that contains one element or acts as a binary alias for a TArray
	 * TArray's binary representation is { UObjectBase* ptr, uint32 ArrayNum, uint32 ArrayMax }
	 * So the first Element is always a pointer to either UObjectBase itself or to an array of UObjectBase
	 * If the second Element is non-null, then ArrayNum is initialized and the whole union is a TArray now
	 */
	union
	{
		FObjectsArray ObjectsList;
		struct
		{
			UObjectBase* Elements[2];
		};
	};

	static_assert(sizeof(ObjectsList) == sizeof(Elements));

	FORCEINLINE FObjectsArray* GetItems()
	{
		if (ObjectsList.Num())
		{
			return &ObjectsList;
		}
		return nullptr;
	}

	FORCEINLINE const FObjectsArray* GetItems() const
	{
		if (ObjectsList.Num())
		{
			return &ObjectsList;
		}
		return nullptr;
	}

	FORCEINLINE FArrayHashBucket()
		: Elements{ nullptr, nullptr }
	{
	}

	FORCEINLINE FArrayHashBucket(const FArrayHashBucket& Other)
		: Elements{ Other.Elements[0], Other.Elements[1] }
	{
	}

	FORCEINLINE ~FArrayHashBucket()
	{
		FObjectsArray* List = GetItems();
		if (List)
		{
			DestroyList(List);
		}
	}

	FORCEINLINE void DestroyList(FObjectsArray* List)
	{
		List->~FObjectsArray();
	}

	/** Adds an Object to the bucket */
	FORCEINLINE int32 Add(UObjectBase* Object)
	{
		FObjectsArray* Items = GetItems();
		if (Items)
		{
			return Items->Add(Object);
		}
		else if (Elements[0])
		{
			UObjectBase* Tmp = Elements[0];
			new (&ObjectsList) FObjectsArray();
			ObjectsList.Add(Tmp);
			return ObjectsList.Add(Object);
		}
		else
		{
			Elements[0] = Object;
			checkSlow(!Elements[1]);
			return 0;
		}
	}

	/** Removes an Object from the bucket */
	FORCEINLINE int32 Remove(UObjectBase* Object)
	{
		FObjectsArray* Items = GetItems();
		if (Items)
		{
			if (Items->Remove(Object))
			{
				if (Items->Num() == 1)
				{
					UObjectBase* Tmp = (*Items)[0];
					DestroyList(Items);
					Elements[0] = Tmp;
					Elements[1] = nullptr;
				}

				return 1;
			}
		}
		else if (Object == Elements[0])
		{
			Elements[0] = nullptr;
			return 1;
		}
		return 0;
	}

	/** Checks if an Object exists in this bucket */
	FORCEINLINE bool Contains(UObjectBase* Object) const
	{
		const FObjectsArray* Items = GetItems();
		if (Items)
		{
			return Items->Contains(Object);
		}
		return Object == Elements[0];
	}

	/** Returns the number of Objects in this bucket */
	FORCEINLINE int32 Num() const
	{
		const FObjectsArray* Items = GetItems();
		if (Items)
		{
			return Items->Num();
		}
		return !!Elements[0];
	}

	/** Returns the amount of memory allocated for and by Items TArray */
	FORCEINLINE SIZE_T GetAllocatedSize() const
	{
		const FObjectsArray* Items = GetItems();
		if (Items)
		{
			return Items->GetAllocatedSize();
		}
		return 0;
	}

	void Shrink()
	{
		FObjectsArray* Items = GetItems();
		if (Items)
		{
			Items->Shrink();
		}
	}

	FORCEINLINE struct THashBucketIterator<FArrayHashBucket> CreateIterator();

	/** Gets an iterator for the TArray in this bucket or for the EmptyBucker if Items is null */
	FORCEINLINE TIterator GetIterator()
	{
		FObjectsArray* Items = GetItems();
		return Items ? Items->CreateIterator() : EmptyBucket.CreateIterator();
	}
};

typename FArrayHashBucket::FObjectsArray FArrayHashBucket::EmptyBucket;


/** Hash Bucket Iterator. Iterates over all Objects in the bucket */
template <typename T>
struct THashBucketIterator
{
	T& Bucket;
	typename T::TIterator Iterator;
	bool bItems;
	bool bReachedEndNoItems;
	bool bSecondItem;

	FORCEINLINE THashBucketIterator(T& InBucket)
		: Bucket(InBucket)
		, Iterator(InBucket.GetIterator())
		, bItems(!!InBucket.GetItems())
		, bReachedEndNoItems(!InBucket.Elements[0] && !InBucket.Elements[1])
		, bSecondItem(false)
	{
	}

	/** Advances the iterator to the next element. */
	FORCEINLINE THashBucketIterator& operator++()
	{
		if (bItems)
		{
			++Iterator;
		}
		else
		{
			bReachedEndNoItems = bSecondItem || !Bucket.Elements[1];
			bSecondItem = true;
		}
		return *this;
	}

	/** conversion to "bool" returning true if the iterator is valid. */
	FORCEINLINE explicit operator bool() const
	{
		if (bItems)
		{
			return (bool)Iterator;
		}
		else
		{
			return !bReachedEndNoItems;
		}
	}

	/** inverse of the "bool" operator */
	FORCEINLINE bool operator !() const
	{
		return !(bool)*this;
	}

	FORCEINLINE UObjectBase*& operator*()
	{
		if (bItems)
		{
			return *Iterator;
		}
		else
		{
			return (UObjectBase*&)Bucket.Elements[!!bSecondItem];
		}
	}
};

FORCEINLINE THashBucketIterator<FArrayHashBucket> FArrayHashBucket::CreateIterator()
{
	return THashBucketIterator(*this);
}

FORCEINLINE THashBucketIterator<FSetHashBucket> FSetHashBucket::CreateIterator()
{
	return THashBucketIterator(*this);
}

#if UE_UOBJECT_HASH_USES_ARRAYS
	using FHashBucketIterator = THashBucketIterator<FArrayHashBucket>;
	using FHashBucket = FArrayHashBucket;
#else
	// For example Editor builds need to use FSetHashBucket as a bucket type since we have a significantly higher number of UObjects than on a client, so perf with FArrayHashBucket will degrade
	using FHashBucketIterator = THashBucketIterator<FSetHashBucket>;
	using FHashBucket = FSetHashBucket;
#endif


/**
* Wrapper around a TMap with FHashBucket values that supports read only locks
*/
template <typename T, typename K = FHashBucket>
class TBucketMap : private TMap<T, K>
{
	typedef TMap<T, K> Super;
#if !UE_BUILD_SHIPPING
	int32 ReadOnlyLock = 0;
#endif // !UE_BUILD_SHIPPING
public:

	using Super::begin;
	using Super::end;
	using Super::GetAllocatedSize;
	using Super::Find;
	using Super::Num;
	using Super::FindChecked;

	FORCEINLINE void LockReadOnly()
	{
#if !UE_BUILD_SHIPPING
		ReadOnlyLock++;
#endif
	}
	FORCEINLINE void UnlockReadOnly()
	{
#if !UE_BUILD_SHIPPING
		ReadOnlyLock--;
		check(ReadOnlyLock >= 0);
#endif
	}

	FORCEINLINE void Compact()
	{
#if !UE_BUILD_SHIPPING
		UE_CLOGF(ReadOnlyLock != 0, LogObj, Fatal, "Trying to modify UObject map (Compact) that is currently being iterated. Please make sure you're not creating new UObjects or Garbage Collecting while iterating UObject hash tables.");
#endif
		Super::Compact();
	}

	FORCEINLINE void Add(const T& Key)
	{
#if !UE_BUILD_SHIPPING
		UE_CLOGF(ReadOnlyLock != 0, LogObj, Fatal, "Trying to modify UObject map (Add) that is currently being iterated. Please make sure you're not creating new UObjects or Garbage Collecting while iterating UObject hash tables.");
#endif
		Super::Add(Key);
	}

	FORCEINLINE void Remove(const T& Key)
	{
#if !UE_BUILD_SHIPPING
		UE_CLOGF(ReadOnlyLock != 0, LogObj, Fatal, "Trying to modify UObject map (Remove) that is currently being iterated. Please make sure you're not creating new UObjects or Garbage Collecting while iterating UObject hash tables.");
#endif
		Super::Remove(Key);
	}

	FORCEINLINE K& FindOrAdd(const T& Key)
	{
#if !UE_BUILD_SHIPPING
		UE_CLOGF(ReadOnlyLock != 0, LogObj, Fatal, "Trying to modify UObject map (FindOrAdd) that is currently being iterated. Please make sure you're not creating new UObjects or Garbage Collecting while iterating UObject hash tables.");
#endif
		return Super::FindOrAdd(Key);
	}

	FORCEINLINE K& FindOrAdd(T&& Key)
	{
#if !UE_BUILD_SHIPPING
		UE_CLOGF(ReadOnlyLock != 0, LogObj, Fatal, "Trying to modify UObject map (FindOrAdd) that is currently being iterated. Please make sure you're not creating new UObjects or Garbage Collecting while iterating UObject hash tables.");
#endif
		return Super::FindOrAdd(Key);
	}
};

/**
 * Simple TBucketMap read only lock scope
 */
template <typename T>
struct TBucketMapLock
{
	T& Map;
	explicit FORCEINLINE TBucketMapLock(T& InMap)
		: Map(InMap)
	{
		Map.LockReadOnly();
	}
	FORCEINLINE ~TBucketMapLock()
	{
		Map.UnlockReadOnly();
	}
};

/**
 * Detects modifications of a structure while it is being iterated
 */
class AUTORTFM_DISABLE FReadOnlyLockTracker
{
#if !UE_BUILD_SHIPPING
	int32 ReadOnlyLock = 0;
#endif
public:
	FORCEINLINE void LockReadOnly()
	{
#if !UE_BUILD_SHIPPING
		ReadOnlyLock++;
#endif
	}
	FORCEINLINE void UnlockReadOnly()
	{
#if !UE_BUILD_SHIPPING
		ReadOnlyLock--;
		check(ReadOnlyLock >= 0);
#endif
	}
	FORCEINLINE void CheckWritable(const TCHAR* Operation) const
	{
#if !UE_BUILD_SHIPPING
		UE_CLOGF(ReadOnlyLock != 0, LogObj, Fatal, "Trying to modify UObject %ls that is currently being iterated. Please make sure you're not creating new UObjects or Garbage Collecting while iterating UObject hash tables.", Operation);
#endif
	}
};

/**
 * List of GUObjectArray indices that stores small lists inline.
 * Removing an element moves the last element into its position, so users that track positions must update the moved element.
 */
class AUTORTFM_DISABLE FObjectIndexList
{
public:
	static constexpr int32 NumInlineElements = 2;

	FORCEINLINE FObjectIndexList()
		: HeapData(nullptr)
	{
	}

	FORCEINLINE FObjectIndexList(FObjectIndexList&& Other)
		: HeapData(nullptr)
	{
		MoveFrom(Other);
	}

	FORCEINLINE FObjectIndexList& operator=(FObjectIndexList&& Other)
	{
		if (this != &Other)
		{
			if (MaxElements)
			{
				FMemory::Free(HeapData);
			}
			MoveFrom(Other);
		}
		return *this;
	}

	FObjectIndexList(const FObjectIndexList&) = delete;
	FObjectIndexList& operator=(const FObjectIndexList&) = delete;

	FORCEINLINE ~FObjectIndexList()
	{
		if (MaxElements)
		{
			FMemory::Free(HeapData);
		}
	}

	FORCEINLINE int32 Num() const
	{
		return NumElements;
	}

	FORCEINLINE bool IsValidPosition(int32 Position) const
	{
		return Position >= 0 && Position < NumElements;
	}

	FORCEINLINE int32 operator[](int32 Position) const
	{
		checkSlow(IsValidPosition(Position));
		return GetData()[Position];
	}

	FORCEINLINE const int32* begin() const
	{
		return GetData();
	}

	FORCEINLINE const int32* end() const
	{
		return GetData() + NumElements;
	}

	/** Adds an object index and returns its position in the list */
	FORCEINLINE int32 Add(int32 ObjectIndex)
	{
		if (NumElements == (MaxElements ? MaxElements : NumInlineElements))
		{
			ResizeAllocation(QuantizeCapacity(MaxElements ? MaxElements + MaxElements / 2 : 2 * NumInlineElements));
		}
		GetData()[NumElements] = ObjectIndex;
		return NumElements++;
	}

	/**
	 * Removes the object index at the specified position by moving the last object index into its place
	 * @return The object index that moved to Position or INDEX_NONE if the removed element was the last one
	 */
	FORCEINLINE int32 RemoveAtSwap(int32 Position)
	{
		check(IsValidPosition(Position));
		int32* Data = GetData();
		int32 MovedObjectIndex = INDEX_NONE;
		--NumElements;
		if (Position != NumElements)
		{
			MovedObjectIndex = Data[NumElements];
			Data[Position] = MovedObjectIndex;
		}
		// Shrinking only when the list is a quarter full, and moving inline only below the inline capacity, avoids reallocating when objects of a class are repeatedly created and destroyed
		if (MaxElements && (NumElements < NumInlineElements || NumElements < MaxElements / 4))
		{
			const int32 NewMaxElements = NumElements < NumInlineElements ? NumInlineElements : QuantizeCapacity(NumElements * 2);
			if (NewMaxElements < MaxElements)
			{
				ResizeAllocation(NewMaxElements);
			}
		}
		return MovedObjectIndex;
	}

	void Shrink()
	{
		if (MaxElements)
		{
			const int32 NewMaxElements = NumElements <= NumInlineElements ? NumInlineElements : QuantizeCapacity(NumElements);
			if (NewMaxElements < MaxElements)
			{
				ResizeAllocation(NewMaxElements);
			}
		}
	}

	FORCEINLINE SIZE_T GetAllocatedSize() const
	{
		return MaxElements * sizeof(int32);
	}

private:
	FORCEINLINE int32* GetData()
	{
		return MaxElements ? HeapData : InlineData;
	}

	FORCEINLINE const int32* GetData() const
	{
		return MaxElements ? HeapData : InlineData;
	}

	FORCEINLINE void MoveFrom(FObjectIndexList& Other)
	{
		NumElements = Other.NumElements;
		MaxElements = Other.MaxElements;
		if (MaxElements)
		{
			HeapData = Other.HeapData;
		}
		else
		{
			FMemory::Memcpy(InlineData, Other.InlineData, sizeof(InlineData));
		}
		Other.NumElements = 0;
		Other.MaxElements = 0;
	}

	static int32 QuantizeCapacity(int32 NumIndices)
	{
		return (int32)(FMemory::QuantizeSize(NumIndices * sizeof(int32)) / sizeof(int32));
	}

	void ResizeAllocation(int32 NewMaxElements)
	{
		checkSlow(NewMaxElements >= NumElements);
		if (NewMaxElements <= NumInlineElements)
		{
			if (MaxElements)
			{
				int32* OldData = HeapData;
				FMemory::Memcpy(InlineData, OldData, NumElements * sizeof(int32));
				FMemory::Free(OldData);
				MaxElements = 0;
			}
		}
		else if (MaxElements)
		{
			HeapData = static_cast<int32*>(FMemory::Realloc(HeapData, NewMaxElements * sizeof(int32)));
			MaxElements = NewMaxElements;
		}
		else
		{
			int32* NewData = static_cast<int32*>(FMemory::Malloc(NewMaxElements * sizeof(int32)));
			FMemory::Memcpy(NewData, InlineData, NumElements * sizeof(int32));
			HeapData = NewData;
			MaxElements = NewMaxElements;
		}
	}

	union
	{
		int32* HeapData;
		int32 InlineData[NumInlineElements];
	};
	int32 NumElements = 0;
	/** Number of elements in the heap allocation, 0 if the elements are stored inline */
	int32 MaxElements = 0;
};

/**
 * Hash links of one object, stored in a table indexed by the object's GUObjectArray index.
 * Links that are not in use are INDEX_NONE.
 */
struct FUObjectHashLinks
{
	/** Tagged link to the next name group in the name hash bucket, only in the first object of a name group. Bit 31 is set in every other object, see FUObjectHashTables::NotFirstInGroupFlag */
	uint32 NameGroupNext;
	/** Circular list of the objects with the same name */
	int32 NameNext;
	int32 NamePrev;
	/** Tagged link to the next object in the outer hash bucket. Bit 31 stores FUObjectHashTables::NoInnersFlag */
	uint32 OuterHashNext;
	/** Tagged link to the next inner group in the inner group hash bucket, only in the first object of an inner group. Bit 31 is set in every other object, see FUObjectHashTables::NotFirstInGroupFlag */
	uint32 InnerGroupNext;
	/** Circular list of the objects with the same outer */
	int32 InnerNext;
	int32 InnerPrev;
#if !UE_STORE_OBJECT_LIST_INTERNAL_INDEX
	/** Position of this object in the object list of its class */
	int32 ClassListPosition;
#endif
};

/**
 * Calculates the object's hash just using the object's name index
 *
 * @param ObjName the object's name to use the index of
 */
static FORCEINLINE uint32 GetObjectHash(FName ObjName)
{
	return GetTypeHash(ObjName);
}

/**
 * Calculates the object's hash just using the object's name index added with the outer.
 * Yields much better spread in the hash buckets, but requires knowledge of the outer, which isn't available in all cases.
 *
 * @param ObjName the object's name to use the index of
 * @param Outer the object's outer pointer treated as an int32
 */
static FORCEINLINE uint32 GetObjectOuterHash(FName ObjName, PTRINT Outer)
{
	return GetTypeHash(ObjName) + static_cast<uint32>(Outer >> 6);
}

/** Returns the item of a hashed object from its GUObjectArray index. Hashed objects are live, so the index is not validated */
static FORCEINLINE FUObjectItem* GetHashedObjectItem(int32 ObjectIndex)
{
	return GUObjectArray.GetObjectItemArrayUnsafe().GetObjectPtrUnchecked(ObjectIndex);
}

/** Returns a hashed object from its GUObjectArray index */
static FORCEINLINE UObjectBase* GetHashedObject(int32 ObjectIndex)
{
	return GetHashedObjectItem(ObjectIndex)->GetObject();
}

/**
 * Buckets of a hash of objects. Each bucket stores a tagged link to its first object with bit 31 set, see FUObjectHashTables::LinkIndexBits. All bits set means that the bucket is empty.
 * The number of buckets grows by one when the next bucket is split in two (linear hashing), so the cost of growing is spread over the objects that are added and no object is moved more than once for each doubling.
 * The buckets are stored in chunks, adding a bucket never moves the existing ones.
 */
class AUTORTFM_DISABLE FObjectHashBuckets
{
public:
	static constexpr int32 NumBucketsPerChunk = 16 * 1024;

	FObjectHashBuckets() = default;
	FObjectHashBuckets(const FObjectHashBuckets&) = delete;
	FObjectHashBuckets& operator=(const FObjectHashBuckets&) = delete;

	~FObjectHashBuckets()
	{
		for (uint32* Chunk : Chunks)
		{
			FMemory::Free(Chunk);
		}
	}

	/** Allocates empty buckets. The number of buckets must be a power of two and a multiple of NumBucketsPerChunk */
	void Init(int32 InNumBuckets)
	{
		check(Chunks.Num() == 0 && FMath::IsPowerOfTwo(InNumBuckets) && InNumBuckets % NumBucketsPerChunk == 0);
		NumBaseBuckets = InNumBuckets;
		NumSplitBuckets = 0;
		for (int32 NumBuckets = 0; NumBuckets < InNumBuckets; NumBuckets += NumBucketsPerChunk)
		{
			AddChunk();
		}
	}

	FORCEINLINE int32 Num() const
	{
		return NumBaseBuckets + NumSplitBuckets;
	}

	FORCEINLINE uint32& operator[](int32 BucketIndex)
	{
		return Chunks[BucketIndex / NumBucketsPerChunk][BucketIndex % NumBucketsPerChunk];
	}

	FORCEINLINE uint32 operator[](int32 BucketIndex) const
	{
		return Chunks[BucketIndex / NumBucketsPerChunk][BucketIndex % NumBucketsPerChunk];
	}

	/** Returns the bucket of a hash */
	FORCEINLINE uint32& FindBucket(uint32 Hash)
	{
		return (*this)[GetBucketIndex(Hash)];
	}

	FORCEINLINE uint32 FindBucket(uint32 Hash) const
	{
		return (*this)[GetBucketIndex(Hash)];
	}

	/** Returns the index of the hash bit that selects which objects move when a bucket is split */
	FORCEINLINE uint32 GetSplitHashBit() const
	{
		return FMath::FloorLog2((uint32)NumBaseBuckets);
	}

	/** Returns the link to the first object of the bucket that is split next */
	FORCEINLINE uint32 GetNextBucketToSplit() const
	{
		return (*this)[NumSplitBuckets];
	}

	/** Replaces the bucket that is split next with the link to the objects that stay in it and adds a bucket for the objects that move */
	void SplitNextBucket(uint32 FirstObjectThatStays, uint32 FirstObjectThatMoves)
	{
		const int32 NewBucketIndex = NumBaseBuckets + NumSplitBuckets;
		if (NewBucketIndex / NumBucketsPerChunk >= Chunks.Num())
		{
			AddChunk();
		}
		(*this)[NumSplitBuckets] = FirstObjectThatStays;
		(*this)[NewBucketIndex] = FirstObjectThatMoves;
		if (++NumSplitBuckets == NumBaseBuckets)
		{
			NumBaseBuckets *= 2;
			NumSplitBuckets = 0;
		}
	}

	SIZE_T GetAllocatedSize() const
	{
		return Chunks.GetAllocatedSize() + (SIZE_T)Chunks.Num() * NumBucketsPerChunk * sizeof(uint32);
	}

private:
	FORCEINLINE int32 GetBucketIndex(uint32 Hash) const
	{
		// The buckets below NumSplitBuckets are already split, their objects use one more bit of the hash
		uint32 BucketIndex = Hash & ((uint32)NumBaseBuckets - 1);
		if (BucketIndex < (uint32)NumSplitBuckets)
		{
			BucketIndex = Hash & ((uint32)NumBaseBuckets * 2 - 1);
		}
		return (int32)BucketIndex;
	}

	void AddChunk()
	{
		uint32* Chunk = static_cast<uint32*>(FMemory::Malloc(NumBucketsPerChunk * sizeof(uint32)));
		// All bits set makes every bucket empty
		FMemory::Memset(Chunk, 0xff, NumBucketsPerChunk * sizeof(uint32));
		Chunks.Add(Chunk);
	}

	TArray<uint32*> Chunks;
	/** Number of buckets at the start of the current doubling, a power of two */
	int32 NumBaseBuckets = 0;
	/** Number of buckets that have been split in the current doubling */
	int32 NumSplitBuckets = 0;
};

/**
 * Hash of groups of objects that share a key. Each group is a circular list of its objects in the order in which they were hashed. A rename hashes the object again, which moves it to the end of its groups.
 * The first object of each group links the groups in a bucket.
 */
struct AUTORTFM_DISABLE FObjectGroupHash
{
	FObjectHashBuckets Buckets;
	int32 NumGroups = 0;
	/** Index of the first hash bit stored in the tags of the links of this hash, see FUObjectHashTables::GetHashTag */
	uint32 FirstTagHashBit = 0;
};

/** Groups objects with the same name */
struct AUTORTFM_DISABLE FNameGroupTraits
{
	using FKey = FName;
	static constexpr uint32 FUObjectHashLinks::* GroupNext = &FUObjectHashLinks::NameGroupNext;
	static constexpr int32 FUObjectHashLinks::* Next = &FUObjectHashLinks::NameNext;
	static constexpr int32 FUObjectHashLinks::* Prev = &FUObjectHashLinks::NamePrev;

	static FORCEINLINE uint32 GetKeyHash(FName Name)
	{
		return GetObjectHash(Name);
	}

	static FORCEINLINE FName GetObjectKey(const UObjectBase* Object)
	{
		return Object->GetFName();
	}
};

/**
 * Groups objects with the same outer.
 * The key is the outer pointer, which is never dereferenced because outers can be destroyed before their inners, for example when purging all objects on exit.
 */
struct AUTORTFM_DISABLE FInnerGroupTraits
{
	using FKey = const UObjectBase*;
	static constexpr uint32 FUObjectHashLinks::* GroupNext = &FUObjectHashLinks::InnerGroupNext;
	static constexpr int32 FUObjectHashLinks::* Next = &FUObjectHashLinks::InnerNext;
	static constexpr int32 FUObjectHashLinks::* Prev = &FUObjectHashLinks::InnerPrev;

	static FORCEINLINE uint32 GetKeyHash(const UObjectBase* Outer)
	{
		return (uint32)UE::MurmurFinalize64((uint64)(UPTRINT)Outer);
	}

	static FORCEINLINE const UObjectBase* GetObjectKey(const UObjectBase* Object)
	{
		return UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object);
	}
};

class AUTORTFM_DISABLE FUObjectHashTables
{
	/** Critical section that guards against concurrent adds from multiple threads */
	FTransactionallySafeCriticalSection CriticalSection;

	/** Number of objects in each chunk of the link table */
	static constexpr int32 NumLinksPerChunk = 64 * 1024;
	/** Min number of buckets of the hashes */
	static constexpr int32 MinNumHashBuckets = 16 * 1024;
	/**
	 * Number of object slots of the GUObjectArray capacity for each bucket that a hash starts with. A hash that starts near the size it reaches splits fewer buckets and keeps more of the hash bits in its tags useful, see GetHashTag.
	 * A hash grows to one bucket for each entry anyway, so the initial buckets cost no memory when the hash fills them. The values make a game fill them when it uses a third of its object limit and has about 2 objects for each name and 4 objects for each outer.
	 */
	static constexpr uint32 NumObjectSlotsPerInitialNameBucket = 8;
	static constexpr uint32 NumObjectSlotsPerInitialOuterHashBucket = 8;
	static constexpr uint32 NumObjectSlotsPerInitialInnerBucket = 16;
	/** Max number of buckets that the hashes start with, which limits their memory at startup when the object limit is high */
	static constexpr int32 MaxInitialNumNameBuckets = 256 * 1024;
	static constexpr int32 MaxInitialNumOuterHashBuckets = 512 * 1024;
	static constexpr int32 MaxInitialNumInnerBuckets = 128 * 1024;
	/** Max average number of entries per bucket, a hash splits one bucket for each entry added above it. A find that misses walks a whole bucket, so a higher value makes the finds slower */
	static constexpr int32 MaxEntriesPerHashBucket = 1;

	/** Hash links of all hashed objects, indexed by GUObjectArray index. A chunk is allocated when the first object in it is hashed and is freed only when the tables are destroyed */
	TArray<FUObjectHashLinks*> LinkChunks;

	/**
	 * Tagged links store the next object index in the low LinkIndexBits bits and bits of the hash of that next object in the bits above, up to bit 30. The buckets store the same for their first object.
	 * The tag lets bucket walks skip objects with a different hash without reading the objects, and reach an object with the same hash without reading its links first.
	 * The tag stores the hash bits that follow the bits used by the initial number of buckets of its hash. These are the bits that select the objects that move when a bucket is split, so a split only reads the links, see SplitNextHashBucket.
	 * Bit 31 is a flag of the object that owns the link, see NoInnersFlag and NotFirstInGroupFlag. A link that is copied keeps the flag of its destination, see SetTaggedLink.
	 */
	uint32 LinkIndexBits = 31;
	uint32 LinkIndexMask = (1u << 31) - 1;
	uint32 LinkTagMask = 0;

	/** Bit 31 of a tagged link. It is set in all links of an object that is not hashed and in every bucket */
	static constexpr uint32 LinkFlag = 1u << 31;
	/**
	 * Set in OuterHashNext of an object that is not the outer of other objects, so most objects need no inner group search.
	 * The flag can stay clear after the last inner is removed, the search then sets it.
	 */
	static constexpr uint32 NoInnersFlag = LinkFlag;
	/**
	 * Set in NameGroupNext and InnerGroupNext of an object that is not the first object of its group. Only the first object is linked from the bucket.
	 * Removing any other object does not search the bucket, and a walk of a group ends at the object that has the flag clear.
	 */
	static constexpr uint32 NotFirstInGroupFlag = LinkFlag;

public:

	/** Groups of objects with the same name */
	FObjectGroupHash NameGroups;

	/** Buckets of objects hashed by name and outer */
	FObjectHashBuckets OuterHashBuckets;
	int32 NumOuterHashEntries = 0;
	/** Index of the first hash bit stored in the tags of OuterHashNext, see GetHashTag */
	uint32 OuterHashFirstTagHashBit = 0;

	/** Groups of objects with the same outer */
	FObjectGroupHash InnerGroups;
	/** Detects modifications of the groups of objects with the same outer while they are being iterated */
	FReadOnlyLockTracker InnerGroupsLock;
	/** Outers that had inners before they had an index, see MarkAsOuter */
	TSet<const UObjectBase*> OutersWithoutIndex;

	/** Map of class to the indices of the objects of the class */
	TBucketMap<UClass*, FObjectIndexList> ClassToObjectListMap;
	TMap<UClass*, TSet<UClass*> > ClassToChildListMap;
	std::atomic<uint64> AllClassesVersion;
	std::atomic<uint64> NativeClassesVersion;

	/** Map of package to the object their contain. */
	TBucketMap<UPackage*> PackageToObjectListMap;
	/** Map of object to their external package. */
	TMap<UObjectBase*, UPackage*> ObjectToPackageMap;

#if UE_WITH_REMOTE_OBJECT_HANDLE
	TBucketMap<uint32> HashId;
#endif

	FUObjectHashTables()
		: AllClassesVersion(0)
		, NativeClassesVersion(0)
	{
	}

	~FUObjectHashTables()
	{
		for (FUObjectHashLinks* Chunk : LinkChunks)
		{
			FMemory::Free(Chunk);
		}
	}

	void ShrinkMaps()
	{
		const EParallelForFlags BaseFlags = FTaskGraphInterface::IsRunning() ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread;
		double StartTime = FPlatformTime::Seconds();
		constexpr int32 NumHashTables = UE_WITH_REMOTE_OBJECT_HANDLE ? 5 : 4;
		ParallelFor(NumHashTables,
			[this](int32 Index)
		{
			switch (Index)
			{
			case 0:
				ClassToObjectListMap.Compact();
				for (auto& Pair : ClassToObjectListMap)
				{
					Pair.Value.Shrink();
				}
				break;
			case 1:
				ClassToChildListMap.Compact();
				for (auto& Pair : ClassToChildListMap)
				{
					Pair.Value.Shrink();
				}
				break;
			case 2:
				PackageToObjectListMap.Compact();
				for (auto& Pair : PackageToObjectListMap)
				{
					Pair.Value.Shrink();
				}
				break;
			case 3:
				ObjectToPackageMap.Compact();
				break;
#if UE_WITH_REMOTE_OBJECT_HANDLE
			case 4:
				HashId.Compact();
				break;
#endif
			}
		}, BaseFlags | EParallelForFlags::Unbalanced);
		UE_LOGF(LogUObjectHash, Log, "Compacting FUObjectHashTables data took %6.2fms", 1000.0f * float(FPlatformTime::Seconds() - StartTime));
	}

	/** Returns the links of an object or null if no object in the link chunk of the object has been hashed */
	FORCEINLINE const FUObjectHashLinks* FindLinks(int32 ObjectIndex) const
	{
		const int32 ChunkIndex = ObjectIndex / NumLinksPerChunk;
		if (ObjectIndex >= 0 && ChunkIndex < LinkChunks.Num() && LinkChunks[ChunkIndex])
		{
			return LinkChunks[ChunkIndex] + ObjectIndex % NumLinksPerChunk;
		}
		return nullptr;
	}

	FORCEINLINE FUObjectHashLinks* FindLinks(int32 ObjectIndex)
	{
		return const_cast<FUObjectHashLinks*>(static_cast<const FUObjectHashTables*>(this)->FindLinks(ObjectIndex));
	}

	/** Returns the links of an object whose link chunk is known to be allocated */
	FORCEINLINE const FUObjectHashLinks& GetLinks(int32 ObjectIndex) const
	{
		checkSlow(FindLinks(ObjectIndex));
		return LinkChunks[ObjectIndex / NumLinksPerChunk][ObjectIndex % NumLinksPerChunk];
	}

	FORCEINLINE FUObjectHashLinks& GetLinks(int32 ObjectIndex)
	{
		checkSlow(FindLinks(ObjectIndex));
		return LinkChunks[ObjectIndex / NumLinksPerChunk][ObjectIndex % NumLinksPerChunk];
	}

	FUObjectHashLinks& GetOrAllocateLinks(int32 ObjectIndex);

	/** Returns the tag of a hash for the links of a hash that stores the hash bits from FirstTagHashBit */
	FORCEINLINE uint32 GetHashTag(uint32 Hash, uint32 FirstTagHashBit) const
	{
		return ((Hash >> FirstTagHashBit) << LinkIndexBits) & LinkTagMask;
	}

	FORCEINLINE uint32 GetTaggedLinkTag(uint32 Link) const
	{
		return Link & LinkTagMask;
	}

	FORCEINLINE int32 GetTaggedLinkIndex(uint32 Link) const
	{
		const uint32 Index = Link & LinkIndexMask;
		return Index != LinkIndexMask ? (int32)Index : INDEX_NONE;
	}

	FORCEINLINE uint32 MakeTaggedLink(int32 NextIndex, uint32 Tag) const
	{
		return Tag | ((uint32)NextIndex & LinkIndexMask);
	}

	FORCEINLINE void SetTaggedLinkIndex(uint32& Link, int32 NextIndex) const
	{
		Link = (Link & ~LinkIndexMask) | ((uint32)NextIndex & LinkIndexMask);
	}

	/** Returns the tagged link that a bucket stores for its first object */
	FORCEINLINE uint32 MakeBucketLink(int32 FirstIndex, uint32 Tag) const
	{
		return LinkFlag | MakeTaggedLink(FirstIndex, Tag);
	}

	/** Copies the index and the tag of a tagged link, the destination keeps its bit 31 */
	FORCEINLINE void SetTaggedLink(uint32& Link, uint32 NewLink) const
	{
		Link = (Link & LinkFlag) | (NewLink & ~LinkFlag);
	}

	FORCEINLINE bool IsFirstInGroup(uint32 GroupNextLink) const
	{
		return !(GroupNextLink & NotFirstInGroupFlag);
	}

	/** Returns the index of the first object of the group with the specified key or INDEX_NONE if no object has this key */
	template <typename KeyTraits>
	int32 FindGroup(const FObjectGroupHash& GroupHash, typename KeyTraits::FKey Key) const;

	/** Same as FindGroup for a caller that has the hash of the key. The hash must have buckets */
	template <typename KeyTraits>
	int32 FindGroupWithHash(const FObjectGroupHash& GroupHash, typename KeyTraits::FKey Key, uint32 Hash) const;

	/** Adds an object to the end of the group with the specified key */
	template <typename KeyTraits>
	void AddToGroup(FObjectGroupHash& GroupHash, int32 ObjectIndex, typename KeyTraits::FKey Key);

	/** Removes an object from the group with the specified key, returns false if the object is not in this group */
	template <typename KeyTraits>
	bool RemoveFromGroup(FObjectGroupHash& GroupHash, int32 ObjectIndex, typename KeyTraits::FKey Key);

	/** Returns the tagged link to the first object in the outer hash bucket of the specified hash */
	FORCEINLINE uint32 GetOuterHashBucketLink(uint32 Hash) const
	{
		return OuterHashBuckets.Num() ? OuterHashBuckets.FindBucket(Hash) : MAX_uint32;
	}
	void AddToOuterHash(int32 ObjectIndex, uint32 Hash);
	bool RemoveFromOuterHash(int32 ObjectIndex, uint32 Hash);
	bool IsInOuterHash(int32 ObjectIndex, uint32 Hash) const;

	/** Returns the index of the first object that has the specified live object as its outer or INDEX_NONE if there are none */
	int32 FindInnerGroup(const UObjectBase* Outer)
	{
		const int32 OuterIndex = (int32)Outer->GetUniqueID();
		if (OuterIndex < 0)
		{
			return FindGroup<FInnerGroupTraits>(InnerGroups, Outer);
		}
		FUObjectHashLinks* OuterLinks = FindLinks(OuterIndex);
		if (!OuterLinks || (OuterLinks->OuterHashNext & NoInnersFlag))
		{
			// An outer gets its index before it is hashed, and until then its flag is still pending in OutersWithoutIndex, see OnObjectHashed
			if (OutersWithoutIndex.Num() == 0 || !OutersWithoutIndex.Contains(Outer))
			{
				return INDEX_NONE;
			}
			return FindGroup<FInnerGroupTraits>(InnerGroups, Outer);
		}
		const int32 GroupIndex = FindGroup<FInnerGroupTraits>(InnerGroups, Outer);
		if (GroupIndex == INDEX_NONE)
		{
			// AUTORTFM_OPEN functions reach this write. The links are never written in the closed because this class is AUTORTFM_DISABLE, and the flag stays correct if the transaction aborts
			OuterLinks->OuterHashNext |= NoInnersFlag;
		}
		return GroupIndex;
	}

	/** Records that the specified live object is the outer of other objects */
	FORCEINLINE void MarkAsOuter(const UObjectBase* Outer)
	{
		const int32 OuterIndex = (int32)Outer->GetUniqueID();
		if (OuterIndex >= 0)
		{
			// Most outers already have the flag clear, testing it first avoids a write to their links
			uint32& OuterHashNext = GetOrAllocateLinks(OuterIndex).OuterHashNext;
			if (OuterHashNext & NoInnersFlag)
			{
				OuterHashNext &= ~NoInnersFlag;
			}
		}
		else
		{
			// Compiled-in objects can be hashed before their outer has an index, the flag is cleared when the outer is hashed
			OutersWithoutIndex.Add(Outer);
		}
	}

	/** Clears the flag of an object that became the outer of other objects before it had an index */
	FORCEINLINE void OnObjectHashed(const UObjectBase* Object, FUObjectHashLinks& Links)
	{
		if (OutersWithoutIndex.Num() && OutersWithoutIndex.Remove(Object))
		{
			Links.OuterHashNext &= ~NoInnersFlag;
		}
	}

	/** Returns the number of bytes allocated for the array of pointers to the chunks of links */
	SIZE_T GetLinkChunkArrayAllocatedSize() const
	{
		return LinkChunks.GetAllocatedSize();
	}

	/** Returns the number of bytes allocated for the links of objects, counting only LinkBytesPerObject bytes of each link entry. The array of pointers to the chunks is not included, see GetLinkChunkArrayAllocatedSize */
	SIZE_T GetLinksAllocatedSize(SIZE_T LinkBytesPerObject) const
	{
		SIZE_T Size = 0;
		for (const FUObjectHashLinks* Chunk : LinkChunks)
		{
			if (Chunk)
			{
				Size += NumLinksPerChunk * LinkBytesPerObject;
			}
		}
		return Size;
	}

	FORCEINLINE void Lock()
	{
		CriticalSection.Lock();
	}

	FORCEINLINE void Unlock()
	{
		CriticalSection.Unlock();
	}

	static FUObjectHashTables& Get()
	{
		static FUObjectHashTables Singleton;
		return Singleton;
	}

private:
	void InitializeLinks();
	/**
	 * Splits the next bucket of a hash in two, which adds one bucket. The objects that move to the new bucket are selected by one bit of their hash.
	 * The bit is read from the tag of the link to each object. GetHash is only called with the index of an object when the tags do not store that bit.
	 */
	template <typename GetHashType>
	void SplitNextHashBucket(FObjectHashBuckets& Buckets, uint32 FUObjectHashLinks::* BucketLink, uint32 FirstTagHashBit, GetHashType&& GetHash);
};

void FUObjectHashTables::InitializeLinks()
{
	// The capacity of GUObjectArray is the configured maximum number of objects (gc.MaxObjectsInGame, gc.MaxObjectsInEditor or gc.MaxObjectsInProgram), not the number of slots allocated so far. It is set before the first object is hashed and never changes.
	// The index part of a tagged link must be able to store every object index plus INDEX_NONE
	const uint32 MaxNumObjects = (uint32)FMath::Max(GUObjectArray.GetObjectArrayCapacity(), 1);
	LinkIndexBits = FMath::Clamp<uint32>(FMath::CeilLogTwo(MaxNumObjects + 1), 1, 31);
	LinkIndexMask = (1u << LinkIndexBits) - 1;
	LinkTagMask = (LinkFlag - 1) & ~LinkIndexMask;

	static_assert(MinNumHashBuckets % FObjectHashBuckets::NumBucketsPerChunk == 0, "The initial number of buckets must be a multiple of the bucket chunk size");
	auto GetInitialNumBuckets = [](uint32 DesiredNumBuckets, int32 MaxNumBuckets)
	{
		return FMath::Clamp((int32)FMath::RoundUpToPowerOfTwo(DesiredNumBuckets), MinNumHashBuckets, MaxNumBuckets);
	};
	NameGroups.Buckets.Init( GetInitialNumBuckets(MaxNumObjects / NumObjectSlotsPerInitialNameBucket,		MaxInitialNumNameBuckets));
	OuterHashBuckets.Init(	 GetInitialNumBuckets(MaxNumObjects / NumObjectSlotsPerInitialOuterHashBucket,	MaxInitialNumOuterHashBuckets));
	InnerGroups.Buckets.Init(GetInitialNumBuckets(MaxNumObjects / NumObjectSlotsPerInitialInnerBucket,		MaxInitialNumInnerBuckets));

	// The hash bits below these select the bucket for the initial number of buckets, which never shrinks
	NameGroups.FirstTagHashBit = FMath::FloorLog2((uint32)NameGroups.Buckets.Num());
	OuterHashFirstTagHashBit = FMath::FloorLog2((uint32)OuterHashBuckets.Num());
	InnerGroups.FirstTagHashBit = FMath::FloorLog2((uint32)InnerGroups.Buckets.Num());
}

template <typename GetHashType>
void FUObjectHashTables::SplitNextHashBucket(FObjectHashBuckets& Buckets, uint32 FUObjectHashLinks::* BucketLink, uint32 FirstTagHashBit, GetHashType&& GetHash)
{
	const uint32 SplitHashBit = Buckets.GetSplitHashBit();
	const bool bIsSplitBitInTag = SplitHashBit >= FirstTagHashBit && LinkIndexBits + (SplitHashBit - FirstTagHashBit) < 31;
	const uint32 SplitLinkBit = bIsSplitBitInTag ? 1u << (LinkIndexBits + (SplitHashBit - FirstTagHashBit)) : 0;

	// Both buckets keep the order of the objects
	uint32 Heads[2] = { MAX_uint32, MAX_uint32 };
	uint32* LastLinks[2] = { nullptr, nullptr };
	uint32 LinkToObject = Buckets.GetNextBucketToSplit();
	for (int32 Index = GetTaggedLinkIndex(LinkToObject); Index != INDEX_NONE; Index = GetTaggedLinkIndex(LinkToObject))
	{
		uint32& Link = GetLinks(Index).*BucketLink;
		const uint32 LinkToNextObject = Link;
		const bool bMoves = bIsSplitBitInTag ? (LinkToObject & SplitLinkBit) != 0 : ((GetHash(Index) >> SplitHashBit) & 1) != 0;
		const int32 Side = bMoves ? 1 : 0;
		if (LastLinks[Side])
		{
			SetTaggedLink(*LastLinks[Side], LinkToObject);
		}
		else
		{
			Heads[Side] = LinkToObject | LinkFlag;
		}
		LastLinks[Side] = &Link;
		LinkToObject = LinkToNextObject;
	}
	for (int32 Side = 0; Side < 2; ++Side)
	{
		if (LastLinks[Side])
		{
			SetTaggedLink(*LastLinks[Side], MAX_uint32);
		}
	}
	Buckets.SplitNextBucket(Heads[0], Heads[1]);
}

FUObjectHashLinks& FUObjectHashTables::GetOrAllocateLinks(int32 ObjectIndex)
{
	check(ObjectIndex >= 0);
	if (LinkChunks.Num() == 0)
	{
		InitializeLinks();
	}
	checkf((uint32)ObjectIndex < LinkIndexMask, TEXT("Object index %d does not fit in %u bits of a hash link"), ObjectIndex, LinkIndexBits);

	const int32 ChunkIndex = ObjectIndex / NumLinksPerChunk;
	if (ChunkIndex >= LinkChunks.Num())
	{
		LinkChunks.AddZeroed(ChunkIndex + 1 - LinkChunks.Num());
	}
	FUObjectHashLinks*& Chunk = LinkChunks[ChunkIndex];
	if (!Chunk)
	{
		Chunk = static_cast<FUObjectHashLinks*>(FMemory::Malloc(NumLinksPerChunk * sizeof(FUObjectHashLinks)));
		// All bits set makes every link INDEX_NONE, including the index part of tagged links, and sets NoInnersFlag and NotFirstInGroupFlag
		FMemory::Memset(Chunk, 0xff, NumLinksPerChunk * sizeof(FUObjectHashLinks));
	}
	return Chunk[ObjectIndex % NumLinksPerChunk];
}

template <typename KeyTraits>
int32 FUObjectHashTables::FindGroup(const FObjectGroupHash& GroupHash, typename KeyTraits::FKey Key) const
{
	if (GroupHash.Buckets.Num() == 0)
	{
		return INDEX_NONE;
	}
	return FindGroupWithHash<KeyTraits>(GroupHash, Key, KeyTraits::GetKeyHash(Key));
}

template <typename KeyTraits>
int32 FUObjectHashTables::FindGroupWithHash(const FObjectGroupHash& GroupHash, typename KeyTraits::FKey Key, uint32 Hash) const
{
	const uint32 Tag = GetHashTag(Hash, GroupHash.FirstTagHashBit);
	uint32 LinkToGroup = GroupHash.Buckets.FindBucket(Hash);
	for (;;)
	{
		const int32 GroupIndex = GetTaggedLinkIndex(LinkToGroup);
		if (GroupIndex == INDEX_NONE || (GetTaggedLinkTag(LinkToGroup) == Tag && KeyTraits::GetObjectKey(GetHashedObject(GroupIndex)) == Key))
		{
			return GroupIndex;
		}
		LinkToGroup = GetLinks(GroupIndex).*KeyTraits::GroupNext;
	}
}

template <typename KeyTraits>
void FUObjectHashTables::AddToGroup(FObjectGroupHash& GroupHash, int32 ObjectIndex, typename KeyTraits::FKey Key)
{
	FUObjectHashLinks& Links = GetLinks(ObjectIndex);
	checkSlow(Links.*KeyTraits::Next == INDEX_NONE); // if it already exists, something is wrong with the external code
	const uint32 Hash = KeyTraits::GetKeyHash(Key);
	const int32 GroupIndex = FindGroupWithHash<KeyTraits>(GroupHash, Key, Hash);
	if (GroupIndex != INDEX_NONE)
	{
		// Adding to the end of the group keeps the objects of a group in the order in which they were hashed
		FUObjectHashLinks& GroupLinks = GetLinks(GroupIndex);
		const int32 LastIndex = GroupLinks.*KeyTraits::Prev;
		Links.*KeyTraits::Next = GroupIndex;
		Links.*KeyTraits::Prev = LastIndex;
		GetLinks(LastIndex).*KeyTraits::Next = ObjectIndex;
		GroupLinks.*KeyTraits::Prev = ObjectIndex;
	}
	else
	{
		if (GroupHash.NumGroups >= GroupHash.Buckets.Num() * MaxEntriesPerHashBucket)
		{
			SplitNextHashBucket(GroupHash.Buckets, KeyTraits::GroupNext, GroupHash.FirstTagHashBit, [](int32 GroupIndex)
			{
				return KeyTraits::GetKeyHash(KeyTraits::GetObjectKey(GetHashedObject(GroupIndex)));
			});
		}
		uint32& BucketHead = GroupHash.Buckets.FindBucket(Hash);
		Links.*KeyTraits::GroupNext = BucketHead & ~NotFirstInGroupFlag;
		Links.*KeyTraits::Next = ObjectIndex;
		Links.*KeyTraits::Prev = ObjectIndex;
		BucketHead = MakeBucketLink(ObjectIndex, GetHashTag(Hash, GroupHash.FirstTagHashBit));
		++GroupHash.NumGroups;
	}
}

template <typename KeyTraits>
bool FUObjectHashTables::RemoveFromGroup(FObjectGroupHash& GroupHash, int32 ObjectIndex, typename KeyTraits::FKey Key)
{
	FUObjectHashLinks* Links = FindLinks(ObjectIndex);
	if (!Links || Links->*KeyTraits::Next == INDEX_NONE)
	{
		return false;
	}

	const int32 NextIndex = Links->*KeyTraits::Next;
	const int32 PrevIndex = Links->*KeyTraits::Prev;
	FUObjectHashLinks& NextLinks = GetLinks(NextIndex);
	FUObjectHashLinks& PrevLinks = GetLinks(PrevIndex);
	if (NextLinks.*KeyTraits::Prev != ObjectIndex || PrevLinks.*KeyTraits::Next != ObjectIndex)
	{
		return false;
	}

	if (IsFirstInGroup(Links->*KeyTraits::GroupNext))
	{
		// The bucket or the link of the previous group, which links to the group of the object. It is found by the index of the object, so no object is read
		uint32* LinkToGroup = &GroupHash.Buckets.FindBucket(KeyTraits::GetKeyHash(Key));
		for (int32 GroupIndex = GetTaggedLinkIndex(*LinkToGroup); GroupIndex != ObjectIndex; GroupIndex = GetTaggedLinkIndex(*LinkToGroup))
		{
			if (GroupIndex == INDEX_NONE)
			{
				return false;
			}
			LinkToGroup = &(GetLinks(GroupIndex).*KeyTraits::GroupNext);
		}
		if (NextIndex == ObjectIndex)
		{
			// The group is empty now, the link of the object has the index and the tag of the next group
			SetTaggedLink(*LinkToGroup, Links->*KeyTraits::GroupNext);
			--GroupHash.NumGroups;
		}
		else
		{
			// The next object of the group becomes the first object of the group, it has the same key so the tag stays
			NextLinks.*KeyTraits::GroupNext = Links->*KeyTraits::GroupNext;
			SetTaggedLinkIndex(*LinkToGroup, NextIndex);
		}
	}
	else if (NextIndex == ObjectIndex)
	{
		return false;
	}

	NextLinks.*KeyTraits::Prev = PrevIndex;
	PrevLinks.*KeyTraits::Next = NextIndex;
	Links->*KeyTraits::GroupNext = MAX_uint32;
	Links->*KeyTraits::Next = INDEX_NONE;
	Links->*KeyTraits::Prev = INDEX_NONE;
	return true;
}

void FUObjectHashTables::AddToOuterHash(int32 ObjectIndex, uint32 Hash)
{
	if (NumOuterHashEntries >= OuterHashBuckets.Num() * MaxEntriesPerHashBucket)
	{
		SplitNextHashBucket(OuterHashBuckets, &FUObjectHashLinks::OuterHashNext, OuterHashFirstTagHashBit, [](int32 Index)
		{
			const UObjectBase* Object = GetHashedObject(Index);
			return GetObjectOuterHash(Object->GetFName(), (PTRINT)UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object));
		});
	}
	uint32& BucketHead = OuterHashBuckets.FindBucket(Hash);
	SetTaggedLink(GetLinks(ObjectIndex).OuterHashNext, BucketHead);
	BucketHead = MakeBucketLink(ObjectIndex, GetHashTag(Hash, OuterHashFirstTagHashBit));
	++NumOuterHashEntries;
}

bool FUObjectHashTables::RemoveFromOuterHash(int32 ObjectIndex, uint32 Hash)
{
	if (OuterHashBuckets.Num() == 0)
	{
		return false;
	}

	// The bucket or the link of the previous object, which links to the current object
	uint32* LinkToObject = &OuterHashBuckets.FindBucket(Hash);
	for (int32 Index = GetTaggedLinkIndex(*LinkToObject); Index != INDEX_NONE; Index = GetTaggedLinkIndex(*LinkToObject))
	{
		FUObjectHashLinks& Links = GetLinks(Index);
		if (Index == ObjectIndex)
		{
			SetTaggedLink(*LinkToObject, Links.OuterHashNext);
			Links.OuterHashNext |= ~NoInnersFlag;
			--NumOuterHashEntries;
			return true;
		}
		LinkToObject = &Links.OuterHashNext;
	}
	return false;
}

bool FUObjectHashTables::IsInOuterHash(int32 ObjectIndex, uint32 Hash) const
{
	for (int32 Index = GetTaggedLinkIndex(GetOuterHashBucketLink(Hash)); Index != INDEX_NONE; Index = GetTaggedLinkIndex(GetLinks(Index).OuterHashNext))
	{
		if (Index == ObjectIndex)
		{
			return true;
		}
	}
	return false;
}

/**
 * Iterates over the objects of a group in the order in which they were hashed, for example the objects with the same name or the inners of an outer.
 * The group must not be modified during the iteration.
 */
template <typename KeyTraits>
class AUTORTFM_DISABLE TObjectGroupIterator
{
public:
	/** @param InFirstIndex The index of the first object of the group, or INDEX_NONE for an empty iteration */
	FORCEINLINE TObjectGroupIterator(const FUObjectHashTables& InTables, int32 InFirstIndex)
		: Tables(InTables)
		, CurrentIndex(InFirstIndex)
	{
	}

	FORCEINLINE explicit operator bool() const
	{
		return CurrentIndex != INDEX_NONE;
	}

	FORCEINLINE TObjectGroupIterator& operator++()
	{
		const int32 NextIndex = Tables.GetLinks(CurrentIndex).*KeyTraits::Next;
		CurrentIndex = INDEX_NONE;
		if (NextIndex != INDEX_NONE)
		{
			// The list is circular and ends at the first object of the group. The flag of the object is tested and not its index, so the iteration also ends if the first object was removed during it
			const FUObjectHashLinks& NextLinks = Tables.GetLinks(NextIndex);
			if (!Tables.IsFirstInGroup(NextLinks.*KeyTraits::GroupNext))
			{
				CurrentIndex = NextIndex;
			}
		}
		return *this;
	}

	FORCEINLINE int32 GetIndex() const
	{
		return CurrentIndex;
	}

	FORCEINLINE FUObjectItem* GetObjectItem() const
	{
		return GetHashedObjectItem(CurrentIndex);
	}

	FORCEINLINE UObject* GetObject() const
	{
		return static_cast<UObject*>(GetObjectItem()->GetObject());
	}

private:
	const FUObjectHashTables& Tables;
	int32 CurrentIndex;
};

/** Iterates over the objects with the same name */
class AUTORTFM_DISABLE FNameGroupIterator : public TObjectGroupIterator<FNameGroupTraits>
{
public:
	FORCEINLINE FNameGroupIterator(const FUObjectHashTables& InTables, FName Name)
		: TObjectGroupIterator(InTables, InTables.FindGroup<FNameGroupTraits>(InTables.NameGroups, Name))
	{
	}

	/** @param GroupIndex The index of the first object with the name, as returned by FindGroup */
	FORCEINLINE FNameGroupIterator(const FUObjectHashTables& InTables, int32 GroupIndex)
		: TObjectGroupIterator(InTables, GroupIndex)
	{
	}
};

/** Iterates over the objects with the same outer */
class AUTORTFM_DISABLE FInnerListIterator : public TObjectGroupIterator<FInnerGroupTraits>
{
public:
	FORCEINLINE FInnerListIterator(FUObjectHashTables& InTables, const UObjectBase* Outer)
		: TObjectGroupIterator(InTables, InTables.FindInnerGroup(Outer))
	{
	}

	/** @param GroupIndex The index of the first inner of an outer, as returned by FindInnerGroup */
	FORCEINLINE FInnerListIterator(const FUObjectHashTables& InTables, int32 GroupIndex)
		: TObjectGroupIterator(InTables, GroupIndex)
	{
	}
};

/**
 * Iterates over the objects in the outer hash bucket of a hash. Objects whose tag shows that they have a different hash are skipped.
 * The bucket must not be modified during the iteration.
 */
class AUTORTFM_DISABLE FOuterHashIterator
{
public:
	FORCEINLINE FOuterHashIterator(const FUObjectHashTables& InTables, uint32 Hash)
		: Tables(InTables)
		, Tag(InTables.GetHashTag(Hash, InTables.OuterHashFirstTagHashBit))
	{
		SkipOtherTags(InTables.GetOuterHashBucketLink(Hash));
	}

	FORCEINLINE explicit operator bool() const
	{
		return CurrentIndex != INDEX_NONE;
	}

	FORCEINLINE FOuterHashIterator& operator++()
	{
		SkipOtherTags(Tables.GetLinks(CurrentIndex).OuterHashNext);
		return *this;
	}

	FORCEINLINE FUObjectItem* GetObjectItem() const
	{
		return GetHashedObjectItem(CurrentIndex);
	}

	FORCEINLINE UObject* GetObject() const
	{
		return static_cast<UObject*>(GetObjectItem()->GetObject());
	}

private:
	/** Follows the links from the specified link to an object until the first object that has the tag of the hash. The links of that object are not read */
	FORCEINLINE void SkipOtherTags(uint32 LinkToObject)
	{
		for (;;)
		{
			CurrentIndex = Tables.GetTaggedLinkIndex(LinkToObject);
			if (CurrentIndex == INDEX_NONE || Tables.GetTaggedLinkTag(LinkToObject) == Tag)
			{
				break;
			}
			LinkToObject = Tables.GetLinks(CurrentIndex).OuterHashNext;
		}
	}

	const FUObjectHashTables& Tables;
	uint32 Tag;
	int32 CurrentIndex;
};

class AUTORTFM_DISABLE FHashTableLock
{
#if THREADSAFE_UOBJECTS
	FUObjectHashTables* Tables;
#endif
public:
	FORCEINLINE FHashTableLock(FUObjectHashTables& InTables)
	{
#if THREADSAFE_UOBJECTS
		if (!(IsGarbageCollectingAndLockingUObjectHashTables() && IsInGameThread()))
		{
			Tables = &InTables;
			InTables.Lock();
		}
		else
		{
			Tables = nullptr;
		}
#else
		check(IsInGameThread());
#endif
	}
	FORCEINLINE ~FHashTableLock()
	{
#if THREADSAFE_UOBJECTS
		if (Tables)
		{
			Tables->Unlock();
		}
#endif
	}
};

AUTORTFM_DISABLE static UObject* StaticFindObjectFastExplicitThreadSafe(FUObjectHashTables& ThreadHash, const UClass* ObjectClass, FName ObjectName, const FString& ObjectPathName, EFindObjectFlags Flags, EObjectFlags ExcludeFlags/*=0*/)
{
	const EInternalObjectFlags ExclusiveInternalFlags = GetMandatoryInternalExclusionFlags();

	{
		// Find an object with the specified name and (optional) class, in any package; if bAnyPackage is false, only matches top-level packages
		FHashTableLock HashLock(ThreadHash);

		bool bExactClass = !!(Flags & EFindObjectFlags::ExactClass);
		for (FNameGroupIterator It(ThreadHash, ObjectName); It; ++It)
		{
			UObject* Object = It.GetObject();
			if
				(/* Don't return objects that have any of the exclusive flags set */
				!Object->HasAnyFlags(ExcludeFlags)

				&& !Object->HasAnyInternalFlags(ExclusiveInternalFlags)

				/** If a class was specified, check that the object is of the correct class */
				&& (ObjectClass == nullptr || (bExactClass ? Object->GetClass() == ObjectClass : Object->IsA(ObjectClass)))
				)

			{
				FString ObjectPath = Object->GetPathName();
				/** Finally check the explicit path */
				if (ObjectPath == ObjectPathName)
				{
					checkf(!Object->IsUnreachable(), TEXT("%s"), *Object->GetFullName());
					return Object;
				}
			}
		}
	}

	return nullptr;
}

/**
 * Variation of StaticFindObjectFast that uses explicit path.
 *
 * @param	ObjectClass		The to be found object's class
 * @param	ObjectName		The to be found object's class
 * @param	ObjectPathName	Full path name for the object to search for
 * @param	ExactClass		Whether to require an exact match with the passed in class
 * @param	ExclusiveFlags	Ignores objects that contain any of the specified exclusive flags
 * @return	Returns a pointer to the found object or nullptr if none could be found
 */
UObject* StaticFindObjectFastExplicit( const UClass* ObjectClass, FName ObjectName, const FString& ObjectPathName, EFindObjectFlags Flags, EObjectFlags ExcludeFlags/*=0*/ )
{
	checkSlow(FPackageName::IsShortPackageName(ObjectName)); //@Package name transition, we aren't checking the name here because we know this is only used for texture

	// Find an object with the specified name and (optional) class, in any package; if bAnyPackage is false, only matches top-level packages
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	UObject* Result = StaticFindObjectFastExplicitThreadSafe( ThreadHash, ObjectClass, ObjectName, ObjectPathName, Flags, ExcludeFlags );

	return Result;
}

static bool NameEndsWith(FName Name, FName Suffix)
{
	if (Name == Suffix)
	{
		return true;
	}

	if (Name.GetNumber() != Suffix.GetNumber())
	{
		return false;
	}
		
	TCHAR PlainName[NAME_SIZE];
	TCHAR PlainSuffix[NAME_SIZE];
	uint32 NameLen = Name.GetPlainNameString(PlainName);
	uint32 SuffixLen = Suffix.GetPlainNameString(PlainSuffix);

	return NameLen >= SuffixLen && FCString::Strnicmp(PlainName + NameLen - SuffixLen, PlainSuffix, SuffixLen) == 0;
}

// Splits an object path into FNames representing an outer chain.
//
// Input path examples: "Object", "Package.Object", "Object:Subobject", "Object:Subobject.Nested", "Package.Object:Subobject", "Package.Object:Subobject.NestedSubobject"
struct FObjectSearchPath
{
	FName Inner;
	TArray<FName, TInlineAllocator<8>> Outers;

	explicit FObjectSearchPath(FName InPath)
	{
		TCHAR Buffer[NAME_SIZE];
		InPath.GetPlainNameString(Buffer);

		constexpr FAsciiSet DotColon(".:");
		const TCHAR* Begin = Buffer;
		const TCHAR* End = FAsciiSet::FindFirstOrEnd(Begin, DotColon);
		while (*End != '\0')
		{
			Outers.Add(FName(UE_PTRDIFF_TO_INT32(End - Begin), Begin));

			Begin = End + 1;
			End = FAsciiSet::FindFirstOrEnd(Begin, DotColon);
		}

		Inner = Outers.Num() == 0 ? InPath : FName(FStringView(Begin, UE_PTRDIFF_TO_INT32(End - Begin)), InPath.GetNumber());
	}

	bool MatchOuterNames(UObject* Outer) const
	{
		if (Outers.Num() == 0)
		{
			return true;
		}

		for (int32 Idx = Outers.Num() - 1; Idx > 0; --Idx)
		{
			if (!Outer || Outer->GetFName() != Outers[Idx])
			{
				return false;
			}

			Outer = Outer->GetOuter();
		}

		return Outer && NameEndsWith(Outer->GetFName(), Outers[0]);
	}
};

AUTORTFM_DISABLE static UObject* StaticFindObjectInPackageInternal(FUObjectHashTables& ThreadHash, const UClass* ObjectClass, const UPackage* ObjectPackage, FName ObjectName, EFindObjectFlags Flags, EObjectFlags ExcludeFlags, EInternalObjectFlags ExclusiveInternalFlags)
{
	ExclusiveInternalFlags |= GetMandatoryInternalExclusionFlags();
	UObject* Result = nullptr;
	if (FHashBucket* Inners = ThreadHash.PackageToObjectListMap.Find(ObjectPackage))
	{
		bool bExactClass = !!(Flags & EFindObjectFlags::ExactClass);
		for (FHashBucketIterator It(*Inners); It; ++It)
		{
			UObject* Object = static_cast<UObject*>(*It);
			if
				/* check that the name matches the name we're searching for */
				((Object->GetFName() == ObjectName)

					/* Don't return objects that have any of the exclusive flags set */
					&& !Object->HasAnyFlags(ExcludeFlags)

					/** Do not return ourselves (Packages currently have themselves as their package. )*/
					&& Object != ObjectPackage

					/** If a class was specified, check that the object is of the correct class */
					&& (ObjectClass == nullptr || (bExactClass ? Object->GetClass() == ObjectClass : Object->IsA(ObjectClass)))

					/** Include (or not) pending kill objects */
					&& !Object->HasAnyInternalFlags(ExclusiveInternalFlags))
			{
				checkf(!Object->IsUnreachable(), TEXT("%s"), *Object->GetFullName());
				Result = Object;
				break;
			}
		}
	}
	return Result;
}

AUTORTFM_DISABLE static UObject* StaticFindObjectFastInternalThreadSafe(FUObjectHashTables& ThreadHash, const UClass* ObjectClass, const UObject* ObjectOuter, FName ObjectName, EFindObjectFlags Flags, EObjectFlags ExcludeFlags, EInternalObjectFlags ExclusiveInternalFlags)
{
	ExclusiveInternalFlags |= GetMandatoryInternalExclusionFlags();

	// If they specified an outer use that during the hashing
	UObject* Result = nullptr;
	if (ObjectOuter != nullptr)
	{
		const uint32 Hash = GetObjectOuterHash(ObjectName, (PTRINT)ObjectOuter);
		FHashTableLock HashLock(ThreadHash);
		bool bExactClass = !!(Flags & EFindObjectFlags::ExactClass);
		for (FOuterHashIterator It(ThreadHash, Hash); It; ++It)
		{
			FUObjectItem* ObjectEntry = It.GetObjectItem();
			UObject* Object = static_cast<UObject*>(ObjectEntry->GetObject());
			if
				/* check that the name matches the name we're searching for */
				((Object->GetFName() == ObjectName)

				/* Don't return objects that have any of the exclusive flags set */
				&& !Object->HasAnyFlags(ExcludeFlags)

				/* check that the object has the correct Outer */
				&& Object->GetOuter() == ObjectOuter

				/** If a class was specified, check that the object is of the correct class */
				&& (ObjectClass == nullptr || (bExactClass ? Object->GetClass() == ObjectClass : Object->IsA(ObjectClass)))
				
				/** Include (or not) pending kill objects */
				&& !ObjectEntry->HasAnyFlags(ExclusiveInternalFlags))
			{
				checkf(!ObjectEntry->IsUnreachable(), TEXT("%s"), *Object->GetFullName());
				if (Result)
				{
					UE_LOGF(LogUObjectHash, Warning, "Ambiguous search, could be %ls or %ls", *GetFullNameSafe(Result), *GetFullNameSafe(Object));
				}
				else
				{
					Result = Object;
				}
#if (UE_BUILD_SHIPPING || UE_BUILD_TEST)
				break;
#endif
			}
		}

#if WITH_EDITOR
		// if the search fail and the ObjectOuter is a UPackage, lookup potential external package
		if (Result == nullptr)
		{
			if (const UPackage* ObjectPackage = Cast<UPackage>(ObjectOuter))
			{
				Result = StaticFindObjectInPackageInternal(ThreadHash, ObjectClass, ObjectPackage, ObjectName, Flags, ExcludeFlags, ExclusiveInternalFlags);
			}
		}
#endif
	}
	else
	{
		FObjectSearchPath SearchPath(ObjectName);

		{
			FHashTableLock HashLock(ThreadHash);

			bool bExactClass = !!(Flags & EFindObjectFlags::ExactClass);
			for (FNameGroupIterator It(ThreadHash, SearchPath.Inner); It; ++It)
			{
				UObject* Object = It.GetObject();

				if
					(/* Don't return objects that have any of the exclusive flags set */
					!Object->HasAnyFlags(ExcludeFlags)

					/*If there is no package (no InObjectPackage specified, and InName's package is "")
					and the caller specified any_package, then accept it, regardless of its package.
					Or, if the object is a top-level package then accept it immediately.*/
					&& (!Object->GetOuter())

					/** If a class was specified, check that the object is of the correct class */
					&& (ObjectClass == nullptr || (bExactClass ? Object->GetClass() == ObjectClass : Object->IsA(ObjectClass)))

					/** Include (or not) pending kill objects */
					&& !Object->HasAnyInternalFlags(ExclusiveInternalFlags)

					/** Ensure that the partial path provided matches the object found */
					&& SearchPath.MatchOuterNames(Object->GetOuter()))
				{
					checkf(!Object->IsUnreachable(), TEXT("%s"), *Object->GetFullName());
					if (Result)
					{
						UE_LOGF(LogUObjectHash, Warning, "Ambiguous path search, could be %ls or %ls", *GetFullNameSafe(Result), *GetFullNameSafe(Object));
					}
					else
					{
						Result = Object;
					}
#if (UE_BUILD_SHIPPING || UE_BUILD_TEST)
					break;
#endif
				}
			}
		}
	}
	// Not found.
	if (Result && UE::GC::GIsIncrementalReachabilityPending)
	{
		UE::GC::MarkAsReachable(Result);
	}
	return Result;
}

UObject* StaticFindObjectFastInternal(const UClass* ObjectClass, const UObject* ObjectPackage, FName ObjectName, EFindObjectFlags Flags, EObjectFlags ExcludeFlags, EInternalObjectFlags ExclusiveInternalFlags)
{
	UObject* Result = nullptr;

	// Transactionally, a static find operation has to occur in the open as it touches shared state.
	UE_AUTORTFM_OPEN
	{
		INC_DWORD_STAT(STAT_FindObjectFast);

		// If they specified an outer use that during the hashing
		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
		Result = StaticFindObjectFastInternalThreadSafe(ThreadHash, ObjectClass, ObjectPackage, ObjectName, Flags, ExcludeFlags, ExclusiveInternalFlags);
	};

	return Result;
}

// Search for finding unused object names, ignores object flags
AUTORTFM_OPEN bool DoesObjectPossiblyExist(const UObject* InOuter, FName ObjectName)
{
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	check(InOuter != nullptr);
	const uint32 Hash = GetObjectOuterHash(ObjectName, (PTRINT)InOuter);
	FHashTableLock HashLock(ThreadHash);
	for (FOuterHashIterator It(ThreadHash, Hash); It; ++It)
	{
		UObjectBase* Object = It.GetObject();
		if (Object->GetFName() == ObjectName && UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object) == InOuter)
		{
			return true;
		}
	}
	return false;
}

AUTORTFM_OPEN bool DoesPackagePossiblyHaveObjects(const UPackage* Package)
{
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	check(Package != nullptr);
	FHashTableLock HashLock(ThreadHash);
	TBucketMapLock PackageToObjectListMapLock(ThreadHash.PackageToObjectListMap);
	TBucketMapLock InnerGroupsLock(ThreadHash.InnerGroupsLock);
	// An inner group and a bucket of the package map exist only while they hold at least one object
	return ThreadHash.FindInnerGroup(Package) != INDEX_NONE || ThreadHash.PackageToObjectListMap.Find(Package);
}

bool StaticFindAllObjectsFastInternal(TArray<UObject*>& OutFoundObjects, const UClass* ObjectClass, FName ObjectName, EFindObjectFlags Flags, EObjectFlags ExcludeFlags, EInternalObjectFlags ExclusiveInternalFlags)
{
	if (AutoRTFM::IsClosed())
	{
		bool bFoundObjects = false;
		OutFoundObjects.Append(AutoRTFM::Open([&]
		{
			TArray<UObject*> OpenFoundObjects;
			bFoundObjects = StaticFindAllObjectsFastInternal(OpenFoundObjects, ObjectClass, ObjectName, Flags, ExcludeFlags, ExclusiveInternalFlags);
			return OpenFoundObjects;
		}));
		return bFoundObjects;
	}

		INC_DWORD_STAT(STAT_FindObjectFast);

	ExclusiveInternalFlags |= GetMandatoryInternalExclusionFlags();

	FObjectSearchPath SearchPath(ObjectName);
	uint32 NumFoundObjects = 0; // Keeping track of the number of objects foundn. We allow OutFoundObjects to not be empty

	{
		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
		FHashTableLock HashLock(ThreadHash);

		bool bExactClass = !!(Flags & EFindObjectFlags::ExactClass);
		for (FNameGroupIterator It(ThreadHash, SearchPath.Inner); It; ++It)
		{
			UObject* Object = It.GetObject();

			if
				(/* Don't return objects that have any of the exclusive flags set */
					!Object->HasAnyFlags(ExcludeFlags)

					/** If a class was specified, check that the object is of the correct class */
					&& (ObjectClass == nullptr || (bExactClass ? Object->GetClass() == ObjectClass : Object->IsA(ObjectClass)))

					/** Include (or not) pending kill objects */
					&& !Object->HasAnyInternalFlags(ExclusiveInternalFlags)

					/** Ensure that the partial path provided matches the object found */
					&& SearchPath.MatchOuterNames(Object->GetOuter()))
			{
				checkf(!Object->IsUnreachable(), TEXT("%s"), *Object->GetFullName());
				OutFoundObjects.Add(Object);
				NumFoundObjects++;
			}
		}
	}
	return !!NumFoundObjects;
}

UObject* StaticFindFirstObjectFastInternal(const UClass* ObjectClass, FName ObjectName, EFindObjectFlags Flags, EObjectFlags ExcludeFlags, EInternalObjectFlags ExclusiveInternalFlags)
{
	INC_DWORD_STAT(STAT_FindObjectFast);

	ExclusiveInternalFlags |= GetMandatoryInternalExclusionFlags();

	UObject* Result = nullptr;
	FObjectSearchPath SearchPath(ObjectName);
	uint32 NumFoundObjects = 0; // Keeping track of the number of objects found. We allow OutFoundObjects to not be empty

	{
		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
		FHashTableLock HashLock(ThreadHash);

		bool bExactClass = !!(Flags & EFindObjectFlags::ExactClass);
		for (FNameGroupIterator It(ThreadHash, SearchPath.Inner); It; ++It)
		{
			UObject* Object = It.GetObject();

			if
				(/* Don't return objects that have any of the exclusive flags set */
					!Object->HasAnyFlags(ExcludeFlags)

					/** If a class was specified, check that the object is of the correct class */
					&& (ObjectClass == nullptr || (bExactClass ? Object->GetClass() == ObjectClass : Object->IsA(ObjectClass)))

					/** Include (or not) pending kill objects */
					&& !Object->HasAnyInternalFlags(ExclusiveInternalFlags)

					/** Ensure that the partial path provided matches the object found */
					&& SearchPath.MatchOuterNames(Object->GetOuter()))
			{
				checkf(!Object->IsUnreachable(), TEXT("%s"), *Object->GetFullName());
				Result = Object;
				break;
			}
		}
	}
	return Result;
}

AUTORTFM_DISABLE UObject* StaticFindObjectFastInternalThreadSafe(FUObjectHashTables& ThreadHash, FRemoteObjectId RemoteId, EObjectFlags InExclusiveFlags, EInternalObjectFlags InExlusiveInternalFlags)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	const EInternalObjectFlags ExclusiveInternalFlags = GetMandatoryInternalExclusionFlags() | InExlusiveInternalFlags;
	RemoteId = UE::RemoteObject::Private::FRemoteIdLocalizationHelper::GetLocalized(RemoteId);
	uint32 Hash = GetTypeHash(RemoteId);

	FHashTableLock HashLock(ThreadHash);
	FHashBucket* Bucket = ThreadHash.HashId.Find(Hash);
	if (Bucket)
	{
		for (FHashBucketIterator It(*Bucket); It; ++It)
		{
			UObject* Object = (UObject*)*It;
			if ((FRemoteObjectId(Object) == RemoteId)
				/* Don't return objects that have any of the exclusive flags set */
				&& !Object->HasAnyFlags(InExclusiveFlags)
				&& !Object->HasAnyInternalFlags(ExclusiveInternalFlags)
				)
			{
				checkf(!Object->IsUnreachable(), TEXT("%s"), *Object->GetFullName());
				if (UE::GC::GIsIncrementalReachabilityPending)
				{
					UE::GC::MarkAsReachable(Object);
				}
				return Object;
			}
		}
	}
#else
	UE_LOGF(LogUObjectHash, Fatal, "StaticFindObjectFastInternal override that takes FRemoteObjectId can only be used with remote object handles enabled");
#endif // UE_WITH_REMOTE_OBJECT_HANDLE

	return nullptr;
}

UObject* StaticFindObjectFastInternal(FRemoteObjectId RemoteId, EObjectFlags InExclusiveFlags, EInternalObjectFlags InExlusiveInternalFlags)
{
	UObject* Result = nullptr;

	// Transactionally, a static find operation has to occur in the open as it touches shared state.
	UE_AUTORTFM_OPEN
	{
		INC_DWORD_STAT(STAT_FindObjectFast);

		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
		Result = StaticFindObjectFastInternalThreadSafe(ThreadHash, RemoteId, InExclusiveFlags, InExlusiveInternalFlags);
	};

	return Result;
}


// Assumes that ThreadHash's critical is already locked
AUTORTFM_DISABLE FORCEINLINE static void AddToOuterMap(FUObjectHashTables& ThreadHash, UObjectBase* Object)
{
	ThreadHash.InnerGroupsLock.CheckWritable(TEXT("inner list (Add)"));
	UObject* Outer = Object->GetOuter();
	ThreadHash.AddToGroup<FInnerGroupTraits>(ThreadHash.InnerGroups, (int32)Object->GetUniqueID(), Outer);
	ThreadHash.MarkAsOuter(Outer);
}

// Assumes that ThreadHash's critical is already locked
FORCEINLINE void AddToClassMap(FUObjectHashTables& ThreadHash, UObjectBase* Object)
{
	// Only HashObject and UnhashObject call this function, and they are AUTORTFM_DISABLE. The friend declaration in UObjectBase.h carries no annotation, so the guard is what lets this function use the AUTORTFM_DISABLE hash tables
	AutoRTFM::UnreachableIfClosed();

	{
		check(Object->GetClass());
		const int32 ObjectIndex = (int32)Object->GetUniqueID();
		const int32 Position = ThreadHash.ClassToObjectListMap.FindOrAdd(Object->GetClass()).Add(ObjectIndex);
#if UE_STORE_OBJECT_LIST_INTERNAL_INDEX
		Object->GetObjectHashInternalIndex() = Position;
#else
		ThreadHash.GetLinks(ObjectIndex).ClassListPosition = Position;
#endif
	}

	UObjectBaseUtility* ObjectWithUtility = static_cast<UObjectBaseUtility*>(Object);
	if ( ObjectWithUtility->IsA(UClass::StaticClass()) )
	{
		UClass* Class = static_cast<UClass*>(ObjectWithUtility);
		UClass* SuperClass = Class->GetSuperClass();
		if ( SuperClass )
		{
			TSet<UClass*>& ChildList = ThreadHash.ClassToChildListMap.FindOrAdd(SuperClass);
			bool bIsAlreadyInSetPtr = false;
			ChildList.Add(Class, &bIsAlreadyInSetPtr);
			check(!bIsAlreadyInSetPtr); // if it already exists, something is wrong with the external code
		}
		ThreadHash.AllClassesVersion++;
		if (Class->IsNative())
		{
			ThreadHash.NativeClassesVersion++;
		}
	}
}

// Assumes that ThreadHash's critical is already locked
AUTORTFM_DISABLE FORCEINLINE static void AddToPackageMap(FUObjectHashTables& ThreadHash, UObjectBase* Object, UPackage* Package)
{
	check(Package != nullptr);
	FHashBucket& Bucket = ThreadHash.PackageToObjectListMap.FindOrAdd(Package);
	checkSlow(!Bucket.Contains(Object)); // if it already exists, something is wrong with the external code
	Bucket.Add(Object);
}

// Assumes that ThreadHash's critical is already locked
AUTORTFM_DISABLE FORCEINLINE static UPackage* AssignExternalPackageToObject(FUObjectHashTables& ThreadHash, UObjectBase* Object, UPackage* Package)
{
	UPackage*& ExternalPackageRef = ThreadHash.ObjectToPackageMap.FindOrAdd(Object);
	UPackage* OldPackage = ExternalPackageRef;
	ExternalPackageRef = Package;
	return OldPackage;
}

#if UE_WITH_REMOTE_OBJECT_HANDLE
// Assumes that ThreadHash's critical is already locked
AUTORTFM_DISABLE FORCEINLINE static void AddToRemoteIdMap(FUObjectHashTables& ThreadHash, UObjectBase* Object)
{
	FRemoteObjectId RemoteId(Object);
	FHashBucket& Bucket = ThreadHash.HashId.FindOrAdd(GetTypeHash(RemoteId));
#if DO_CHECK
	for (FHashBucketIterator It(Bucket); It; ++It)
	{
		UObject* ExistingObject = (UObject*)*It;
		checkf(ExistingObject != Object, TEXT("%s (%s) is being added to the remote id map for the second time"), *GetPathNameSafe(ExistingObject), *RemoteId.ToString());
		FRemoteObjectId ExistingId(ExistingObject);
		checkf(ExistingId != RemoteId || ExistingObject->IsUnreachable(), TEXT("Trying to add %s to the remote id map but it has the same remote id (%s) as %s"), *GetPathNameSafe((UObject*)Object), *RemoteId.ToString(), *GetPathNameSafe(ExistingObject));
	}
#endif
	Bucket.Add(Object);
}
#endif // UE_WITH_REMOTE_OBJECT_HANDLE

// Assumes that ThreadHash's critical is already locked
AUTORTFM_DISABLE FORCEINLINE static void RemoveFromOuterMap(FUObjectHashTables& ThreadHash, UObjectBase* Object)
{
	UObject* Outer = UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object);
	ThreadHash.InnerGroupsLock.CheckWritable(TEXT("inner list (Remove)"));
	if (!LIKELY(ThreadHash.RemoveFromGroup<FInnerGroupTraits>(ThreadHash.InnerGroups, (int32)Object->GetUniqueID(), Outer)))
	{
		OnHashFailure((UObjectBaseUtility*)Object, TEXT("OuterMap"), TEXT("remove miscount"));
	}
}

// Assumes that ThreadHash's critical is already locked
FORCEINLINE void RemoveFromClassMap(FUObjectHashTables& ThreadHash, UObjectBase* Object)
{
	// Only HashObject and UnhashObject call this function, and they are AUTORTFM_DISABLE. The friend declaration in UObjectBase.h carries no annotation, so the guard is what lets this function use the AUTORTFM_DISABLE hash tables
	AutoRTFM::UnreachableIfClosed();

	UObjectBaseUtility* ObjectWithUtility = static_cast<UObjectBaseUtility*>(Object);

	{
		FObjectIndexList& ObjectList = ThreadHash.ClassToObjectListMap.FindOrAdd(Object->GetClass());
		const int32 ObjectIndex = (int32)Object->GetUniqueID();
#if UE_STORE_OBJECT_LIST_INTERNAL_INDEX
		int32& StoredPosition = Object->GetObjectHashInternalIndex();
#else
		int32& StoredPosition = ThreadHash.GetLinks(ObjectIndex).ClassListPosition;
#endif
		int32 Position = StoredPosition;
		if (UNLIKELY(!ObjectList.IsValidPosition(Position) || ObjectList[Position] != ObjectIndex))
		{
			// A stale position would remove another object from the list and leave this one in it, so recover by searching for the object's real position
			UE_LOGF(LogUObjectHash, Error, "Stale object list index for %ls (class %ls): cached %d, list size %d. Recovering by searching for the object's slot.",
				*Object->GetFName().ToString(), *Object->GetClass()->GetFName().ToString(), Position, ObjectList.Num());
			ensureMsgf(false, TEXT("Stale object list index for %s, see the log for details"), *Object->GetFName().ToString());
			Position = INDEX_NONE;
			for (int32 SearchPosition = 0; SearchPosition < ObjectList.Num(); ++SearchPosition)
			{
				if (ObjectList[SearchPosition] == ObjectIndex)
				{
					Position = SearchPosition;
					break;
				}
			}
			if (Position == INDEX_NONE)
			{
				OnHashFailure((UObjectBaseUtility*)Object, TEXT("ClassMap"), TEXT("remove miscount"));
			}
		}

		const int32 MovedObjectIndex = ObjectList.RemoveAtSwap(Position);
		if (MovedObjectIndex != INDEX_NONE)
		{
#if UE_STORE_OBJECT_LIST_INTERNAL_INDEX
			GetHashedObject(MovedObjectIndex)->GetObjectHashInternalIndex() = Position;
#else
			ThreadHash.GetLinks(MovedObjectIndex).ClassListPosition = Position;
#endif
		}
		StoredPosition = INDEX_NONE;

		if (!ObjectList.Num())
		{
			ThreadHash.ClassToObjectListMap.Remove(Object->GetClass());
		}
	}

	if ( ObjectWithUtility->IsA(UClass::StaticClass()) )
	{
		UClass* Class = static_cast<UClass*>(ObjectWithUtility);
		UClass* SuperClass = Class->GetSuperClass();
		if ( SuperClass )
		{
			// Remove the class from the SuperClass' child list
			TSet<UClass*>& ChildList = ThreadHash.ClassToChildListMap.FindOrAdd(SuperClass);
			int32 NumRemoved = ChildList.Remove(Class);

			if (!LIKELY(NumRemoved == 1))
			{
				OnHashFailure((UObjectBaseUtility*)Object, TEXT("ClassToChildListMap"), TEXT("remove miscount"));
			}

			if (!ChildList.Num())
			{
				ThreadHash.ClassToChildListMap.Remove(SuperClass);
			}
		}
		ThreadHash.AllClassesVersion++;
		if (Class->IsNative())
		{
			ThreadHash.NativeClassesVersion++;
		}
	}
}

// Assumes that ThreadHash's critical is already locked
AUTORTFM_DISABLE FORCEINLINE static void RemoveFromPackageMap(FUObjectHashTables& ThreadHash, UObjectBase* Object, UPackage* Package)
{
	check(Package != nullptr);
	FHashBucket& Bucket = ThreadHash.PackageToObjectListMap.FindOrAdd(Package);
	int32 NumRemoved = Bucket.Remove(Object);

	if (!LIKELY(NumRemoved == 1))
	{
		OnHashFailure((UObjectBaseUtility*)Object, TEXT("PackageMap"), TEXT("remove miscount"));
	}

	if (!Bucket.Num())
	{
		ThreadHash.PackageToObjectListMap.Remove(Package);
	}
}

// Assumes that ThreadHash's critical is already locked
AUTORTFM_DISABLE FORCEINLINE static UPackage* UnassignExternalPackageFromObject(FUObjectHashTables& ThreadHash, UObjectBase* Object)
{
	UPackage* OldPackage = nullptr;
	ThreadHash.ObjectToPackageMap.RemoveAndCopyValue(Object, OldPackage);
	return OldPackage;
}

#if UE_WITH_REMOTE_OBJECT_HANDLE
// Assumes that ThreadHash's critical is already locked
AUTORTFM_DISABLE FORCEINLINE static void RemoveFromRemoteIdMap(FUObjectHashTables& ThreadHash, UObjectBase* Object)
{
	const uint32 Hash = GetTypeHash(FRemoteObjectId(Object));
	FHashBucket& Bucket = ThreadHash.HashId.FindOrAdd(Hash);
	int32 NumRemoved = Bucket.Remove(Object);

	if (!LIKELY(NumRemoved == 1))
	{
		// UnhashObjectFromRemoteIdMap has already run for an object whose construction was rolled back.
		if (NumRemoved != 0 || !((UObjectBaseUtility*)Object)->HasAnyInternalFlags(EInternalObjectFlags::AutoRTFMConstructionAborted))
		{
			OnHashFailure((UObjectBaseUtility*)Object, TEXT("HashId"), TEXT("remove miscount"));
		}
	}

	if (!Bucket.Num())
	{
		ThreadHash.HashId.Remove(Hash);
	}
}

void UnhashObjectFromRemoteIdMap(UObjectBase* Object)
{
	LLM_SCOPE_BYTAG(UObjectHash);
	LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::Assets);
	LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_CLEAR_SCOPE();

	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock LockHash(ThreadHash);
	RemoveFromRemoteIdMap(ThreadHash, Object);
}
#endif // UE_WITH_REMOTE_OBJECT_HANDLE

void ShrinkUObjectHashTables()
{
	LLM_SCOPE_BYTAG(UObjectHash);
	LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::Assets);
	LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_CLEAR_SCOPE();
	TRACE_CPUPROFILER_EVENT_SCOPE(ShrinkUObjectHashTables);
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock HashLock(ThreadHash);
	ThreadHash.ShrinkMaps();
}

uint64 GetRegisteredClassesVersionNumber()
{
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	return ThreadHash.AllClassesVersion;
}

uint64 GetRegisteredNativeClassesVersionNumber()
{
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	return ThreadHash.NativeClassesVersion;
}

AUTORTFM_DISABLE static void ShrinkUObjectHashTablesDel(const TArray<FString>& Args)
{
	ShrinkUObjectHashTables();
}

static FAutoConsoleCommand ShrinkUObjectHashTablesCmd(
	TEXT("ShrinkUObjectHashTables"),
	TEXT("Shrinks all of the UObject hash tables."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&ShrinkUObjectHashTablesDel)
);

bool GAllowGetObjectsReturnUnreachableObjects = false;

static inline void AddMandatoryInternalExclusionFlags(EInternalObjectFlags& InOutExclusionFlags)
{
	InOutExclusionFlags |= GetMandatoryInternalExclusionFlags();
}
static inline void ConditionallyRemoveUnreachableFlag(EInternalObjectFlags& InOutExclusionFlags, EGetObjectsFlags Flags)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	if (EnumHasAnyFlags(Flags, EGetObjectsFlags::EvenIfUnreachable))
	{
		checkf(GAllowGetObjectsReturnUnreachableObjects, TEXT("EGetObjectsFlags::EvenIfUnreachable specified but it's not allowed in the current context"));
		InOutExclusionFlags &= ~(EInternalObjectFlags::Unreachable);
	}
#endif
}

void GetObjectsWithOuter(const class UObjectBase* Outer, TArray<UObject *>& Results, EGetObjectsFlags Flags, EObjectFlags ExclusionFlags, EInternalObjectFlags ExclusionInternalFlags)
{
	if (AutoRTFM::IsClosed())
	{
		Results.Append(AutoRTFM::Open([&]
		{
			TArray<UObject*> OpenResults;
			GetObjectsWithOuter(Outer, OpenResults, Flags, ExclusionFlags, ExclusionInternalFlags);
			return OpenResults;
		}));
		return;
	}

		checkf(Outer != nullptr, TEXT("Getting objects with a null outer is no longer supported. If you want to get all packages you might consider using GetObjectsOfClass instead."));

#if WITH_EDITOR
	if (const UPackage* OuterPackage = Cast<UPackage>(Outer))
	{
		// uncomment ensure to more easily find place where GetObjectsWithOuter should be replaced with GetObjectsWithPackage
		// ensure(!OuterPackage);

		GetObjectsWithPackage(OuterPackage, Results, Flags, ExclusionFlags, ExclusionInternalFlags);
		return;
	}
#endif

	// We don't want to return any objects that are currently being background loaded unless we're using the object iterator during async loading.
	AddMandatoryInternalExclusionFlags(ExclusionInternalFlags);
	ConditionallyRemoveUnreachableFlag(ExclusionInternalFlags, Flags);
	const bool bIncludeNestedObjects = EnumHasAnyFlags(Flags, EGetObjectsFlags::IncludeNestedObjects);

	int32 StartNum = Results.Num();
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock HashLock(ThreadHash);
	for (FInnerListIterator It(ThreadHash, Outer); It; ++It)
	{
		UObject *Object = It.GetObject();
		if (!Object->HasAnyFlags(ExclusionFlags) && !Object->HasAnyInternalFlags(ExclusionInternalFlags))
		{
			if (UE::GC::GIsIncrementalReachabilityPending)
			{
				UE::GC::MarkAsReachable(Object);
			}
			Results.Add(Object);
		}
	}
	int32 MaxResults = GUObjectArray.GetObjectArrayNum();
	while (StartNum != Results.Num() && bIncludeNestedObjects)
	{
		int32 RangeStart = StartNum;
		int32 RangeEnd = Results.Num();
		StartNum = RangeEnd;
		for (int32 Index = RangeStart; Index < RangeEnd; Index++)
		{
			for (FInnerListIterator It(ThreadHash, Results[Index]); It; ++It)
			{
				UObject *Object = It.GetObject();
				if (!Object->HasAnyFlags(ExclusionFlags) && !Object->HasAnyInternalFlags(ExclusionInternalFlags))
				{
					if (UE::GC::GIsIncrementalReachabilityPending)
					{
						UE::GC::MarkAsReachable(Object);
					}
					Results.Add(Object);
				}
			}
		}
		check(Results.Num() <= MaxResults); // otherwise we have a cycle in the outer chain, which should not be possible
	}
}

void ForEachObjectWithOuterBreakable(const class UObjectBase* Outer, TFunctionRef<bool(UObject*)> Operation, EGetObjectsFlags Flags, EObjectFlags ExclusionFlags, EInternalObjectFlags ExclusionInternalFlags)
{
	if (AutoRTFM::IsClosed())
	{
		const TArray<UObject*> Objects = AutoRTFM::Open([&]
		{
			TArray<UObject*> OpenObjects;
			ForEachObjectWithOuterBreakable(Outer, [&OpenObjects](UObject* Object) { OpenObjects.Add(Object); return true; }, Flags, ExclusionFlags, ExclusionInternalFlags);
			return OpenObjects;
		});
		for (UObject* Object : Objects)
		{
			if (!Operation(Object))
			{
				break;
			}
		}
		return;
	}

		checkf(Outer != nullptr, TEXT("Getting objects with a null outer is no longer supported. If you want to get all packages you might consider using GetObjectsOfClass instead."));
	
#if WITH_EDITOR
	if (const UPackage* OuterPackage = Cast<UPackage>(Outer))
	{
		// uncomment ensure to more easily find place where GetObjectsWithOuter should be replaced with GetObjectsWithPackage
		// ensure(!OuterPackage)

		ForEachObjectWithPackage(OuterPackage, Operation, Flags, ExclusionFlags, ExclusionInternalFlags);
		return;
	}
#endif

	// We don't want to return any objects that are currently being background loaded unless we're using the object iterator during async loading.
	AddMandatoryInternalExclusionFlags(ExclusionInternalFlags);
	ConditionallyRemoveUnreachableFlag(ExclusionInternalFlags, Flags);
	const bool bIncludeNestedObjects = EnumHasAnyFlags(Flags, EGetObjectsFlags::IncludeNestedObjects);

	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock HashLock(ThreadHash);
	// The first inner of each outer that is still to be visited, so the inner group of an outer is searched once
	TArray<int32, TInlineAllocator<1> > InnerGroupsToVisit;

	TBucketMapLock InnerGroupsLock(ThreadHash.InnerGroupsLock);
	if (const int32 InnerGroup = ThreadHash.FindInnerGroup(Outer); InnerGroup != INDEX_NONE)
	{
		InnerGroupsToVisit.Add(InnerGroup);
	}
	while (InnerGroupsToVisit.Num())
	{
		for (FInnerListIterator It(ThreadHash, InnerGroupsToVisit.Pop()); It; ++It)
		{
			UObject *Object = It.GetObject();
			if (!Object->HasAnyFlags(ExclusionFlags) && !Object->HasAnyInternalFlags(ExclusionInternalFlags))
			{
				if (UE::GC::GIsIncrementalReachabilityPending)
				{
					UE::GC::MarkAsReachable(Object);
				}
				if (!Operation(Object))
				{
					InnerGroupsToVisit.Empty();
					break;
				}
			}
			if (bIncludeNestedObjects)
			{
				if (const int32 InnerGroup = ThreadHash.FindInnerGroup(Object); InnerGroup != INDEX_NONE)
				{
					InnerGroupsToVisit.Add(InnerGroup);
				}
			}
		}
	}
}

UObjectBase* FindObjectWithOuter(const class UObjectBase* Outer, const class UClass* ClassToLookFor, FName NameToLookFor)
{
	UObject* Result = nullptr;
	check( Outer );
	
	if(!NameToLookFor.IsNone())
	{
		// Don't calculate mandatory exclusion flags here as they are handled inside
		Result = StaticFindObjectFastInternal(ClassToLookFor, static_cast<const UObject*>(Outer), NameToLookFor);
	}
	else
	{
		// We don't want to return any objects that are currently being background loaded unless we're using the object iterator during async loading.
		EInternalObjectFlags ExclusionInternalFlags = GetMandatoryInternalExclusionFlags();

		{
			FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
			FHashTableLock HashLock(ThreadHash);

			for (FInnerListIterator It(ThreadHash, Outer); It; ++It)
			{
				UObject *Object = It.GetObject();
				if (Object->HasAnyInternalFlags(ExclusionInternalFlags))
				{
					continue;
				}
				if (ClassToLookFor && !Object->IsA(ClassToLookFor))
				{
					continue;
				}
				Result = Object;
				break;
			}
			if (Result && UE::GC::GIsIncrementalReachabilityPending)
			{
				UE::GC::MarkAsReachable(Result);
			}
		}
	}
	return Result;
}

void GetObjectsWithPackage(const class UPackage* Package, TArray<UObject *>& Results, EGetObjectsFlags Flags, EObjectFlags ExclusionFlags, EInternalObjectFlags ExclusionInternalFlags)
{
	ForEachObjectWithPackage(Package, [&Results](UObject* Object)
	{
		Results.Add(Object);
		return true;
	}, Flags, ExclusionFlags, ExclusionInternalFlags);
}

void ForEachObjectWithPackage(const class UPackage* Package, TFunctionRef<bool(UObject*)> Operation, EGetObjectsFlags Flags, EObjectFlags ExclusionFlags, EInternalObjectFlags ExclusionInternalFlags)
{
	if (AutoRTFM::IsClosed())
	{
		const TArray<UObject*> Objects = AutoRTFM::Open([&]
		{
			TArray<UObject*> OpenObjects;
			ForEachObjectWithPackage(Package, [&OpenObjects](UObject* Object) { OpenObjects.Add(Object); return true; }, Flags, ExclusionFlags, ExclusionInternalFlags);
			return OpenObjects;
		});
		for (UObject* Object : Objects)
		{
			if (!Operation(Object))
			{
				break;
			}
		}
		return;
	}

		check(Package != nullptr);

	// We don't want to return any objects that are currently being background loaded unless we're using the object iterator during async loading.
	AddMandatoryInternalExclusionFlags(ExclusionInternalFlags);
	ConditionallyRemoveUnreachableFlag(ExclusionInternalFlags, Flags);
	const bool bIncludeNestedObjects = EnumHasAnyFlags(Flags, EGetObjectsFlags::IncludeNestedObjects);

	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock HashLock(ThreadHash);
	// The first inner of each outer that is still to be visited, so the inner group of an outer is searched once
	TArray<int32, TInlineAllocator<1> > InnerGroupsToVisit;

	TBucketMapLock PackageToObjectListMapLock(ThreadHash.PackageToObjectListMap);
	TBucketMapLock InnerGroupsLock(ThreadHash.InnerGroupsLock);

	// Returns false to stop the iteration
	auto VisitObject = [&ThreadHash, &Operation, &InnerGroupsToVisit, Package, ExclusionFlags, ExclusionInternalFlags, bIncludeNestedObjects] AUTORTFM_DISABLE (UObject* Object)
	{
		UPackage* ObjectPackage = Object->GetExternalPackageInternal();
		bool bIsInPackage = ObjectPackage == Package || ObjectPackage == nullptr;

		if (!Object->HasAnyFlags(ExclusionFlags) &&
			!Object->HasAnyInternalFlags(ExclusionInternalFlags) &&
			bIsInPackage)
		{
			if (UE::GC::GIsIncrementalReachabilityPending)
			{
				UE::GC::MarkAsReachable(Object);
			}
			if (!Operation(Object))
			{
				return false;
			}
		}
		if (bIncludeNestedObjects && bIsInPackage)
		{
			if (const int32 InnerGroup = ThreadHash.FindInnerGroup(Object); InnerGroup != INDEX_NONE)
			{
				InnerGroupsToVisit.Add(InnerGroup);
			}
		}
		return true;
	};

	// Returns false if the iteration was stopped
	auto VisitOuters = [&ThreadHash, &InnerGroupsToVisit, &VisitObject] AUTORTFM_DISABLE ()
	{
		while (InnerGroupsToVisit.Num())
		{
			for (FInnerListIterator It(ThreadHash, InnerGroupsToVisit.Pop()); It; ++It)
			{
				if (!VisitObject(It.GetObject()))
				{
					return false;
				}
			}
		}
		return true;
	};

	// Objects that have this package as their outer are visited before the objects that have it as their external package
	if (const int32 InnerGroup = ThreadHash.FindInnerGroup(Package); InnerGroup != INDEX_NONE)
	{
		InnerGroupsToVisit.Add(InnerGroup);
	}
	if (!VisitOuters())
	{
		return;
	}

	if (FHashBucket* Inners = ThreadHash.PackageToObjectListMap.Find(Package))
	{
		for (FHashBucketIterator It(*Inners); It; ++It)
		{
			if (!VisitObject(static_cast<UObject*>(*It)))
			{
				return;
			}
		}
		VisitOuters();
	}
}

/** Helper function that returns all the children of the specified class recursively */
template<typename ClassType, typename ArrayAllocator>
AUTORTFM_DISABLE static void RecursivelyPopulateDerivedClasses(FUObjectHashTables& ThreadHash, const UClass* ParentClass, TArray<ClassType, ArrayAllocator>& OutAllDerivedClass, const EInternalObjectFlags ExclusionFlags)
{
	// Start search with the parent class at virtual index Num-1, then continue searching from index Num as things are added
	int32 SearchIndex = OutAllDerivedClass.Num() - 1;
	const UClass* SearchClass = ParentClass;

	while (1)
	{
		TSet<UClass*>* ChildSet = ThreadHash.ClassToChildListMap.Find(SearchClass);
		if (ChildSet)
		{
			OutAllDerivedClass.Reserve(OutAllDerivedClass.Num() + ChildSet->Num());
			for (UClass* ChildClass : *ChildSet)
			{
				if (ExclusionFlags == EInternalObjectFlags::None || !ChildClass->HasAnyInternalFlags(ExclusionFlags))
				{
					OutAllDerivedClass.Add(ChildClass);
				}
			}
		}

		// Now search at next index, if it has been filled in by code above
		SearchIndex++;

		if (SearchIndex < OutAllDerivedClass.Num())
		{
			SearchClass = OutAllDerivedClass[SearchIndex];
		}
		else
		{
			return;
		}
	}
}

void GetObjectsOfClass(const UClass* ClassToLookFor, TArray<UObject *>& Results, bool bIncludeDerivedClasses, EObjectFlags ExclusionFlags, EInternalObjectFlags ExclusionInternalFlags)
{
	SCOPE_CYCLE_COUNTER(STAT_Hash_GetObjectsOfClass);

	ForEachObjectOfClass(ClassToLookFor,
		[&Results](UObject* Object)
		{
			Results.Add(Object);
		}
	, bIncludeDerivedClasses, ExclusionFlags, ExclusionInternalFlags);

	check(Results.Num() <= GUObjectArray.GetObjectArrayNum()); // otherwise we have a cycle in the outer chain, which should not be possible
}

/** Calls the operation for the object of one entry of the object list of a class, if the object passes the exclusion flags */
FORCEINLINE void VisitObjectListEntry(int32 ObjectIndex, uint32 NumObjectIndices, const UClass* SearchClass, TFunctionRef<void(UObject*)> Operation, EObjectFlags ExcludeFlags, EInternalObjectFlags ExclusionInternalFlags)
{
	// A corrupted class list can yield an invalid entry. Skip and report invalid entries rather than faulting midscan.
	FUObjectItem* ObjectItem = (uint32)ObjectIndex < NumObjectIndices ? GetHashedObjectItem(ObjectIndex) : nullptr;
	UObject* Object = ObjectItem ? static_cast<UObject*>(ObjectItem->GetObject()) : nullptr;
	if (!Object)
	{
		UE_LOGF(LogUObjectHash, Error, "Invalid entry %d in object list for class %ls; the class object list may be corrupt.", ObjectIndex, *SearchClass->GetFName().ToString());
		return;
	}
	if (!ObjectItem->HasAnyFlags(ExclusionInternalFlags))
	{
		// The index of a stale entry can be in use by an object of another class
		if (UNLIKELY(Object->GetClass() != SearchClass))
		{
			UE_LOGF(LogUObjectHash, Error, "Entry %d in object list for class %ls is an object of class %ls; the class object list may be corrupt.", ObjectIndex, *SearchClass->GetFName().ToString(), *Object->GetClass()->GetFName().ToString());
			return;
		}
		if (!Object->HasAnyFlags(ExcludeFlags))
		{
			if (UE::GC::GIsIncrementalReachabilityPending)
			{
				UE::GC::MarkAsReachable(Object);
			}
			Operation(Object);
		}
	}
}

AUTORTFM_DISABLE static FORCEINLINE void ForEachObjectOfClasses_Implementation(FUObjectHashTables& ThreadHash, TArrayView<const UClass* const> ClassesToLookFor, TFunctionRef<void(UObject*)> Operation, EObjectFlags ExcludeFlags /*= RF_ClassDefaultObject*/, EInternalObjectFlags ExclusionInternalFlags /*= EInternalObjectFlags::None*/)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ForEachObjectOfClasses_Implementation);

	// We don't want to return any objects that are currently being background loaded unless we're using the object iterator during async loading.
	ExclusionInternalFlags |= GetMandatoryInternalExclusionFlags();

	TBucketMapLock ClassToObjectListMapLock(ThreadHash.ClassToObjectListMap);

	// The objects of a class are scattered in memory, so the item and the object of entries further in the list are requested before they are read
	constexpr int32 ItemPrefetchDistance = 8;
	constexpr int32 ObjectPrefetchDistance = 4;
	static_assert(ObjectPrefetchDistance <= ItemPrefetchDistance);
	// The lists cannot change during the iteration, so every valid entry is below this count
	const uint32 NumObjectIndices = (uint32)GUObjectArray.GetObjectArrayNum();

	for (const UClass* SearchClass : ClassesToLookFor)
	{
		if (const FObjectIndexList* List = ThreadHash.ClassToObjectListMap.Find(SearchClass))
		{
			const int32* ObjectIndices = List->begin();
			const int32 NumObjectsInList = List->Num();
			// Most lists are short, the entries that have nothing to prefetch are visited by a loop without the prefetch code
			const int32 NumObjectsWithPrefetch = FMath::Max(NumObjectsInList - ItemPrefetchDistance, 0);
			int32 Position = 0;
			for (; Position < NumObjectsWithPrefetch; ++Position)
			{
				if ((uint32)ObjectIndices[Position + ItemPrefetchDistance] < NumObjectIndices)
				{
					GUObjectArray.GetObjectItemArrayUnsafe().PrefetchObjectPtr(ObjectIndices[Position + ItemPrefetchDistance]);
				}
				if ((uint32)ObjectIndices[Position + ObjectPrefetchDistance] < NumObjectIndices)
				{
					FPlatformMisc::Prefetch(GetHashedObjectItem(ObjectIndices[Position + ObjectPrefetchDistance])->GetObject());
				}
				VisitObjectListEntry(ObjectIndices[Position], NumObjectIndices, SearchClass, Operation, ExcludeFlags, ExclusionInternalFlags);
			}
			for (; Position < NumObjectsInList; ++Position)
			{
				VisitObjectListEntry(ObjectIndices[Position], NumObjectIndices, SearchClass, Operation, ExcludeFlags, ExclusionInternalFlags);
			}
		}
	}
}

void ForEachObjectOfClass(const UClass* ClassToLookFor, TFunctionRef<void(UObject*)> Operation, bool bIncludeDerivedClasses, EObjectFlags ExclusionFlags, EInternalObjectFlags ExclusionInternalFlags)
{
	if (AutoRTFM::IsClosed())
	{
		const TArray<UObject*> Objects = AutoRTFM::Open([&]
		{
			TArray<UObject*> OpenObjects;
			ForEachObjectOfClass(ClassToLookFor, [&OpenObjects](UObject* Object) { OpenObjects.Add(Object); }, bIncludeDerivedClasses, ExclusionFlags, ExclusionInternalFlags);
			return OpenObjects;
		});
		for (UObject* Object : Objects)
		{
			Operation(Object);
		}
		return;
	}

		TRACE_CPUPROFILER_EVENT_SCOPE(ForEachObjectOfClass);

	// Most classes searched for have around 10 subclasses, some have hundreds
	TArray<const UClass*, TInlineAllocator<16>> ClassesToSearch;
	ClassesToSearch.Add(ClassToLookFor);

	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock HashLock(ThreadHash);

	if (bIncludeDerivedClasses)
	{
		// RecursivelyPopulate expects the full exclusion flags, while the implementation function adds them
		RecursivelyPopulateDerivedClasses(ThreadHash, ClassToLookFor, ClassesToSearch, ExclusionInternalFlags | GetMandatoryInternalExclusionFlags());
	}

	ForEachObjectOfClasses_Implementation(ThreadHash, ClassesToSearch, Operation, ExclusionFlags, ExclusionInternalFlags);
}

void ForEachObjectOfClasses(TArrayView<const UClass* const> ClassesToLookFor, TFunctionRef<void(UObject*)> Operation, EObjectFlags ExcludeFlags /*= RF_ClassDefaultObject*/, EInternalObjectFlags ExclusionInternalFlags /*= EInternalObjectFlags::None*/)
{
	if (AutoRTFM::IsClosed())
	{
		const TArray<UObject*> Objects = AutoRTFM::Open([&]
		{
			TArray<UObject*> OpenObjects;
			ForEachObjectOfClasses(ClassesToLookFor, [&OpenObjects](UObject* Object) { OpenObjects.Add(Object); }, ExcludeFlags, ExclusionInternalFlags);
			return OpenObjects;
		});
		for (UObject* Object : Objects)
		{
			Operation(Object);
		}
		return;
	}

		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock HashLock(ThreadHash);

	ForEachObjectOfClasses_Implementation(ThreadHash, ClassesToLookFor, Operation, ExcludeFlags, ExclusionInternalFlags);
}

void GetDerivedClasses(const UClass* ClassToLookFor, TArray<UClass*>& Results, bool bRecursive)
{
	if (AutoRTFM::IsClosed())
	{
		Results.Append(AutoRTFM::Open([&]
		{
			TArray<UClass*> OpenResults;
			GetDerivedClasses(ClassToLookFor, OpenResults, bRecursive);
			return OpenResults;
		}));
		return;
	}

		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock HashLock(ThreadHash);

	const EInternalObjectFlags ExclusionFlags = GetMandatoryInternalExclusionFlags();
	if (bRecursive)
	{
		RecursivelyPopulateDerivedClasses(ThreadHash, ClassToLookFor, Results, ExclusionFlags);
	}
	else
	{
		TSet<UClass*>* DerivedClasses = ThreadHash.ClassToChildListMap.Find(ClassToLookFor);
		if (DerivedClasses)
		{
			Results.Reserve(Results.Num() + DerivedClasses->Num());
			for (UClass* DerivedClass : *DerivedClasses)
			{
				if (!DerivedClass->HasAnyInternalFlags(ExclusionFlags))
				{
					Results.Add(DerivedClass);
				}
			}
		}
	}
}

TMap<UClass*, TSet<UClass*>> GetAllDerivedClasses()
{
	if (AutoRTFM::IsClosed())
	{
		return AutoRTFM::Open([&]
		{
			return GetAllDerivedClasses();
		});
	}

		TRACE_CPUPROFILER_EVENT_SCOPE(GetAllDerivedClasses);

	TMap<UClass*, TSet<UClass*>> Classes;
	bool bIsAsyncLoading = false;
	{
		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
		FHashTableLock HashLock(ThreadHash);
		Classes = ThreadHash.ClassToChildListMap;
		bIsAsyncLoading = IsAsyncLoading();
	}

	// We don't need any filtering if the loader is currently idle
	if (bIsAsyncLoading)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(GetAllDerivedClasses_AsyncLoadingFilter);

		const EInternalObjectFlags ExclusionFlags = GetMandatoryInternalExclusionFlags();
		for (auto It = Classes.CreateIterator(); It; ++It)
		{
			if (It->Key->HasAnyInternalFlags(ExclusionFlags))
			{
				It.RemoveCurrent();
			}
			else
			{
				for (auto InnerIt = It->Value.CreateIterator(); InnerIt; ++InnerIt)
				{
					UClass* Class = *InnerIt;
					if (Class->HasAnyInternalFlags(ExclusionFlags))
					{
						InnerIt.RemoveCurrent();
					}
				}
			}
		}
	}

	return Classes;
}

bool ClassHasInstancesAsyncLoading(const UClass* ClassToLookFor)
{
	TArray<const UClass*> ClassesToSearch;
	ClassesToSearch.Add(ClassToLookFor);

	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock HashLock(ThreadHash);

	// No exclusion flags since the goal of this function is to test those flags presence
	RecursivelyPopulateDerivedClasses(ThreadHash, ClassToLookFor, ClassesToSearch, EInternalObjectFlags::None);

	for (const UClass* SearchClass : ClassesToSearch)
	{
		if (const FObjectIndexList* List = ThreadHash.ClassToObjectListMap.Find(SearchClass))
		{
			for (const int32 ObjectIndex : *List)
			{
				UObject *Object = static_cast<UObject*>(GetHashedObject(ObjectIndex));
				// If the object is async loading we'll want to indicate as such to the caller,
				// excepting two cases - garbage objects and the CDO:
				if (Object->HasAnyInternalFlags(EInternalObjectFlags_AsyncLoading) 
					// garbage objects won't require that the class be kept alive:
					&& !Object->HasAnyInternalFlags(EInternalObjectFlags::Garbage) 
					// CDO is required and owned by the class - also doesn't need to keep the class alive:
					&& !Object->HasAnyFlags(RF_ClassDefaultObject)) 
				{
					return true;
				}
			}
		}
	}

	return false;
}

void HashObject(UObjectBase* Object)
{
	FName Name = Object->GetFName();
	if (!Name.IsNone())
	{
		LLM_SCOPE_BYTAG(UObjectHash);
		LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::Assets);
		LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::AssetClasses);
		UE_TRACE_METADATA_CLEAR_SCOPE();
#if !UE_BUILD_TEST && !UE_BUILD_SHIPPING
		SCOPE_CYCLE_COUNTER(STAT_Hash_HashObject);
#endif
		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
		FHashTableLock HashLock(ThreadHash);

		const int32 ObjectIndex = (int32)Object->GetUniqueID();
		FUObjectHashLinks& Links = ThreadHash.GetOrAllocateLinks(ObjectIndex);
		ThreadHash.OnObjectHashed(Object, Links);
#if !UE_BUILD_TEST && !UE_BUILD_SHIPPING
		if (Links.NameNext != INDEX_NONE)
		{
			OnHashFailure((UObjectBaseUtility*)Object, TEXT("Hash"), TEXT("double add"));
		}
#endif
		ThreadHash.AddToGroup<FNameGroupTraits>(ThreadHash.NameGroups, ObjectIndex, Name);

		if (PTRINT Outer = (PTRINT)Object->GetOuter())
		{
			const uint32 Hash = GetObjectOuterHash(Name, Outer);
#if !UE_BUILD_TEST && !UE_BUILD_SHIPPING
			if (ThreadHash.IsInOuterHash(ObjectIndex, Hash))
			{
				OnHashFailure((UObjectBaseUtility*)Object, TEXT("HashOuter"), TEXT("double add"));
			}
#endif
			ThreadHash.AddToOuterHash(ObjectIndex, Hash);

			AddToOuterMap(ThreadHash, Object);
		}

		AddToClassMap( ThreadHash, Object );

#if UE_WITH_REMOTE_OBJECT_HANDLE
		AddToRemoteIdMap(ThreadHash, Object);
#endif
	}
}

/**
 * Remove an object to the name hash tables
 *
 * @param	Object		Object to remove from the hash tables
 */
void UnhashObject(UObjectBase* Object)
{
	FName Name = Object->GetFName();
	if (!Name.IsNone())
	{
		LLM_SCOPE_BYTAG(UObjectHash);
		LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::Assets);
		LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::AssetClasses);
		UE_TRACE_METADATA_CLEAR_SCOPE();
#if !UE_BUILD_TEST && !UE_BUILD_SHIPPING
		SCOPE_CYCLE_COUNTER(STAT_Hash_UnhashObject);
#endif
		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
		FHashTableLock LockHash(ThreadHash);

		const int32 ObjectIndex = (int32)Object->GetUniqueID();
		if (!LIKELY(ThreadHash.RemoveFromGroup<FNameGroupTraits>(ThreadHash.NameGroups, ObjectIndex, Name)))
		{
			OnHashFailure((UObjectBaseUtility*)Object, TEXT("Hash"), TEXT("remove miscount"));
		}

		if (PTRINT Outer = (PTRINT)UE::CoreUObject::Private::FObjectHandleUtils::GetNonAccessTrackedOuterNoResolve(Object))
		{
			const uint32 Hash = GetObjectOuterHash(Name, Outer);
			if (!LIKELY(ThreadHash.RemoveFromOuterHash(ObjectIndex, Hash)))
			{
				OnHashFailure((UObjectBaseUtility*)Object, TEXT("HashOuter"), TEXT("remove miscount"));
			}

			RemoveFromOuterMap(ThreadHash, Object);
		}

		RemoveFromClassMap( ThreadHash, Object );

#if UE_WITH_REMOTE_OBJECT_HANDLE
		RemoveFromRemoteIdMap(ThreadHash, Object);
#endif
	}
}

void HashObjectExternalPackage(UObjectBase* Object, UPackage* Package)
{
	if (AutoRTFM::IsClosed())
	{
		UPackage* const OldPackage = AutoRTFM::Open([&]
		{
			FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
			FHashTableLock LockHash(ThreadHash);
			UPackage* const Previous = ThreadHash.ObjectToPackageMap.FindRef(Object);
			HashObjectExternalPackage(Object, Package);
			return Previous;
		});
		if (OldPackage != Package)
		{
			// Restore the previous package on abort, unless something outside of the transaction has
			// assigned a different package in the meantime.
			UE_AUTORTFM_ONABORT(Object, Package, OldPackage)
			{
				FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
				FHashTableLock LockHash(ThreadHash);
				if (ensureMsgf(ThreadHash.ObjectToPackageMap.FindRef(Object) == Package, TEXT("Unable to restore the external package of an object on transaction abort, as it was reassigned outside of the transaction")))
				{
					HashObjectExternalPackage(Object, OldPackage);
				}
			};
		}
		return;
	}

		LLM_SCOPE_BYTAG(UObjectHash);
	LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::Assets);
	LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_CLEAR_SCOPE();
	if (Package)
	{
		FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
		FHashTableLock LockHash(ThreadHash);
		UPackage* OldPackage = AssignExternalPackageToObject(ThreadHash, Object, Package);
		if (OldPackage != Package)
		{
			if (OldPackage)
			{
				RemoveFromPackageMap(ThreadHash, Object, OldPackage);
			}
			AddToPackageMap(ThreadHash, Object, Package);
		}
		Object->AtomicallySetFlags(RF_HasExternalPackage);
	}
	else
	{
		UnhashObjectExternalPackage(Object);
	}
}

void UnhashObjectExternalPackage(class UObjectBase* Object)
{
	if (AutoRTFM::IsClosed())
	{
		// HashObjectExternalPackage() handles unassigning in the closed when given a null package.
		HashObjectExternalPackage(Object, nullptr);
		return;
	}

		LLM_SCOPE_BYTAG(UObjectHash);
	LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::Assets);
	LLM_TAGSET_SCOPE_CLEAR(ELLMTagSet::AssetClasses);
	UE_TRACE_METADATA_CLEAR_SCOPE();
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock LockHash(ThreadHash);
	Object->AtomicallyClearFlags(RF_HasExternalPackage);
	if (UPackage* Package = UnassignExternalPackageFromObject(ThreadHash, Object))
	{
		RemoveFromPackageMap(ThreadHash, Object, Package);
	}
}

UPackage* GetObjectExternalPackageThreadSafe(const UObjectBase* Object)
{
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	FHashTableLock LockHash(ThreadHash);
	UPackage* ExternalPackage = ThreadHash.ObjectToPackageMap.FindRef(Object);
	UE_CLOGF(!ExternalPackage && ((Object->GetFlags() & RF_HasExternalPackage) != 0), LogUObjectHash, Warning, "Object %ls ExternalPackage is invalid: RF_HasExternalPackage is set, but ExternalPackage is nullptr.", *static_cast<const UObjectBaseUtility*>(Object)->GetPathName());
	return ExternalPackage;
}

UPackage* GetObjectExternalPackageInternal(const UObjectBase* Object)
{
	FUObjectHashTables& ThreadHash = FUObjectHashTables::Get();
	return ThreadHash.ObjectToPackageMap.FindRef(Object);
}

/**
 * Prevents any other threads from finding/adding UObjects (e.g. while GC is running)
*/
void LockUObjectHashTables()
{
#if THREADSAFE_UOBJECTS
	FUObjectHashTables::Get().Lock();
#else
	check(IsInGameThread());
#endif
}

/**
 * Releases UObject hash tables lock (e.g. after GC has finished running)
 */
void UnlockUObjectHashTables()
{
#if THREADSAFE_UOBJECTS
	FUObjectHashTables::Get().Unlock();
#else
	check(IsInGameThread());
#endif
}

/** Number of bytes of the hash links of each object used by the name hash */
static constexpr SIZE_T NameHashLinkBytes = sizeof(FUObjectHashLinks::NameGroupNext) + sizeof(FUObjectHashLinks::NameNext) + sizeof(FUObjectHashLinks::NamePrev);
/** Number of bytes of the hash links of each object used by the outer hash */
static constexpr SIZE_T OuterHashLinkBytes = sizeof(FUObjectHashLinks::OuterHashNext);
/** Number of bytes of the hash links of each object used by the lists of objects with the same outer */
static constexpr SIZE_T InnerListLinkBytes = sizeof(FUObjectHashLinks::InnerGroupNext) + sizeof(FUObjectHashLinks::InnerNext) + sizeof(FUObjectHashLinks::InnerPrev);
#if !UE_STORE_OBJECT_LIST_INTERNAL_INDEX
/** Number of bytes of the hash links of each object used by the class object lists */
static constexpr SIZE_T ClassListLinkBytes = sizeof(FUObjectHashLinks::ClassListPosition);
#endif

AUTORTFM_DISABLE static void LogNameHashStatistics(FUObjectHashTables& HashTables, FOutputDevice& Ar, const bool bShowHashBucketCollisionInfo)
{
	int32 BucketsInUse = 0;
	int32 NumObjects = 0;
	int32 MaxGroupsInBucket = 0;
	int32 NumBucketsWithMoreThanOneGroup = 0;
	int32 LargestGroupIndex = INDEX_NONE;
	int32 LargestGroupSize = 0;

	for (int32 BucketIndex = 0; BucketIndex < HashTables.NameGroups.Buckets.Num(); ++BucketIndex)
	{
		int32 NumGroupsInBucket = 0;
		int32 NumObjectsInBucket = 0;
		for (int32 GroupIndex = HashTables.GetTaggedLinkIndex(HashTables.NameGroups.Buckets[BucketIndex]); GroupIndex != INDEX_NONE; GroupIndex = HashTables.GetTaggedLinkIndex(HashTables.GetLinks(GroupIndex).NameGroupNext))
		{
			int32 GroupSize = 0;
			for (FNameGroupIterator It(HashTables, GroupIndex); It; ++It)
			{
				++GroupSize;
			}
			if (GroupSize > LargestGroupSize)
			{
				LargestGroupSize = GroupSize;
				LargestGroupIndex = GroupIndex;
			}
			++NumGroupsInBucket;
			NumObjectsInBucket += GroupSize;
		}

		if (NumGroupsInBucket)
		{
			++BucketsInUse;
			NumObjects += NumObjectsInBucket;
			MaxGroupsInBucket = FMath::Max(MaxGroupsInBucket, NumGroupsInBucket);
			if (NumGroupsInBucket > 1)
			{
				++NumBucketsWithMoreThanOneGroup;
			}
			if (bShowHashBucketCollisionInfo)
			{
				Ar.Logf(TEXT("\tSlot %d has %d names and %d objects"), BucketIndex, NumGroupsInBucket, NumObjectsInBucket);
			}
		}
	}

	Ar.Logf(TEXT("Slots %d, slots in use %d, names %d, objects %d"), HashTables.NameGroups.Buckets.Num(), BucketsInUse, HashTables.NameGroups.NumGroups, NumObjects);
	Ar.Logf(TEXT(""));

	// Dump the first 30 objects with the most common name for inspection
	Ar.Logf(TEXT("Most common name is used by %d objects:"), LargestGroupSize);
	int32 Count = 0;
	for (FNameGroupIterator It(HashTables, LargestGroupIndex); It && Count < 30; ++It)
	{
		UObject* Object = It.GetObject();
		Ar.Logf(TEXT("\tObject is %s (%s)"), *Object->GetName(), *Object->GetFullName());
		Count++;
	}
	Ar.Logf(TEXT(""));

	Ar.Logf(TEXT("Collision Stats: Average names per slot in use (%.2f), Worst Case (%d), Number of slots with more than one name (%d/%d)"),
		BucketsInUse ? (float)HashTables.NameGroups.NumGroups / (float)BucketsInUse : 0.0f,
		MaxGroupsInBucket,
		NumBucketsWithMoreThanOneGroup,
		BucketsInUse);

	// The array of pointers to the chunks of links is shared by all hashes and is counted with the name hash
	const SIZE_T HashtableAllocatedSize = HashTables.NameGroups.Buckets.GetAllocatedSize() + HashTables.GetLinksAllocatedSize(NameHashLinkBytes) + HashTables.GetLinkChunkArrayAllocatedSize();
	Ar.Logf(TEXT("Total memory allocated for and by Object Hash: %" SIZE_T_FMT " bytes."), HashtableAllocatedSize);
}

AUTORTFM_DISABLE static void LogOuterHashStatistics(FUObjectHashTables& HashTables, FOutputDevice& Ar, const bool bShowHashBucketCollisionInfo)
{
	int32 BucketsInUse = 0;
	int32 MinCollisions = MAX_int32;
	int32 MaxCollisions = 0;
	int32 MaxBin = 0;

	for (int32 BucketIndex = 0; BucketIndex < HashTables.OuterHashBuckets.Num(); ++BucketIndex)
	{
		int32 Collisions = 0;
		for (int32 Index = HashTables.GetTaggedLinkIndex(HashTables.OuterHashBuckets[BucketIndex]); Index != INDEX_NONE; Index = HashTables.GetTaggedLinkIndex(HashTables.GetLinks(Index).OuterHashNext))
		{
			// There's one collision per object in a given bucket
			++Collisions;
		}

		if (Collisions)
		{
			++BucketsInUse;
			if (Collisions > MaxCollisions)
			{
				MaxBin = BucketIndex;
			}
			MaxCollisions = FMath::Max(Collisions, MaxCollisions);
			MinCollisions = FMath::Min(Collisions, MinCollisions);
			if (bShowHashBucketCollisionInfo)
			{
				Ar.Logf(TEXT("\tSlot %d has %d collisions"), BucketIndex, Collisions);
			}
		}
	}

	Ar.Logf(TEXT("Slots %d, slots in use %d, objects %d"), HashTables.OuterHashBuckets.Num(), BucketsInUse, HashTables.NumOuterHashEntries);
	Ar.Logf(TEXT(""));

	// Dump the first 30 objects in the worst bin for inspection
	Ar.Logf(TEXT("Worst hash bucket contains:"));
	if (HashTables.OuterHashBuckets.Num())
	{
		int32 Count = 0;
		for (int32 Index = HashTables.GetTaggedLinkIndex(HashTables.OuterHashBuckets[MaxBin]); Index != INDEX_NONE && Count < 30; Index = HashTables.GetTaggedLinkIndex(HashTables.GetLinks(Index).OuterHashNext))
		{
			UObject* Object = static_cast<UObject*>(GetHashedObject(Index));
			Ar.Logf(TEXT("\tObject is %s (%s)"), *Object->GetName(), *Object->GetFullName());
			Count++;
		}
	}
	Ar.Logf(TEXT(""));

	// Now dump how efficient the hash is
	Ar.Logf(TEXT("Collision Stats: Best Case (%d), Average Case (%.2f), Worst Case (%d)"),
		BucketsInUse ? MinCollisions : 0,
		BucketsInUse ? (float)HashTables.NumOuterHashEntries / (float)BucketsInUse : 0.0f,
		MaxCollisions);

	const SIZE_T HashtableAllocatedSize = HashTables.OuterHashBuckets.GetAllocatedSize() + HashTables.GetLinksAllocatedSize(OuterHashLinkBytes);
	Ar.Logf(TEXT("Total memory allocated for Object Outer Hash: %" SIZE_T_FMT " bytes."), HashtableAllocatedSize);
}

void LogHashStatistics(FOutputDevice& Ar, const bool bShowHashBucketCollisionInfo)
{
	Ar.Logf(TEXT("Hash efficiency statistics for the Object Hash"));
	Ar.Logf(TEXT("-------------------------------------------------"));
	Ar.Logf(TEXT(""));
	FHashTableLock HashLock(FUObjectHashTables::Get());
	LogNameHashStatistics(FUObjectHashTables::Get(), Ar, bShowHashBucketCollisionInfo);
	Ar.Logf(TEXT(""));
}

void LogHashOuterStatistics(FOutputDevice& Ar, const bool bShowHashBucketCollisionInfo)
{
	Ar.Logf(TEXT("Hash efficiency statistics for the Outer Object Hash"));
	Ar.Logf(TEXT("-------------------------------------------------"));
	Ar.Logf(TEXT(""));
	FHashTableLock HashLock(FUObjectHashTables::Get());
	LogOuterHashStatistics(FUObjectHashTables::Get(), Ar, bShowHashBucketCollisionInfo);
	Ar.Logf(TEXT(""));

	const SIZE_T HashOuterMapSize = FUObjectHashTables::Get().InnerGroups.Buckets.GetAllocatedSize() + FUObjectHashTables::Get().GetLinksAllocatedSize(InnerListLinkBytes) + FUObjectHashTables::Get().OutersWithoutIndex.GetAllocatedSize();
	Ar.Logf(TEXT("Total memory allocated for Object Outer Map: %" SIZE_T_FMT " bytes."), HashOuterMapSize);
	Ar.Logf(TEXT(""));
}

void LogHashMemoryOverheadStatistics(FOutputDevice& Ar, const EObjectMemoryOverheadOptions InOptions)
{
	Ar.Logf(TEXT("UObject Hash Tables and Maps memory overhead"));
	Ar.Logf(TEXT("-------------------------------------------------"));
	
	FUObjectHashTables& HashTables = FUObjectHashTables::Get();
	FHashTableLock HashLock(HashTables);

	const bool bShowIndividualStats = !!(InOptions & EObjectMemoryOverheadOptions::ShowIndividualStats);
	SIZE_T TotalSize = 0;
	
	{
		const SIZE_T Size = HashTables.NameGroups.Buckets.GetAllocatedSize() + HashTables.GetLinksAllocatedSize(NameHashLinkBytes) + HashTables.GetLinkChunkArrayAllocatedSize();
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UObject Hash: %" SIZE_T_FMT " bytes."), Size);
		}
		TotalSize += Size;
	}

	{
		const SIZE_T Size = HashTables.OuterHashBuckets.GetAllocatedSize() + HashTables.GetLinksAllocatedSize(OuterHashLinkBytes);
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UObject Outer Hash: %" SIZE_T_FMT " bytes."), Size);
		}
		TotalSize += Size;
	}

	{
		const SIZE_T Size = HashTables.InnerGroups.Buckets.GetAllocatedSize() + HashTables.GetLinksAllocatedSize(InnerListLinkBytes) + HashTables.OutersWithoutIndex.GetAllocatedSize();
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UObject Outer Map: %" SIZE_T_FMT " bytes."), Size);
		}
		TotalSize += Size;
	}

	{
		SIZE_T Size = HashTables.ClassToObjectListMap.GetAllocatedSize();
		for (const auto& Pair : HashTables.ClassToObjectListMap)
		{
			Size += Pair.Value.GetAllocatedSize();
		}
#if !UE_STORE_OBJECT_LIST_INTERNAL_INDEX
		Size += HashTables.GetLinksAllocatedSize(ClassListLinkBytes);
#endif
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UClass To UObject List Map: %" SIZE_T_FMT " bytes."), Size);
		}
		TotalSize += Size;
	}

	{
		SIZE_T Size = HashTables.ClassToChildListMap.GetAllocatedSize();
		for (const TPair<UClass*, TSet<UClass*> >& Pair : HashTables.ClassToChildListMap)
		{
			Size += Pair.Value.GetAllocatedSize();
		}
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UClass To Child UClass List Map: %" SIZE_T_FMT " bytes."), Size);
		}
		TotalSize += Size;
	}

	{
		SIZE_T Size = HashTables.PackageToObjectListMap.GetAllocatedSize();
		for (const TPair<UPackage*, FHashBucket>& Pair : HashTables.PackageToObjectListMap)
		{
			Size += Pair.Value.GetAllocatedSize();
		}
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UPackage To UObject List Map: %" SIZE_T_FMT " bytes."), Size);
		}
		TotalSize += Size;
	}

	{
		const SIZE_T Size = HashTables.ObjectToPackageMap.GetAllocatedSize();
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UObject To External Package Map: %" SIZE_T_FMT " bytes."), Size);
		}
		TotalSize += Size;
	}

	{
		int32 NumListeners = 0;
		const SIZE_T Size = GUObjectArray.GetDeleteListenersAllocatedSize(&NumListeners);
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UObject Delete Listeners (including annotations): %" SIZE_T_FMT " bytes. (%d listeners) "), Size, NumListeners);
		}
		TotalSize += Size;
	}

	{
		const SIZE_T Size = GUObjectArray.GetAllocatedSize();
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by UObjectArray: %" SIZE_T_FMT " bytes. (%d UObjects, %d slots used at peak, %d slots, %d bytes per slot) "), Size, GUObjectArray.GetObjectArrayNumMinusAvailable(), GUObjectArray.GetObjectArrayNum(), GUObjectArray.GetObjectArrayCapacity(), (int32)sizeof(FUObjectItem));
		}
		TotalSize += Size;
	}

	Ar.Logf(TEXT("Total memory allocated by Object hash tables and maps: %" SIZE_T_FMT " bytes(% .2f MB)."), TotalSize, (double)TotalSize / 1024.0 / 1024.0);
	
	if (!!(InOptions & EObjectMemoryOverheadOptions::IncludeReflectionData))
	{
		SIZE_T PropertiesSize = 0;
		int32 NumProperties = 0;
		SIZE_T UFieldsSize = 0;
		int32 NumUFields = 0;
		TArray<FField*> InnerFields;
		for (TObjectIterator<UField> It; It; ++It)
		{
			if (UStruct* Struct = Cast<UStruct>(*It))
			{
				for (FField* Property = Struct->ChildProperties; Property; Property = Property->Next)
				{
					NumProperties++;
					PropertiesSize += Property->GetFieldSize();
					InnerFields.Reset();
					Property->GetInnerFields(InnerFields);
					for (FField* InnerProperty : InnerFields)
					{
						NumProperties++;
						PropertiesSize += InnerProperty->GetFieldSize();
					}
				}
				UFieldsSize += Struct->Script.GetAllocatedSize();
				UFieldsSize += Struct->ScriptAndPropertyObjectReferences.GetAllocatedSize();
			}
			NumUFields++;
			UFieldsSize += It->GetClass()->GetPropertiesSize();
		}
		if (bShowIndividualStats)
		{
			Ar.Logf(TEXT("Memory used by FProperties: %" SIZE_T_FMT " bytes. (%d FProperties) "), PropertiesSize, NumProperties);
			Ar.Logf(TEXT("Memory used by UFields: %" SIZE_T_FMT " bytes. (%d UFields) "), UFieldsSize, NumUFields);
		}
		SIZE_T ReflectionDataSize = PropertiesSize + UFieldsSize;
		TotalSize += ReflectionDataSize;

		Ar.Logf(TEXT("Total memory allocated by Object reflection data: %" SIZE_T_FMT " bytes(% .2f MB)."), ReflectionDataSize, (double)ReflectionDataSize / 1024.0 / 1024.0);
		Ar.Logf(TEXT("Total memory overhead: %" SIZE_T_FMT " bytes(% .2f MB)."), TotalSize, (double)TotalSize / 1024.0 / 1024.0);
	}

	Ar.Logf(TEXT(""));
}
