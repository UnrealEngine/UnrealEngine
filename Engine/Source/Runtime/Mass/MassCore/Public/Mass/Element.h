// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StaticArray.h"
#include "StructUtils/StructTypeBitSet.h"
#include "Mass/EntityElementTypes.h"

#include <type_traits>

#define UE_API MASSCORE_API

/**
 * Number of 32-bit words Mass element bitsets store inline before spilling to the heap, i.e. the number of
 * distinct element types (fragments, tags, etc.) trackable without a heap allocation is 32x this value.
 * Defaults to the generic StructUtils value. Override only via GlobalDefinitions in the target's Target.cs
 * (note this forces a unique build environment), never via a module's Build.cs nor via ProjectDefinitions -
 * the same cross-module (ODR) constraints apply as for UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE. Divergence is
 * caught at module load time in all configurations, see UE::StructUtils::ValidateBitSetAllocationSize.
 */
#ifndef UE_MASS_BITSET_ALLOCATION_SIZE
#define UE_MASS_BITSET_ALLOCATION_SIZE UE_STRUCTUTILS_BITSET_ALLOCATION_SIZE
#endif

namespace UE::Mass
{
	namespace Private
	{
		// per-translation-unit load-time check catching modules compiled with a divergent
		// UE_MASS_BITSET_ALLOCATION_SIZE, see UE::StructUtils::ValidateBitSetAllocationSize. Routed through
		// CoreUObject rather than a MassCore export since this header is also compiled by modules that consume
		// it through include paths alone, without linking MassCore.
		[[maybe_unused]] static const bool bElementBitSetAllocationSizeValidated =
			UE::StructUtils::ValidateBitSetAllocationSize(TEXT("UE_MASS_BITSET_ALLOCATION_SIZE"), UE_MASS_BITSET_ALLOCATION_SIZE);
	}

	DECLARE_STRUCTTYPEBITSET_EXPORTED_SIZED(UE_API, FElementBitSetBase, FMassElement, UE_MASS_BITSET_ALLOCATION_SIZE);

	enum class EElementType : uint8
	{
		Fragment,
		Tag,
		ChunkFragment,
		SharedFragment,
		ConstSharedFragment,
		MAX
	};

	template<typename TElementType>
	struct TElementTraits
	{};

	template<typename TBitSetType>
	struct TBitSetTraits
	{};

	struct FElementBitSet : public FElementBitSetBase
	{
		using FElementBitSetBase::FElementBitSetBase;
		using FElementBitSetBase::operator=;
		using FElementBitSetBase::HasAny;
		using FElementBitSetBase::HasAll;

		FElementBitSet(const FElementBitSetBase& OtherBitSet)
			: FElementBitSetBase(OtherBitSet)
		{
		}

		template<typename TBitSet>
		TBitSet Get() const;

		template<typename TElementType>
		bool HasAny() const;

		template<typename TElementType>
		bool HasAll() const;

		// @todo this is a temporary construct, until shared fragments get removed as a concept
		bool HasAnySharedElements() const;

		bool ContainsOnlyTagsAndFragments() const;
		FElementBitSet GetFragmentsAndTags() const;
		FElementBitSet GetSparseElements() const;
		FElementBitSet GetSharedFragments() const;

		static EElementType DetermineElementType(const TNotNull<const UStruct*> ElementType)
		{
			if (UE::Mass::IsA<FMassFragment>(ElementType))
			{
				return EElementType::Fragment;
			}
			else if (UE::Mass::IsA<FMassTag>(ElementType))
			{
				return EElementType::Tag;
			}
			else if (UE::Mass::IsA<FMassSharedFragment>(ElementType))
			{
				return EElementType::SharedFragment;
			}
			else if (UE::Mass::IsA<FMassConstSharedFragment>(ElementType))
			{
				return EElementType::ConstSharedFragment;
			}
			else if (UE::Mass::IsA<FMassChunkFragment>(ElementType))
			{
				return EElementType::ChunkFragment;
			}

			checkf(false, TEXT("%hs: Unhandled element type %s"), __FUNCTION__, *ElementType->GetName())
			return EElementType::MAX;
		}

