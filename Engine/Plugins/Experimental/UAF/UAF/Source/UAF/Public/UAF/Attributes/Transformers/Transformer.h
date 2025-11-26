// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/Attributes/AttributeCollection.h"

#define UE_API UAF_API

namespace UE::UAF
{
	class FAttributeRuntimeRegistry;
	class FAttributeValueTransformerList;

	// A raw function pointer for all transformers (static functions)
	// Only used for storage purposes, NEVER CALL THIS!
	using FRawTransformerFunc = void(*)();

	// Attribute value transformer base type
	// All transformer types must derive from this
	struct FAttributeValueTransformer
	{
		// The name of the transformer (exposed in derived types)
		//static FName TransformerName;

		// An optional function signature of the transformer for set maps (exposed in derived types)
		//using FTransformSetMapFunc = void (*)(...);

		// An optional function signature of the transformer for name/value maps (exposed in derived types)
		//using FTransformMapFunc = void (*)(...);
	};

	// An iterator over a transformer list within the attribute runtime registry
	class FAttributeValueTransformerListIterator
	{
	public:
		[[nodiscard]] FAttributeValueTransformerListIterator(const FAttributeValueTransformerList& TransformerList, int32 StartOffset, int32 Count);

		// Increments and moves the iterator to the next transformer entry
		FAttributeValueTransformerListIterator& operator++();

		// Returns whether or not the iterator still contains values
		[[nodiscard]] explicit operator bool() const;

		// Returns the value type that the transformer operates on for the current entry
		[[nodiscard]] UScriptStruct* GetValueType() const;

		// Returns the transformer for the current entry
		[[nodiscard]] FRawTransformerFunc GetTransformerFunc() const;

	private:
		UScriptStruct* const* ValueTypePtr = nullptr;
		const FRawTransformerFunc* TransformerFuncPtr = nullptr;
		UScriptStruct* const* ValueTypeEndPtr = nullptr;
	};

	// A list of transformer specializations that operators over various value types.
	// Transformers have a base type (e.g. interpolate, sanitize) and can be specialized to operate on arbitrary
	// value types (e.g. FFloatAnimationAttribute). They can also transform two types of containers: set maps
	// and name/value maps.
	class FAttributeValueTransformerList
	{
	public:
		// Creates an empty transformer list
		UE_API FAttributeValueTransformerList();

		// Creates a transformer list for the specified transformer type
		[[nodiscard]] UE_API explicit FAttributeValueTransformerList(FName TransformerName);

		// Returns the transformer name
		[[nodiscard]] UE_API FName GetTransformerName() const;

		// Returns the number of set map transformers in this list
		[[nodiscard]] int32 NumSetMapTransformers() const { return SetMapTransformerCount; }

		// Returns the number of name/value map transformers in this list
		[[nodiscard]] int32 NumMapTransformers() const { return ValueTypes.Num() - SetMapTransformerCount; }

		// Adds a new set map transformer entry
		UE_API bool AddSetMapTransformer(UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc);

		// Adds a new name/value map transformer entry
		UE_API bool AddMapTransformer(UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc);

		// Returns an iterator over all set map transformer specializations within
		[[nodiscard]] FAttributeValueTransformerListIterator CreateSetMapTransformerIterator() const { return FAttributeValueTransformerListIterator(*this, 0, NumSetMapTransformers()); }

		// Returns an iterator over all name/value map transformer specializations within
		[[nodiscard]] FAttributeValueTransformerListIterator CreateMapTransformerIterator() const { return FAttributeValueTransformerListIterator(*this, NumSetMapTransformers(), NumMapTransformers()); }

	private:
		// The type of the transformer (e.g. interpolate, sanitize)
		FName TransformerName;

		// The number of set map transformers in this list
		int32 SetMapTransformerCount = 0;

		// List of attribute value types for which we have transformers registered (e.g. FTransformAnimationAttribute, FFloatAnimationAttribute) (sorted by container type, then by value type)
		// This list is split in two, set map transformers come first, then map transformers
		// Each sub-list is sorted by value type
		TArray<UScriptStruct*> ValueTypes;

		// List of transformer functions for each value type (sorted by container type, then by value type)
		// This list is split in two, set map transformers come first, then map transformers
		// Each sub-list is sorted by value type
		TArray<FRawTransformerFunc> Transformers;

		friend FAttributeRuntimeRegistry;
		friend FAttributeValueTransformerListIterator;
	};

	using FAttributeValueTransformerMapPtr = TSharedPtr<TMap<FName, FAttributeValueTransformerList>>;

	// An operator structure to join attribute value transformer lists and attribute collections using InnerJoin/OuterJoin/etc
	// Ensures that the predicate is called for each set map with a value type that has a corresponding transformer
	struct FAttributeValueTransformerListWithAttributeCollectionSetMapJoinOp
	{
		// Key sorting uses signed comparison, use the largest signed value regardless of pointer size
		static constexpr intptr_t WILDCARD_ATTRIBUTE_TYPE_VALUE = static_cast<intptr_t>(static_cast<uintptr_t>(~0ULL) >> 1);

