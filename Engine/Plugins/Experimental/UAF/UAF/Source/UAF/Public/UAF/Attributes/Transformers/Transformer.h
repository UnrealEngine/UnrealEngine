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

		// The function signature of the transformed (exposed in derived types)
		//using FTransformFunc = void (*)(...);
	};

	// An iterator over a transformer list within the attribute runtime registry
	class FAttributeValueTransformerListIterator
	{
	public:
		[[nodiscard]] FAttributeValueTransformerListIterator(const FAttributeValueTransformerList& TransformerList);

		// Increments and moves the iterator to the next transformer entry
		FAttributeValueTransformerListIterator& operator++();

		// Returns whether or not the iterator still contains values
		[[nodiscard]] explicit operator bool() const;

		// Returns the value type that the transformer operates on for the current entry
		[[nodiscard]] UScriptStruct* GetValueType() const;

		// Returns the transformer for the current entry
		[[nodiscard]] FRawTransformerFunc GetTransformerFunc() const;

	private:
		// Iterator over our value types
		TArray<UScriptStruct*>::TConstIterator ValueTypesIt;

		// Iterator over our transformer instances
		TArray<FRawTransformerFunc>::TConstIterator TransformerFuncIt;
	};

	// A list of transformer specializations that operators over various value types
	// Transformers have a base type (e.g. interpolate, sanitize) and can be specialized to operate on arbitrary
	// value types (e.g. FFloatAnimationAttribute)
	class FAttributeValueTransformerList
	{
	public:
		// Creates an empty transformer list
		UE_API FAttributeValueTransformerList();

		// Creates a transformer list for the specified transformer type
		[[nodiscard]] UE_API explicit FAttributeValueTransformerList(FName TransformerName);

		// Adds a new transformer entry
		UE_API bool AddTransformer(UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc);

		// Returns an iterator over all transformer specializations within
		[[nodiscard]] FAttributeValueTransformerListIterator CreateTransformerIterator() const { return FAttributeValueTransformerListIterator(*this); }

	private:
		// The type of the transformer (e.g. interpolate, sanitize)
		FName TransformerName;

		// List of attribute value types for which we have transformers registered (e.g. FTransformAnimationAttribute, FFloatAnimationAttribute) (sorted by value)
		TArray<UScriptStruct*> ValueTypes;

		// List of transformer functions for each value type (sorted by value type)
		TArray<FRawTransformerFunc> Transformers;

		friend FAttributeRuntimeRegistry;
		friend FAttributeValueTransformerListIterator;
	};

	using FAttributeValueTransformerMapPtr = TSharedPtr<TMap<FName, FAttributeValueTransformerList>>;

	// An operator structure to join attribute value transformer lists and attribute collections using InnerJoin/OuterJoin/etc
	// Ensures that the predicate is called for each set map with a value type that has a corresponding transformer
	struct FAttributeValueTransformerListWithAttributeCollectionJoinOp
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
		FAttributeMappingKey GetKey(const FAttributeCollection::TSetMapIterator& It) const { return It.GetKey(); }
		FAttributeMappingKey GetKey(const FAttributeCollection::TConstSetMapIterator& It) const { return It.GetKey(); }

		FAttributeSetMap* GetValue(const FAttributeCollection::TSetMapIterator& It) const { return It.GetMap(); }
		const FAttributeSetMap* GetValue(const FAttributeCollection::TConstSetMapIterator& It) const { return It.GetMap(); }
	};

	//////////////////////////////////////////////////////////////////////////
	// Implementation

	inline FAttributeValueTransformerListIterator::FAttributeValueTransformerListIterator(const FAttributeValueTransformerList& TransformerList)
		: ValueTypesIt(TransformerList.ValueTypes.CreateConstIterator())
		, TransformerFuncIt(TransformerList.Transformers.CreateConstIterator())
	{
	}

	inline FAttributeValueTransformerListIterator& FAttributeValueTransformerListIterator::operator++()
	{
		++ValueTypesIt;
		++TransformerFuncIt;

		return *this;
	}

	inline FAttributeValueTransformerListIterator::operator bool() const
	{
		return (bool)ValueTypesIt;
	}

	inline UScriptStruct* FAttributeValueTransformerListIterator::GetValueType() const
	{
		return *ValueTypesIt;
	}

	inline FRawTransformerFunc FAttributeValueTransformerListIterator::GetTransformerFunc() const
	{
		return *TransformerFuncIt;
	}
}

#undef UE_API