		static UE_API void OnTypeRegistered(const TNotNull<const UStruct*> Type, int32 Index);

		/**
		 * Whether binding the given type to the given element index would agree with the index's current
		 * classification: same category, same sparseness, or an index these tables have never classified.
		 * Backs the element tracker's revival gate and the tripwires in OnTypeRegistered.
		 */
		static UE_API bool IsClassificationConsistent(const TNotNull<const UStruct*> Type, const int32 Index);

		static UE_API void OnModuleInitialized();

		static UE_API void OnModuleShutdown();

		static const FElementBitSet& GetAllFragmentsAndTags()
		{
			return AllFragmentsAndTagsBitSet;
		}

		static const FElementBitSet& GetAllSharedFragments()
		{
			return AllSharedFragmentsBitSet;
		}

		static const FElementBitSet& GetAllSparseElements()
		{
			return AllSparseElementsBitSet;
		}

	protected:
		UE_API static TStaticArray<FElementBitSetBase, static_cast<uint8>(EElementType::MAX)> ElementTypeBitArrays;
		UE_API static FElementBitSet AllSharedFragmentsBitSet;
		UE_API static FElementBitSet AllFragmentsAndTagsBitSet;
		UE_API static FElementBitSet AllSparseElementsBitSet;
		UE_API static FDelegateHandle OnTypeRegisteredDelegateHandle;

	public:
		/**
		 * Fetches FElementBitSetBase containing all known specific element types
		 */
		static FElementBitSetBase& GetTypeBitArray(const EElementType ElementType)
		{
			return ElementTypeBitArrays[static_cast<uint8>(ElementType)];
		}
	};

	template<typename TBitSet>
	inline TBitSet FElementBitSet::Get() const
	{
		return GetTypeBitArray(TBitSetTraits<TBitSet>::ElementType) & *this;
	}

	template<typename TElementType>
	bool FElementBitSet::HasAny() const
	{
		return HasAny(GetTypeBitArray(TElementTraits<TElementType>::ElementType));
	}

	template<typename TElementType>
	bool FElementBitSet::HasAll() const
	{
		return HasAll(GetTypeBitArray(TElementTraits<TElementType>::ElementType));
	}

	inline bool FElementBitSet::HasAnySharedElements() const
	{
		return FElementBitSetBase::HasAny(GetTypeBitArray(EElementType::SharedFragment)) || FElementBitSetBase::HasAny(GetTypeBitArray(EElementType::ConstSharedFragment));
	}

	inline bool FElementBitSet::ContainsOnlyTagsAndFragments() const
	{
		return GetFragmentsAndTags().IsEquivalent(*this);
	}

	inline FElementBitSet FElementBitSet::GetFragmentsAndTags() const
	{
		return (*this) & GetAllFragmentsAndTags();
	}

	inline FElementBitSet FElementBitSet::GetSparseElements() const
	{
		return (*this) & GetAllSparseElements();
	}

	inline FElementBitSet FElementBitSet::GetSharedFragments() const
	{
		return (*this) & GetAllSharedFragments();
	}

	//-----------------------------------------------------------------------------
	// Helpers to avoid redundant operations when dealing with specialized element bitsets
	//-----------------------------------------------------------------------------
	/** @return whether BitSet indicates only shared fragment types (both const and mutable) */
	inline bool DoesContainOnlySharedFragments(const FElementBitSet& BitSet)
	{
		return FElementBitSet::GetAllSharedFragments().HasAll(BitSet);
	}

	/** @return whether shared fragment type information stored by both bitsets is equivalent */
	inline bool DoContainEquivalentSharedFragments(const FElementBitSet& BitSetA, const FElementBitSet& BitSetB)
	{
		return BitSetA.IsEquivalentFiltered(BitSetB, FElementBitSet::GetAllSharedFragments());
	}


