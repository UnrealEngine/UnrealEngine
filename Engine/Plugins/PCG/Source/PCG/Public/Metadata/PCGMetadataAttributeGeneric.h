// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGMetadataContainerTypes.h"
#include "Metadata/PCGMetadataCommon.h"
#include "PCGModule.h"

#include "Helpers/PCGMetadataHelpers.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/PCGMetadataAttributeTraits.h"

#include "Containers/StaticArray.h"
#include "Misc/TVariant.h"
#include "StructUtils/PropertyBag.h"

struct FPCGAttributeDefaultValue;
class FPCGMetadataAttributeGeneric;

namespace PCG::Private
{
	void CopyArray(const FArrayProperty* InProperty, void* DestPtr, const void* SrcPtr, int32 Count);
	
	template <typename T>
	struct TIsStaticArray : std::false_type {};
	
	template <typename T, uint32 ...Extra>
    struct TIsStaticArray<TStaticArray<T, Extra...>> : std::true_type {};
	
	template <typename Container>
	concept CIsArrayLike = 
		TIsTArray_V<Container> 
		|| TIsTArrayView_V<Container>
		|| TIsStaticArray<Container>::value;

	template <typename LhsType, typename RhsType>
	concept CIsComparable = requires(const LhsType& Lhs, const RhsType& Rhs)
	{
		{ Lhs == Rhs } -> UE::CSameAs<bool>;
	};

	/** Magic number for AddValues to know if we need to write to the DefaultValue or not. */
	constexpr int32 ExistingIndexForDefaultValue = -2;
}

struct FPCGAttributeProperty
{
public:
	PCG_API FPCGAttributeProperty(const FPCGMetadataAttributeDesc& InAttributeDesc);
	PCG_API ~FPCGAttributeProperty();

	PCG_API void Copy(void* DestPtr, const void* SrcPtr, int32 Count = 1);
	PCG_API bool IsValid() const;

private:
	friend FPCGMetadataAttributeGeneric;
	friend FPCGAttributeDefaultValue;

	/** Unsafe method that will apply pointer arithmetic to get to the element in the array at the specified index. */
	const void* GetPtrInArray(const void* InArrayStart, int32 Index) const;

	TUniquePtr<FArrayProperty> Property;
	size_t InnerElementCachedSize = 0;
	bool bCompressData = false;
	bool bIsPlainOldData = false;
};

// Simple wrapper around a raw pointer to hold the default value to mimic how it was stored in the typed attributes
struct FPCGAttributeDefaultValue
{
	FPCGAttributeDefaultValue() = default;
	PCG_API ~FPCGAttributeDefaultValue();
	
	// Since this is an internal struct and attributes are never copied with constructor/assignment, just delete the copy/move
	UE_NONCOPYABLE(FPCGAttributeDefaultValue);

	PCG_API void Init(TSharedPtr<FPCGAttributeProperty> InUnderlyingProperty);
	PCG_API void CopyFrom(const void* SrcData);
	
	void* GetRawPtr() { return Memory; }
	const void* GetRawPtr() const { return Memory; };
	bool IsValid() const { return Memory != nullptr; }

private:
	void Destroy();
	
	TSharedPtr<FPCGAttributeProperty> UnderlyingProperty;
	void* Memory = nullptr;
};

class FPCGMetadataAttributeGeneric : public FPCGMetadataAttributeBase
{
public:
	PCG_API ~FPCGMetadataAttributeGeneric();

	PCG_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const override;
	PCG_API void AddReferencedObjects(FReferenceCollector& Collector);

	virtual bool IsGeneric() const override { return true; }
	
	/** Returns true if the attribute is not a container (Array/Set/Map). */
	PCG_API bool IsSingleValue() const;

	/** Returns true if the attribute is an array. */
	PCG_API bool IsArray() const;

	/** Returns true if the attribute is a set. */
	PCG_API bool IsSet() const;

	/** Returns true if the attribute is a map. */
	PCG_API bool IsMap() const;

	const FPCGMetadataAttributeDesc& GetAttributeDesc() const { return CachedDesc; }

	template <typename T>
	bool IsOfType() const
	{
		return PCG::Private::IsEquivalentDesc<T>(CachedDesc);
	}

