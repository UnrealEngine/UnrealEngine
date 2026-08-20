// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Templates/NonNullPointer.h"
#include "UAF/Attributes/AttributeBindingIndex.h"
#include "UAF/Attributes/AttributeDescription.h"
#include "UAF/Attributes/AttributeSetIndex.h"
#include "UAF/Attributes/AttributeSetKey.h"

#define UE_API UAF_API

class UUAFAttributeSchema;

namespace UE::UAF
{
	class FAttributeNamedSet;

	class FAttributeTypedSet
	{
	public:
		UE_NONCOPYABLE(FAttributeTypedSet);	// We disallow copy/move semantics

		FAttributeTypedSet() = delete;

		// Returns the named set this typed set is part of
		[[nodiscard]] UE_API const FAttributeNamedSet& GetNamedSet() const;

		// Returns the schema that owns this typed set
		[[nodiscard]] UE_API TNonNullPtr<const UUAFAttributeSchema> GetSchema() const;

		// Returns the type of attributes held in this set, O(1)
		[[nodiscard]] UE_API UScriptStruct* GetType() const;

		// Returns the LOD of this set, O(1)
		[[nodiscard]] UE_API int32 GetLOD() const;

		// Returns the number of attributes in this set, O(1)
		[[nodiscard]] UE_API int32 Num() const;

		// Returns the number of distinct LODs in this set, O(1)
		[[nodiscard]] UE_API int32 NumLODs() const;

		// Returns whether or not this set is empty, O(1)
		[[nodiscard]] UE_API bool IsEmpty() const;

		// Returns the typed set of the same type at the specified LOD, O(1)
		// Returns null if the LOD specified is invalid
		[[nodiscard]] UE_API const FAttributeTypedSet* AtLOD(int32 LOD) const;

		// Searches for an attribute set key using an attribute name, O(logN)
		// Returns an invalid key if the attribute isn't found within the set
		[[nodiscard]] UE_API FAttributeSetKey FindKey(FName AttributeName) const;

		// Searches for an attribute name using an attribute set key, O(logN)
		// Returns None if the attribute isn't found within the set
		[[nodiscard]] UE_API FName FindName(FAttributeSetKey AttributeKey) const;

		// Searches for an attribute set index using an attribute name, O(logN)
		// Returns an invalid index if the attribute isn't found within the set
		[[nodiscard]] UE_API FAttributeSetIndex FindIndex(FName AttributeName) const;

		// Searches for an attribute set index using an attribute set key, O(logN)
		// Returns an invalid index if the attribute isn't found within the set
		[[nodiscard]] UE_API FAttributeSetIndex FindIndex(FAttributeSetKey AttributeKey) const;

		// Searches for an attribute binding index using an attribute name, O(N)
		// Returns an invalid index if the attribute isn't found within the binding
		[[nodiscard]] UE_API FAttributeBindingIndex FindBindingIndex(FName AttributeName) const;

		// Retrieve an attribute set index using an attribute binding index, O(1)
		// Returns an invalid index if the attribute isn't found within the set
		[[nodiscard]] UE_API FAttributeSetIndex GetIndex(FAttributeBindingIndex BindingIndex) const;

		// Retrieve an attribute binding index using an attribute set index, O(1)
		// Returns an invalid index if the attribute set index is invalid
		[[nodiscard]] UE_API FAttributeBindingIndex GetBindingIndex(FAttributeSetIndex AttributeIndex) const;

		// Retrieves the parent attribute index of the specified attribute, O(1)
		// Returns an invalid index if the child attribute index is invalid or the parent isn't within this set
		[[nodiscard]] UE_API FAttributeSetIndex GetParentIndex(FAttributeSetIndex AttributeIndex) const;

		// Retrieve the name of the specified attribute, O(1)
		// Returns None if the attribute set index is invalid
		[[nodiscard]] UE_API FName GetName(FAttributeSetIndex AttributeIndex) const;

		// Retrieves the set key of the specified attribute, O(1)
		// Returns an invalid set key if the attribute set index is invalid
		[[nodiscard]] UE_API FAttributeSetKey GetKey(FAttributeSetIndex AttributeIndex) const;

		// Returns whether or not the attribute set index is valid, O(1)
		[[nodiscard]] bool IsValidIndex(FAttributeSetIndex AttributeIndex) const;

	private:
		FAttributeTypedSet(FAttributeNamedSet& InNamedSet, TNonNullPtr<UScriptStruct> InType, uint8* InStreams, TConstArrayView<FAttributeDescription> InSetAttributes, TConstArrayView<FName> InBindingAttributes);

		// Our six attribute streams live back to back within the schema's blob.
		// They are ordered by descending element alignment so no interior padding is needed.
		static constexpr uint32 StreamAlignment = alignof(FAttributeSetKey);

		// Returns the bytes a typed set of this shape needs, padded so the next set's block stays aligned.
		// The schema calls this to size the blob, so it is the single source of truth for the layout above.
		[[nodiscard]] static size_t GetStreamBytes(int32 InNumAttributes, int32 InNumBindingAttributes);

		// The type that attributes in this set have, never null
		UScriptStruct* Type;

		// The named set that contains us, we reach the owning schema through it
		FAttributeNamedSet& NamedSet;

		// Sorted list of attribute names, maps a name to its attribute index
		TArrayView<TTuple<FName, uint16>> AttributeNameToIndexMap;

		// List of attributes (sorted by key)
		TArrayView<FAttributeSetKey> AttributeKeys;

		// List of attribute names (sorted by key)
		TArrayView<FName> AttributeNames;

		// List of parent attribute set indices (sorted by key)
		TArrayView<uint16> ParentAttributeIndices;

		// List of attribute binding indices (sorted by key)
		TArrayView<uint16> BindingIndices;

		// Maps each attribute binding index to an attribute set index
		TArrayView<uint16> BindingIndexToSetIndexMap;

		friend class ::UUAFAttributeSchema;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline Implementation

	inline bool FAttributeTypedSet::IsValidIndex(FAttributeSetIndex AttributeIndex) const
	{
		return AttributeIndex.GetInt() >= 0 && AttributeIndex.GetInt() < AttributeKeys.Num();
	}
}

#undef UE_API