		// We enable fuzzy matching by implementing its API
		bool IsMatch(FAttributeMappingKey ReferenceKey, FAttributeMappingKey TestKey) const
		{
			// Our wildcard key ensures that it is larger than all other keys meaning it will only ever be the
			// reference key if we've matched all other smaller values (all valid ones)
			if (reinterpret_cast<intptr_t>(TestKey.GetAttributeType()) == WILDCARD_ATTRIBUTE_TYPE_VALUE)
			{
				// If our test value is our wildcard value, we match if our value types match
				return ReferenceKey.GetValueType() == TestKey.GetValueType();
			}

			// Otherwise we test normally
			return ReferenceKey == TestKey;
		}

		FAttributeMappingKey GetLargestKey() const { return FAttributeMappingKey::LARGEST_VALUE; }

		// FAttributeValueTransformerListIterator entries
		FAttributeMappingKey GetKey(const FAttributeValueTransformerListIterator& It) const
		{
			// We use a wildcard entry for the attribute type within our key to ensure it is always larger than all other valid values
			return FAttributeMappingKey(reinterpret_cast<UScriptStruct*>(WILDCARD_ATTRIBUTE_TYPE_VALUE), It.GetValueType());
		}

		FRawTransformerFunc GetValue(const FAttributeValueTransformerListIterator& It) const { return It.GetTransformerFunc(); }

		// Normal FAttributeCollectionSetMapJoinOp
		FAttributeMappingKey GetKey(const FAttributeCollection::FSetMapIterator& It) const { return It.GetKey(); }
		FAttributeMappingKey GetKey(const FAttributeCollection::FConstSetMapIterator& It) const { return It.GetKey(); }

		FAttributeSetMap* GetValue(const FAttributeCollection::FSetMapIterator& It) const { return It.GetMap(); }
		const FAttributeSetMap* GetValue(const FAttributeCollection::FConstSetMapIterator& It) const { return It.GetMap(); }
	};

	// An operator structure to join attribute value transformer lists and attribute collections using InnerJoin/OuterJoin/etc
	// Ensures that the predicate is called for each set map with a value type that has a corresponding transformer
	struct FAttributeValueTransformerListWithAttributeCollectionMapJoinOp
	{
		// Key sorting uses signed comparison, use the largest signed value regardless of pointer size
		static constexpr intptr_t KEY_LARGEST_VALUE = static_cast<intptr_t>(static_cast<uintptr_t>(~0ULL) >> 1);

		UScriptStruct* GetLargestKey() const { return reinterpret_cast<UScriptStruct*>(KEY_LARGEST_VALUE); }

		// FAttributeValueTransformerListIterator entries
		UScriptStruct* GetKey(const FAttributeValueTransformerListIterator& It) const { return It.GetValueType(); }
		FRawTransformerFunc GetValue(const FAttributeValueTransformerListIterator& It) const { return It.GetTransformerFunc(); }

		// Normal FAttributeCollectionMapJoinOp
		UScriptStruct* GetKey(const FAttributeCollection::FMapIterator& It) const { return It.GetValueType(); }
		UScriptStruct* GetKey(const FAttributeCollection::FConstMapIterator& It) const { return It.GetValueType(); }

		FAttributeMap* GetValue(const FAttributeCollection::FMapIterator& It) const { return It.GetMap(); }
		const FAttributeMap* GetValue(const FAttributeCollection::FConstMapIterator& It) const { return It.GetMap(); }
	};

	//////////////////////////////////////////////////////////////////////////
	// Implementation

	inline FAttributeValueTransformerListIterator::FAttributeValueTransformerListIterator(const FAttributeValueTransformerList& TransformerList, int32 StartOffset, int32 Count)
		: ValueTypePtr(TransformerList.ValueTypes.GetData() + StartOffset)
		, TransformerFuncPtr(TransformerList.Transformers.GetData() + StartOffset)
		, ValueTypeEndPtr(ValueTypePtr + Count)
	{
	}

	inline FAttributeValueTransformerListIterator& FAttributeValueTransformerListIterator::operator++()
	{
		++ValueTypePtr;
		++TransformerFuncPtr;

		return *this;
	}

	inline FAttributeValueTransformerListIterator::operator bool() const
	{
		return ValueTypePtr < ValueTypeEndPtr;
	}

	inline UScriptStruct* FAttributeValueTransformerListIterator::GetValueType() const
	{
		return *ValueTypePtr;
	}

	inline FRawTransformerFunc FAttributeValueTransformerListIterator::GetTransformerFunc() const
	{
		return *TransformerFuncPtr;
	}
}

#undef UE_API