	PCG_API virtual PCGMetadataValueKey GetValueKeyOffsetForChild() const override;

	PCG_API virtual void Serialize(FPCGMetadataDomain* InMetadata, FArchive& InArchive) override;

	/**
	 * GetValues section
	 * Templated code to support all container types.
	 * If the provided output container does not match the underlying type, it will fail.
	 * It is also mandatory that the number of value keys and output container num match.
	 * 
	 * Supported types are:
	 * - Single types that are valid for metadata
	 * - Pointers to single types that are valid for metadata
	 * - Typed ConstArrayViews for arrays
	 * - PCG::TScriptSetWrapper<T> for set, wrapper that can be manipulated like a set
	 * - PCG::TScriptMapWrapper<T> for map, wrapper that can be manipulated like a map
	 */
	template <typename T> requires (!std::is_pointer_v<T>)
	void GetValues(TArrayView<const PCGMetadataValueKey> ValueKeys, TArrayView<T> OutValues) const
	{
		if (ValueKeys.IsEmpty())
		{
			return;
		}

		if (!IsOfType<T>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on GetValues"));
			return;
		}
		
		if (!ensure(ValueKeys.Num() == OutValues.Num()))
		{
			return;
		}
		
		GetValues_Internal(ValueKeys, FOutValues{TInPlaceType<FOutValuesByValue>{}, OutValues.GetData()});
	}

	template <typename T>
	void GetValues(TArrayView<const PCGMetadataValueKey> ValueKeys, TArrayView<const T*> OutValues) const
	{
		if (ValueKeys.IsEmpty())
		{
			return;
		}

		if (!IsOfType<T>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on GetValues"));
			return;
		}
		
		if (!ensure(ValueKeys.Num() == OutValues.Num()))
		{
			return;
		}
		
		// We need to type erase the pointers, but to be fully C++ compliant about aliasing rules we can't reinterpret_cast. So make a copy of the pointers.
		TArray<const void*, TInlineAllocator<256>> Temp;
		Temp.SetNumUninitialized(OutValues.Num());
		GetValues_Internal(ValueKeys, FOutValues{ TInPlaceType<FOutValuesByPtr>{}, Temp });
		for (int32 i = 0; i < OutValues.Num(); ++i)
		{
			OutValues[i] = static_cast<const T*>(Temp[i]);
		}
	}
	
	template <typename T> 
	void GetValues(TArrayView<const PCGMetadataValueKey> ValueKeys, TArrayView<TConstArrayView<T>> OutValues) const
	{
		if (ValueKeys.IsEmpty())
		{
			return;
		}

		if (!IsOfType<TArray<T>>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on GetValues"));
			return;
		}
		
		if (!ensure(ValueKeys.Num() == OutValues.Num()))
		{
			return;
		}
		
		TArray<TTuple<const void*, int32>, TInlineAllocator<256>> Temp;
		Temp.SetNumUninitialized(OutValues.Num());
		GetValues_Internal(ValueKeys, FOutValues{TInPlaceType<FOutValuesAsArray>{}, Temp});
		for (int32 i = 0; i < OutValues.Num(); ++i)
		{
			OutValues[i] = MakeConstArrayView<T>(static_cast<const T*>(Temp[i].Get<0>()), Temp[i].Get<1>());
		}
	}
	
	// To support sets
	template <typename T> 
	void GetValues(TArrayView<const PCGMetadataValueKey> ValueKeys, TArrayView<PCG::TScriptSetWrapper<T>> OutValues) const
	{
		if (ValueKeys.IsEmpty())
		{
			return;
		}

		if (!IsOfType<TSet<T>>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on GetValues"));
			return;
		}
		
		if (!ensure(ValueKeys.Num() == OutValues.Num()))
		{
			return;
		}
		
		TArray<FScriptSetHelper*, TInlineAllocator<256>> Temp;
		Temp.Reserve(OutValues.Num());
		for (PCG::TScriptSetWrapper<T>& Value : OutValues)
		{
			Temp.Add(&Value.Helper);
		}
		GetValues_Internal(ValueKeys, FOutValues{TInPlaceType<FOutValuesAsSet>{}, Temp});
	}
	