	#define DECLARE_NEWTYPEBITSET(ContainerTypeName, BaseType, ElementTypeEnumValue) struct ContainerTypeName : public FElementBitSetBase \
	{ \
		using FElementType = BaseType; \
		using FElementBitSetBase::FElementBitSetBase; \
		using FElementBitSetBase::operator=; \
		ContainerTypeName(const FElementBitSetBase& OtherBitSet) \
			: FElementBitSetBase(OtherBitSet) \
		{} \
		template<typename T> \
		static const FElementBitSetBase& GetTypeBitSet() \
		{ \
			static_assert(std::is_base_of_v<BaseType, std::remove_reference_t<T>>, \
				"Type does not match the expected element type for this bitset."); \
			return FElementBitSetBase::GetTypeBitSet<T>(); \
		} \
	}; \
	template<> struct TElementTraits<BaseType> \
	{ \
		static constexpr EElementType ElementType = ElementTypeEnumValue; \
	}; \
	template<> struct TBitSetTraits<ContainerTypeName> \
	{ \
		static constexpr EElementType ElementType = ElementTypeEnumValue; \
	}


	DECLARE_NEWTYPEBITSET(FFragmentBitSet, FMassFragment, EElementType::Fragment);
	DECLARE_NEWTYPEBITSET(FTagBitSet, FMassTag, EElementType::Tag);
	DECLARE_NEWTYPEBITSET(FChunkFragmentBitSet, FMassChunkFragment, EElementType::ChunkFragment);
	DECLARE_NEWTYPEBITSET(FSharedFragmentBitSet, FMassSharedFragment, EElementType::SharedFragment);
	DECLARE_NEWTYPEBITSET(FConstSharedFragmentBitSet, FMassConstSharedFragment, EElementType::ConstSharedFragment);

	#undef DECLARE_NEWTYPEBITSET

	/**
	 * Registers the module-unload participant that, at the TypeInvalidation stage, dead-marks every tracked element
	 * type defined by an unloading package, quarantining its element-bitset index so a later type at the recycled
	 * address cannot inherit it and a reload of the module revives it.
	 * Process-wide and process-lifetime.
	 * A no-op once a registration has succeeded, re-attempted after a rejected one.
	 * Registered by FElementBitSet::OnModuleInitialized - element indices are minted from module load onwards, well
	 * before any type manager runs - and never released: every ShutdownModule of a merged-library unmount runs
	 * before the removal broadcast that drives the sweep.
	 * The type manager's built-in-type registration is the backstop for hosts where FElementBitSet::OnModuleInitialized
	 * never runs.
	 * On that path FElementBitSet's classification bookkeeping is not subscribed, and stays empty.
	 */
	UE_API void RegisterElementTypeUnloadParticipant();

	struct FModuleUnloadContext;

	/**
	 * Builds the set of tracked element types affected by the given unload event.
	 * Indices are resolved inside the tracker's locked enumeration, which visits quarantined entries.
	 * Lookups made against the result afterwards are lock-free, so like every Mass type lookup they rely on no concurrent registration.
	 * Quarantined entries are included: a same-type registration hands the quarantined index back to later compositions.
	 * IsAffected's package-name backstop keeps the result correct when the event's affected sets are incomplete.
	 * Not callable from a tracker listener callback - the enumeration refuses to run there.
	 * @return bitset of the dying element types' tracker indices, empty when the event touches no tracked element type.
	 */
	UE_API FElementBitSet GatherUnloadingElementTypes(const FModuleUnloadContext& Context);
} // namespace UE::Mass

using FMassElementBitSet = UE::Mass::FElementBitSet;
using FMassFragmentBitSet = UE::Mass::FFragmentBitSet;
using FMassTagBitSet = UE::Mass::FTagBitSet;
using FMassChunkFragmentBitSet = UE::Mass::FChunkFragmentBitSet;
using FMassSharedFragmentBitSet = UE::Mass::FSharedFragmentBitSet;
using FMassConstSharedFragmentBitSet = UE::Mass::FConstSharedFragmentBitSet;

#undef UE_API
