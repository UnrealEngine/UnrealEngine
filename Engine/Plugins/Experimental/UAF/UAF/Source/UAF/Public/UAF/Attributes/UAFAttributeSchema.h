// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/SortedMap.h"
#include "CoreTypes.h"
#include "Templates/NonNullPointer.h"
#include "UAF/Attributes/AttributeNamedSet.h"
#include "UAF/Attributes/AttributeTypedSet.h"
#include "UAF/Attributes/UAFTranslationRetargetMode.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "BoneIndices.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "UAFAttributeSchema.generated.h"

#define UE_API UAF_API

class USkeletalMesh;
class UAbstractSkeletonSetBinding;
class UUAFAttributeSchema;

namespace UE::UAF
{
	// Creates and bakes a new attribute schema from the specified binding.
	// Returns null if the binding isn't valid.
	// If called off the game thread the schema comes back flagged EInternalObjectFlags::Async and the caller must clear that flag otherwise it is never collected.
	[[nodiscard]] UE_API UUAFAttributeSchema* MakeAttributeSchema(TNonNullPtr<const UAbstractSkeletonSetBinding> Binding, const USkeletalMesh* SkeletalMesh);
}

// The baked attribute schema of an abstract skeleton set binding resolved for a specific skeletal mesh or skeleton.
// Owns the memory of every named and typed set it exposes.
// Schemas are baked by MakeAttributeSchema but callers should use UAbstractSkeletonSetBinding::GetOrAddAttributeSchema to cache the result.
UCLASS(MinimalAPI, Transient)
class UUAFAttributeSchema : public UObject
{
	GENERATED_BODY()

public:
	using NamedSetMapType = TSortedMap<FName, UE::UAF::FAttributeNamedSet*, FDefaultAllocator, FNameFastLess>;

	class FNamedSetIterator
	{
	public:
		[[nodiscard]] UE_FORCEINLINE_HINT explicit FNamedSetIterator(const NamedSetMapType& NamedSetMap)
			: Iterator(NamedSetMap.CreateConstIterator())
		{
		}

		UE_FORCEINLINE_HINT FNamedSetIterator& operator++()
		{
			++Iterator;
			return *this;
		}

		/** conversion to "bool" returning true if the iterator is valid. */
		[[nodiscard]] UE_FORCEINLINE_HINT explicit operator bool() const
		{
			return !!Iterator;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT bool operator==(const FNamedSetIterator& Rhs) const
		{
			return Iterator == Rhs.Iterator;
		}
		[[nodiscard]] UE_FORCEINLINE_HINT bool operator!=(const FNamedSetIterator& Rhs) const
		{
			return Iterator != Rhs.Iterator;
		}

		[[nodiscard]] UE_FORCEINLINE_HINT const UE::UAF::FAttributeNamedSet& operator*() const
		{
			return *Iterator.Value();
		}

		[[nodiscard]] UE_FORCEINLINE_HINT const UE::UAF::FAttributeNamedSet* operator->() const
		{
			return Iterator.Value();
		}

	private:
		NamedSetMapType::TConstIterator Iterator;
	};

	// Returns the number of named sets, O(1)
	[[nodiscard]] UE_API int32 NumNamedSets() const;

	// Returns the number of LODs, O(1)
	[[nodiscard]] UE_API int32 NumLODs() const;

	// Returns whether or not this schema is empty, O(1)
	[[nodiscard]] UE_API bool IsEmpty() const;

	// Returns the number of attributes of the specified type, O(1)
	// Note that some attributes might not be part of any named/typed sets
	[[nodiscard]] UE_API int32 NumAttributes(UScriptStruct* AttributeType) const;

	// Returns the named set with the specified name, O(logN)
	// Returns null if no set with that name is found
	[[nodiscard]] UE_API const UE::UAF::FAttributeNamedSet* FindNamedSet(FName SetName) const;