	// To support maps
	template <typename KeyType, typename ValueType> 
	void GetValues(TArrayView<const PCGMetadataValueKey> ValueKeys, TArrayView<PCG::TScriptMapWrapper<KeyType, ValueType>> OutValues) const
	{
		if (ValueKeys.IsEmpty())
		{
			return;
		}

		if (!IsOfType<TMap<KeyType, ValueType>>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on GetValues"));
			return;
		}
		
		if (!ensure(ValueKeys.Num() == OutValues.Num()))
		{
			return;
		}
		
		TArray<FScriptMapHelper*, TInlineAllocator<256>> Temp;
		Temp.Reserve(OutValues.Num());
		for (PCG::TScriptMapWrapper<KeyType, ValueType>& Value : OutValues)
		{
			Temp.Add(&Value.Helper);
		}
		GetValues_Internal(ValueKeys, FOutValues{TInPlaceType<FOutValuesAsMap>{}, Temp});
	}
	
	////////////// End GetValues Section
	
	// Fill the OutValues using the array of entry keys.
	// cf. GetValues for more info on supported types.
	template <typename T>
	void GetValuesFromItemKeys(TConstArrayView<PCGMetadataEntryKey> EntryKeys, TArrayView<T> OutValues) const
	{
		GetValuesFromItemKeys(PCGValueRangeHelpers::MakeConstValueRange(EntryKeys), OutValues);
	}
	
	// Fill the OutValues using the range of entry keys.
	// cf. GetValues for more info on supported types.
	template <typename T>
	void GetValuesFromItemKeys(TConstPCGValueRange<PCGMetadataEntryKey> EntryKeys, TArrayView<T> OutValues) const
	{
		if (EntryKeys.IsEmpty() || !ensure(EntryKeys.Num() == OutValues.Num()))
		{
			return;
		}

		TArray<PCGMetadataValueKey> ValueKeys;
		GetValueKeys(EntryKeys, ValueKeys);
		GetValues(ValueKeys, OutValues);
	}

	template <typename T>
	T GetValueFromItemKey(const PCGMetadataEntryKey InEntryKey) const
	{
		T OutValue{};
		GetValuesFromItemKeys(MakeArrayView(&InEntryKey, 1), MakeArrayView(&OutValue, 1));
		return OutValue;
	}

	// Override the default value for this attribute.
	// Will fail if the type mismatch.
	template <typename T>
	void SetDefaultValue(const T& Value)
	{
		if (TOptional<FScriptArrayHelper> Helper = MakeArrayHelper(); Helper.IsSet())
		{
			check(DefaultValue.IsValid());
			AddValues(MakeArrayView(&Value, 1), /*ExistingIndex=*/PCG::Private::ExistingIndexForDefaultValue);
		}
	}

	template <typename T>
	void SetValue(const PCGMetadataEntryKey InEntryKey, const T& InValue)
	{
		SetValuesFromValueKeys(MakeArrayView(&InEntryKey, 1), AddValues<T>({InValue}));
	}

	template <typename T>
	void SetValues(TArrayView<const PCGMetadataEntryKey * const> ItemKeys, TArrayView<const T> InValues)
	{
		SetValuesFromValueKeys(ItemKeys, AddValues(InValues));
	}

	template <typename T>
	void SetValues(TArrayView<const PCGMetadataEntryKey> ItemKeys, TArrayView<const T> InValues)
	{
		SetValuesFromValueKeys(ItemKeys, AddValues(InValues));
	}
	
	template <typename T>
	void SetValues(TConstPCGValueRange<PCGMetadataEntryKey> ItemKeys, TArrayView<const T> InValues)
	{
		SetValuesFromValueKeys(ItemKeys, AddValues(InValues));
	}
	
	template <typename T>
	void SetValues(TPCGValueRange<PCGMetadataEntryKey> ItemKeys, TArrayView<const T> InValues)
	{
		SetValuesFromValueKeys(PCGValueRangeHelpers::MakeConstValueRange(ItemKeys), AddValues(InValues));
	}

