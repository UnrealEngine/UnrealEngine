// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/NonNullPointer.h"
#include "UAF/Attributes/AttributeTypedSet.h"
#include "UAF/Attributes/UAFTranslationRetargetMode.h"

#define UE_API UAF_API

class UUAFAttributeSchema;

namespace UE::UAF
{
	using FPoseValueBundlePtr = TSharedPtr<class FPoseValueBundle, ESPMode::ThreadSafe>;

	class FAttributeNamedSet
	{
	public:
		using TypedSetMapType = TSortedMap<UScriptStruct*, FAttributeTypedSet*>;

		class FTypedSetIterator
		{
		public:
			[[nodiscard]] UE_FORCEINLINE_HINT explicit FTypedSetIterator(const TypedSetMapType& TypedSetMap)
				: Iterator(TypedSetMap.CreateConstIterator())
			{
			}

			UE_FORCEINLINE_HINT FTypedSetIterator& operator++()
			{
				++Iterator;
				return *this;
			}

			/** conversion to "bool" returning true if the iterator is valid. */
			[[nodiscard]] UE_FORCEINLINE_HINT explicit operator bool() const
			{
				return !!Iterator;
			}

			[[nodiscard]] UE_FORCEINLINE_HINT bool operator==(const FTypedSetIterator& Rhs) const
			{
				return Iterator == Rhs.Iterator;
			}
			[[nodiscard]] UE_FORCEINLINE_HINT bool operator!=(const FTypedSetIterator& Rhs) const
			{
				return Iterator != Rhs.Iterator;
			}

			[[nodiscard]] UE_FORCEINLINE_HINT const FAttributeTypedSet& operator*() const
			{
				return *Iterator.Value();
			}

			[[nodiscard]] UE_FORCEINLINE_HINT const FAttributeTypedSet* operator->() const
			{
				return Iterator.Value();
			}

		private:
			TypedSetMapType::TConstIterator Iterator;
		};

		// A named set is meaningless without the schema that owns it, so there is no default state
		FAttributeNamedSet() = delete;

		// Returns the schema that owns this named set
		[[nodiscard]] UE_API TNonNullPtr<const UUAFAttributeSchema> GetSchema() const;

		// Returns the name of this set, O(1)
		[[nodiscard]] UE_API FName GetName() const;

		// Returns the LOD of this set, O(1)
		[[nodiscard]] UE_API int32 GetLOD() const;

		// Returns the number of typed sets within this set, O(1)
		[[nodiscard]] UE_API int32 NumTypedSets() const;

		// Returns the number of distinct LODs in this set, O(1)
		[[nodiscard]] UE_API int32 NumLODs() const;

		// Returns whether or not this set is empty, O(1)
		[[nodiscard]] UE_API bool IsEmpty() const;

		// Returns the typed set associated with the specified type, O(logN)
		// Returns null if this named set contains no attributes of that type
		template <class AttributeType>
		[[nodiscard]] const FAttributeTypedSet* FindTypedSet() const;

		// Returns the typed set associated with the specified type, O(logN)
		// Returns null if this named set contains no attributes of that type
		[[nodiscard]] UE_API const FAttributeTypedSet* FindTypedSet(UScriptStruct* Type) const;

		// Returns this named set at the specified LOD, O(1)
		// Returns null if the LOD specified is invalid
		[[nodiscard]] UE_API const FAttributeNamedSet* AtLOD(int32 LOD) const;

		// Returns an iterator over all typed sets contained within
		[[nodiscard]] UE_FORCEINLINE_HINT FTypedSetIterator CreateTypedSetIterator() const { return FTypedSetIterator(TypedSetMap); }

		// Returns a collection of the default attribute values for this named set
		[[nodiscard]] UE_API FPoseValueBundlePtr GetDefaultAttributeValues() const;

		// Returns the per-bone translation retarget modes for this named set, indexed by the bone typed set's FAttributeSetIndex
		[[nodiscard]] UE_API TConstArrayView<EUAFTranslationRetargetMode> GetDefaultRetargetModes() const;

		// Returns whether retarget modes should be read from the source skeleton instead of the baked defaults (compatible skeleton workflow)
		[[nodiscard]] UE_API bool GetUseSourceRetargetModes() const;

	private:
		UE_NONCOPYABLE(FAttributeNamedSet);	// We disallow copy/move semantics

		FAttributeNamedSet(TNonNullPtr<UUAFAttributeSchema> InOwner, FName InName, int32 InLOD, int32 InNumLODs);

		// The name of this set
		FName Name;

		// The LOD of this named set instance
		int32 LOD;

		// The number of LODs within this named set instance
		int32 SetNumLODs;

		// The schema that owns our memory, never null
		UUAFAttributeSchema* Owner;

		// A map of attribute type to its typed set within our named set
		TypedSetMapType TypedSetMap;

		friend class ::UUAFAttributeSchema;
		friend FAttributeTypedSet;
	};

	//////////////////////////////////////////////////////////////////////////
	// Implementation

	template <class AttributeType>
	inline const FAttributeTypedSet* FAttributeNamedSet::FindTypedSet() const
	{
		return FindTypedSet(AttributeType::StaticStruct());
	}
}

#undef UE_API