	// Returns an iterator over all named sets contained within
	[[nodiscard]] UE_FORCEINLINE_HINT FNamedSetIterator CreateNamedSetIterator() const { return FNamedSetIterator(NamedSetMap); }

	// Returns the attribute binding index for the specified attribute, O(N)
	// Returns an invalid index if the attribute isn't found
	[[nodiscard]] UE_API UE::UAF::FAttributeBindingIndex FindBindingIndex(FName AttributeName, UScriptStruct* AttributeType) const;

	// Returns a collection of the default attribute values for the specified named set
	[[nodiscard]] UE_API UE::UAF::FPoseValueBundlePtr GetDefaultAttributeValues(FName SetName) const;

	// Returns the per-bone translation retarget modes for the specified named set, indexed by the bone typed set's FAttributeSetIndex
	[[nodiscard]] UE_API TConstArrayView<UE::UAF::EUAFTranslationRetargetMode> GetDefaultRetargetModes(FName SetName) const;

	// Returns whether retarget modes should be read from the source skeleton instead of the baked defaults (compatible skeleton workflow)
	[[nodiscard]] UE_API bool GetUseSourceRetargetModes() const;

private:
	// Bakes the schema for the specified binding and skeletal mesh or skeleton.
	// Private because it must run exactly once on a freshly constructed instance.
	// A second call would grow the set arrays and reallocate them which will dangle existing interior pointers.
	void Init(TNonNullPtr<const UAbstractSkeletonSetBinding> Binding, const USkeletalMesh* SkeletalMesh);

	friend UUAFAttributeSchema* UE::UAF::MakeAttributeSchema(TNonNullPtr<const UAbstractSkeletonSetBinding> Binding, const USkeletalMesh* SkeletalMesh);

	// TODO: We should allocate the schema, named sets, and typed sets data contiguously in a single buffer that is
	//       owned by the schema to avoid wasted padding, multiple allocations, and reduce TLB pressure

	// A named set entry per LOD (NumSets * NumLODs)
	// Using the LOD index within the named set, we can quickly navigate to other LODs using a pointer offset
	TArray<UE::UAF::FAttributeNamedSet> NamedSets;

	// A typed set entry per type and LOD for each named set (NumSets * NumTypes * NumLODs)
	// Using the LOD index within the outer named set, we can quickly navigate to other LODs using a pointer offset
	TArray<UE::UAF::FAttributeTypedSet> TypedSets;

	// A map of set names to its named set data (at LOD 0)
	NamedSetMapType NamedSetMap;

	// A map of attribute type to a map of their name to their attribute binding index
	// Bone attribute names aren't sorted, they are in the same order as in the skeleton
	// All other attribute names are sorted by FName
	TMap<UScriptStruct*, TArray<FName>> AttributeNamesByType;

	// Any user-authored struct types can become collected so we must hold them.
	UPROPERTY()
	TArray<TObjectPtr<UScriptStruct>> ReferencedAttributeTypes;

	// Default attribute values for each named set
	TMap<FName, UE::UAF::FPoseValueBundlePtr> DefaultAttributeValuesByName;

	// Default per-bone translation retarget modes for each named set (baked from the skeleton, indexed like the bind pose)
	TMap<FName, TArray<UE::UAF::EUAFTranslationRetargetMode>> DefaultRetargetModesByName;

	// Whether the binding's skeleton defers retarget modes to the source (compatible) skeleton
	bool bUseSourceRetargetModes = false;

	// Only filled when executing with a skeletal mesh
	TMap<FSkeletonPoseBoneIndex, FMeshPoseBoneIndex> SkeletonToMeshIndicesMap;

	// The source binding asset used to create this schema
	// Note that the set binding asset may have been modified since this schema data was derived from it
	// It is generally not safe to read data from the binding after the schema has been derived
	// If you need data then it should be cached into the schema instead
	TWeakObjectPtr<const UAbstractSkeletonSetBinding> BindingAsset;
};

#undef UE_API