	// Special version to write on pre-allocated data if we do not compress, in order to be able to write in concurrency.
	template <typename T>
	void SetValues_TryLockless(TArrayView<PCGMetadataEntryKey*> ItemKeys, const TArrayView<const T>& InValues, int32 StartIndex)
	{
		if (InValues.IsEmpty())
		{
			return;
		}

		if (UnderlyingProperty->bCompressData)
		{
			SetValues(ItemKeys, InValues);
		}
		else
		{
			check(StartIndex != INDEX_NONE && Values.IsValidIndex(StartIndex + InValues.Num() - 1));
			
			// Since values are already preallocated, we can take advantage of the AddValues with existing index.
			AddValues(InValues, StartIndex, /*bLockless=*/true);
		}
	}

	// Copy values from SrcPtr to the attribute. Property must match the attribute property, and the SrcPtr is expected to be
	// reinterpreted as the property type. The ItemKey can be the invalid entry key to set the default value.
	PCG_API void SetValueFromProperty(PCGMetadataEntryKey ItemKey, const void* SrcPtr, const FProperty* Property);
	
	PCG_API int32 PreallocateValues(TArrayView<PCGMetadataEntryKey*> EntryKeys, bool bLockless);
	
	PCG_API void Prepare(int32 Count);

	// @todo_pcg: Temporary for debug. Build a struct that will contain the value at the entry key.
	PCG_API FInstancedPropertyBag BuildStructForDebug(PCGMetadataEntryKey EntryKey) const;

	// Utility function to get the pointer to a value using a value key. Return nullptr if invalid. Advanced function, use at your own risk.
	PCG_API const void* GetReadAddressForValueKey_Unsafe(const PCGMetadataValueKey InValueKey) const;

	// Utility function to get the pointer to a value using an entry key. Return nullptr if invalid. Advanced function, use at your own risk.
	PCG_API const void* GetReadAddressFromEntryKey_Unsafe(const PCGMetadataEntryKey InEntryKey) const;

protected:
	/** Attributes can't be created individually, they need to be created through a Metadata Domain. */
	friend FPCGMetadataDomain;

	// New attribute with no parent, name is contained in the InAttributeDesc.
	PCG_API FPCGMetadataAttributeGeneric(const FPCGMetadataAttributeDesc& InAttributeDesc, FPCGMetadataDomain* InMetadata, bool bInAllowsInterpolation);

	// New attribute with an existing parent, can override the name.
	PCG_API FPCGMetadataAttributeGeneric(TNotNull<const FPCGMetadataAttributeGeneric*> InParent, FPCGMetadataDomain* InMetadata, bool bInAllowsInterpolation, TOptional<FName> InName = {});

	// For deprecation purposes of the typed attributes
	PCG_API FPCGMetadataAttributeGeneric(const FPCGMetadataAttributeDesc& InAttributeDesc, const FPCGMetadataAttributeGeneric* InParent, FPCGMetadataDomain* InMetadata, bool bInAllowsInterpolation);

	// For deserialization purposes
	FPCGMetadataAttributeGeneric() = default;

	// Allocate the values (without initialization if it can) and return the first index of that new memory space.
	// Return INDEX_NONE if it didn't work.
	PCG_API int32 AllocateValues_Unsafe(int32 Count);

	// Used to make an array helper of the local FScriptArray.
	// Optional, since the attribute can be ill-formed, so the user should always check if it is set before
	// using it.
	PCG_API TOptional<FScriptArrayHelper> MakeArrayHelper() const;
	
	/**
	 * GetValues implementation section
	 * GetValues_Internal is working on a Variant that will type erase the underlying output container
	 * in order to reduce template code size.
	 */
	struct FOutValuesByValue
	{
		void* OutValues;
	};
	
	struct FOutValuesByPtr
	{
		TArrayView<const void*> OutValues;
	};
	
	struct FOutValuesAsArray
	{
		TArrayView<TTuple<const void*, int32>> OutValues;
	};
	
	struct FOutValuesAsSet
	{
		TArrayView<FScriptSetHelper*> OutValues;
	};
	
	struct FOutValuesAsMap
	{
		TArrayView<FScriptMapHelper*> OutValues;
	};
	
	using FOutValues = TVariant<FOutValuesByValue, FOutValuesByPtr, FOutValuesAsArray, FOutValuesAsSet, FOutValuesAsMap>;
	
	void GetValues_Internal(const TArrayView<const PCGMetadataValueKey> ValueKeys, FOutValues OutValues) const
	{
		// Bitset with all unretrieved values. If we have any unretrieved value, we will ask the parent for those.
		TBitArray<> UnretrievedValues(true, ValueKeys.Num());
		
		return GetValues_Internal(ValueKeys, MoveTemp(OutValues), UnretrievedValues);
	}

	/**
	 * AddValues section
	 * Values will be dispatched to a type erased variant to reduce template code size
	 * Variant contains all supported containers: Values/Array/Set/Map
	 * 
	 * Note that to support setting the default value (and potentially write on existing values if it
	 * was preallocated), all AddValues have an extra parameter `ExistingIndex` that will indicate if allocation
	 * is necessary or not. This is a very niche feature, and it is expected that everything is already allocated
	 * or it will crash. There is also an option for lockless, if we expect to be able to write without any lock.
	 */
	struct FInValuesByValue
	{
		const void* InValues;
		int32 Count;
	};

	struct FInValuesByValueSubset
	{
		const void* InValues;
		TArray<int32> Indices;
	};

	struct FInValuesAsArray
	{
		TArrayView<TTuple<const void*, int32>> InValues;
	};

	struct FInValuesAsSet
	{
		TArrayView<TArray<const void*>> InValues;
	};

	struct FInValuesAsMap
	{
		TArrayView<TArray<TPair<const void*, const void*>>> InValues;
	};

	using FInValues = TVariant<FInValuesByValue, FInValuesAsArray, FInValuesAsSet, FInValuesAsMap, FInValuesByValueSubset>;

	/**
	 * Basic version that will accept all single values (as an array view).
	 */
	template <typename T>
	TArray<PCGMetadataValueKey> AddValues(TArrayView<const T> InValues, int32 ExistingIndex = INDEX_NONE, bool bLockless = false)
	{
		if (InValues.IsEmpty())
		{
			return {};
		}

		if (!IsOfType<T>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on AddValues"));
			return {};
		}

		// For compressed data, we need to analyze which values actually need to be added. If existing index is not none, ignore it.
		// Need the concept for Equals, since `AddUnique` require the operator '==` to be defined.
		if constexpr (PCG::Private::CIsComparable<T, T>)
		{
			if (UnderlyingProperty->bCompressData && ExistingIndex == INDEX_NONE)
			{
				// Since we're getting raw values here, we might have duplicates
				// so we should aim to remove duplicates here so we preserve our 'compress data' idea, otherwise it will break other foundational blocks (e.g. partition)
				TArray<T, TInlineAllocator<256>> UniqueValues;

				// Initially, fill with mapping to unique values so we can remap them at the end if needed
				TArray<PCGMetadataValueKey> FoundValueKeys;
				FoundValueKeys.Reserve(InValues.Num());

				for (int ValueIndex = 0; ValueIndex < InValues.Num(); ++ValueIndex)
				{
					FoundValueKeys.Emplace(UniqueValues.AddUnique(InValues[ValueIndex]));
				}

				return AddCompressedValues(FInValuesByValue{UniqueValues.GetData(), UniqueValues.Num()}, FoundValueKeys);
			}
		}

		return AddValues_Internal(FInValues{TInPlaceType<FInValuesByValue>{}, InValues.GetData(), InValues.Num()}, InValues.Num(), ExistingIndex, bLockless);
	}
	
	/**
	 * Version that accept anything that is array like, like `TArray<T>`, `TArrayView<T>`, `TStaticArray<T, 5>`, `TArray<T, TInlineAllocator<5>>`, etc...
	 */
	template <typename ArrayContainer> requires (PCG::Private::CIsArrayLike<ArrayContainer>)
	TArray<PCGMetadataValueKey> AddValues(TConstArrayView<ArrayContainer> InValues, int32 ExistingIndex = INDEX_NONE, bool bLockless = false)
	{
		if (InValues.IsEmpty())
		{
			return {};
		}

		using T = typename ArrayContainer::ElementType;
		if (!IsOfType<TArray<T>>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on AddValues"));
			return {};
		}
		
		TArray<TTuple<const void*, int32>, TInlineAllocator<256>> InValuesTuple;
		InValuesTuple.Reserve(InValues.Num());
		Algo::Transform(InValues, InValuesTuple, [](const auto& Item) { return TTuple<const void*, int32>{Item.GetData(), Item.Num()}; });
		return AddValues_Internal(FInValues{TInPlaceType<FInValuesAsArray>{}, InValuesTuple}, InValues.Num(), ExistingIndex, bLockless);
	}

	/**
	 * Version that accepts Sets
	 */
	template <typename T, typename ...Extra>
	TArray<PCGMetadataValueKey> AddValues(TConstArrayView<TSet<T, Extra...>> InValues, int32 ExistingIndex = INDEX_NONE, bool bLockless = false)
	{
		if (InValues.IsEmpty())
		{
			return {};
		}

		if (!IsOfType<TSet<T>>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on AddValues"));
			return {};
		}
		
		TArray<TArray<const void*>, TInlineAllocator<256>> InSetValues;
		InSetValues.Reserve(InValues.Num());
		Algo::Transform(InValues, InSetValues, [](const auto& Item) -> TArray<const void*>
			{
				TArray<const void*> SetValues;
				SetValues.Reserve(Item.Num());
				Algo::Transform(Item, SetValues, [](const T& Value) -> const T* { return &Value;});
				return SetValues;
			});
		return AddValues_Internal(FInValues{TInPlaceType<FInValuesAsSet>{}, InSetValues}, InValues.Num(), ExistingIndex, bLockless);
	}
	
	/**
	 * Version that accepts Maps
	 */
	template <typename KeyType, typename ValueType, typename ...Extra>
	TArray<PCGMetadataValueKey> AddValues(TConstArrayView<TMap<KeyType, ValueType, Extra...>> InValues, int32 ExistingIndex = INDEX_NONE, bool bLockless = false)
	{
		if (InValues.IsEmpty())
		{
			return {};
		}

		if (!IsOfType<TMap<KeyType, ValueType>>())
		{
			// @todo_pcg Better logging
			UE_LOG(LogPCG, Error, TEXT("Type mismatch on AddValues"));
			return {};
		}
		
		TArray<TArray<TPair<const void*, const void*>>, TInlineAllocator<256>> InMapValues;
		InMapValues.Reserve(InValues.Num());
		Algo::Transform(InValues, InMapValues, [](const auto& Item) -> TArray<TPair<const void*, const void*>>
			{
				TArray<TPair<const void*, const void*>> MapValues;
				MapValues.Reserve(Item.Num());
				Algo::Transform(Item, MapValues, [](const auto& It) -> TPair<const void*, const void*> { return {&It.Key, &It.Value};});
				return MapValues;
			});
		return AddValues_Internal(FInValues{TInPlaceType<FInValuesAsMap>{}, InMapValues}, InValues.Num(), ExistingIndex, bLockless);
	}
	
	// Internal implementation that will do the dispatch using the typed erased variant.
	PCG_API TArray<PCGMetadataValueKey> AddValues_Internal(FInValues InValues, int32 Count, int32 ExistingIndex = INDEX_NONE, bool bLockless = false);

	// Internal implementation for compressed data
	PCG_API TArray<PCGMetadataValueKey> AddCompressedValues(FInValuesByValue InUniqueValues, TArray<PCGMetadataValueKey>& FoundValueKeys);

	/** 
	 * Find all the value keys associated to InValues for compressed data. Return true if all the values were found.
	 */
	PCG_API bool FindValues(TArray<PCGMetadataValueKey>& OutValueKeys, const FInValuesByValue& InValues) const;

	/** 
	 * Find all the value keys associated to InValues for compressed data. Return true if all the values were found. Preallocated version.
	 */
	PCG_API bool FindValues(TArrayView<PCGMetadataValueKey> OutValueKeys, const FInValuesByValue& InValues) const;

	template <typename T>
	void InitForDeprecation(TConstArrayView<T> InValues, const T& InDefaultValue)
	{
		CachedDesc.Name = Name;

		if (TOptional<FScriptArrayHelper> Helper = MakeArrayHelper(); ensure(Helper))
		{
			Helper->EmptyValues(InValues.Num());
			SetDefaultValue<T>(InDefaultValue);

			if (!InValues.IsEmpty())
			{
				AddValues<T>(InValues);
			}
			
			ValueKeyOffset = GetParent() ? GetParent()->GetValueKeyOffsetForChild() : 0;
		}
	}

	using FCopyFunctor = TFunction<void(void* /*DestData*/, const void* /*SrcData*/, const int32 /*Count*/)>;
	PCG_API void CopyInternal(FPCGMetadataAttributeGeneric* NewAttribute, bool bKeepParent, bool bCopyEntries = true, bool bCopyValues = true, FCopyFunctor CopyFunctor = {}) const;

private:
	void Init();
	
	PCG_API void GetValues_Internal(const TArrayView<const PCGMetadataValueKey> ValueKeys, FOutValues OutValues, TBitArray<>& UnretrievedValues) const;
	void FindValuesInternal(const FInValuesByValue& InValues, TArrayView<PCGMetadataValueKey> ValueKeys, int& ValueKeysSet, bool bIsRoot) const;

public:
	PCG_API virtual void Flatten() override;
	PCG_API virtual void FlattenAndCompress(const TArrayView<const PCGMetadataEntryKey>& InEntryKeysToKeep) override;
	PCG_API virtual void Reset() override;
	PCG_API virtual FPCGMetadataAttributeBase* Copy(FName NewName, FPCGMetadataDomain* InMetadata, bool bKeepParent, bool bCopyEntries = true, bool bCopyValues = true) const override;

	UE_DEPRECATED(5.6, "Use the version with FPCGMetadataDomain")
	PCG_API virtual FPCGMetadataAttributeBase* Copy(FName NewName, UPCGMetadata* InMetadata, bool bKeepParent, bool bCopyEntries = true, bool bCopyValues = true) const override;

	PCG_API virtual FPCGMetadataAttributeBase* CopyToAnotherType(int16 Type) const override;
	PCG_API virtual void SetValue(PCGMetadataEntryKey ItemKey, const FPCGMetadataAttributeBase* InAttribute, PCGMetadataEntryKey InEntryKey) override;
	PCG_API virtual void SetZeroValue(PCGMetadataEntryKey ItemKey) override;
	PCG_API virtual void AccumulateValue(PCGMetadataEntryKey ItemKey, const FPCGMetadataAttributeBase* InAttributeA, PCGMetadataEntryKey InEntryKeyA, float Weight) override;
	PCG_API virtual void SetWeightedValue(PCGMetadataEntryKey ItemKey, const FPCGMetadataAttributeBase* InAttribute, const TArrayView<const TPair<PCGMetadataEntryKey, float>>& InWeightedKeys) override;
	PCG_API virtual void SetValue(PCGMetadataEntryKey ItemKey, const FPCGMetadataAttributeBase* InAttributeA, PCGMetadataEntryKey InEntryKeyA, const FPCGMetadataAttributeBase* InAttributeB, PCGMetadataEntryKey InEntryKeyB, EPCGMetadataOp Op) override;
	PCG_API virtual bool IsEqualToDefaultValue(PCGMetadataValueKey ValueKey) const override;
	PCG_API virtual void SetDefaultValueToFirstEntry() override;
	PCG_API virtual bool UsesValueKeys() const override;
	PCG_API virtual bool AreValuesEqualForEntryKeys(PCGMetadataEntryKey EntryKey1, PCGMetadataEntryKey EntryKey2) const override;
	PCG_API virtual bool AreValuesEqual(PCGMetadataValueKey ValueKey1, PCGMetadataValueKey ValueKey2) const override;

private:
	FPCGMetadataAttributeDesc CachedDesc;
	TSharedPtr<FPCGAttributeProperty> UnderlyingProperty;
	FScriptArray Values;
	FPCGAttributeDefaultValue DefaultValue;

	mutable PCG::FSharedLock ValueLock;
	PCGMetadataValueKey ValueKeyOffset = 0;
};
