// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "StructUtils/StructUtilsTypes.h"
#include "Mass/TypeBitSetBuilder.h"
#include "Mass/EntityElementTypes.h"
#include "MassCoreConcepts.h"
#include <type_traits>

#define UE_API MASSCORE_API

/** Specialization of TTypeBitSetTraits for FMassTag */
template <>
struct TTypeBitSetTraits<FMassTag> final
{
	/** Compile-time check to ensure that TTestedType is a valid Mass Tag */
	template<typename TTestedType>
	static constexpr bool IsValidType = UE::Mass::CTag<TTestedType>;

	/** Indicates that a base type is required for inheritance checks */
	static constexpr bool RequiresBaseType = true;
};

/** Specialization of TTypeBitSetTraits for FMassFragment */
template <>
struct TTypeBitSetTraits<FMassFragment> final
{
	/** Compile-time check to ensure that TTestedType is a valid Mass Fragment */
	template<typename TTestedType>
	static constexpr bool IsValidType = UE::Mass::CFragment<TTestedType>;

	/** Indicates that a base type is required for inheritance checks */
	static constexpr bool RequiresBaseType = true;
};

namespace UE::Mass
{
	namespace Private
	{
		/**
		 * Template class for registering and managing bitsets for Mass types (e.g., Fragments and Tags).
		 * Provides functionality to create builders for constructing bitsets, and serves as the
		 * struct-tracker provider for those builders: it owns a single, process-wide FStructTracker for
		 * the domain T (see GetStructTracker), which tracks the types registered through it. Keeping one
		 * tracker per domain is what lets the builder cache type->index lookups in a function-local static.
		 *
		 * @param T the base Mass type (e.g., FMassFragment or FMassTag).
		 * @param TUStructType the Unreal Engine struct type, default is UScriptStruct.
		 */
		template<typename T, typename TUStructType = UScriptStruct>
		struct TBitTypeRegistry
		{
			/**
			 * Alias for the bitset builder specific to the type T.
			 * TBitTypeRegistry is its own struct-tracker provider (see GetStructTracker): the builder pulls the
			 * single per-domain FStructTracker from it, which is what lets the builder cache GetTypeIndex<T>().
			 */
			using FBitSetBuilder = TTypeBitSetBuilder<TBitTypeRegistry, T, TUStructType, /*bTestInheritanceAtRuntime=*/TTypeBitSetTraits<T>::RequiresBaseType>;

			/** The type representing the runtime-used bitset. Const by design. */
			using FBitSet = typename FBitSetBuilder::FConstBitSet;

			/**
			 * Holds FBitSetFactory's bitset storage as a base class, so its lifetime begins before the
			 * FBitSetBuilder base whose constructor binds a reference to it.
			 * The stored object is non-const, unlike the FBitSet alias, since the builder mutates it.
			 */
			struct FBitSetStorage
			{
				/** The bitset instance being built */
				std::remove_const_t<FBitSet> BitSetInstance;
			};

			/**
			 * Factory type for creating and initializing bitsets.
			 * Inherits from FBitSetBuilder to provide building capabilities.
			 * Use this type when you want to build a bitset from scratch (i.e. when you
			 * don't have a FBitSet instance you want to modify).
			 */
			struct FBitSetFactory : private FBitSetStorage, FBitSetBuilder
			{
				/**
				 * Constructor that initializes the builder with a new bitset instance.
				 * @param InStructTracker the struct tracker to use for managing types.
				 */
				FBitSetFactory(FStructTracker& InStructTracker)
					: FBitSetBuilder(InStructTracker, FBitSetStorage::BitSetInstance)
				{
				}

				// Implicit copy and move construction would leave the FBitSetBuilder base bound to the source factory's storage,
				// and implicit move assignment would empty both factories.
				// MakeBuilder() still initializes a factory through guaranteed copy elision.
				UE_NONCOPYABLE(FBitSetFactory);

				/**
				 * Hides FBitSetBuilder's conversion operator so FBitSetFactory converts through its own storage.
				 * The returned reference aliases that storage: it lives only as long as the factory and reflects later mutations through it.
				 * Converting a factory rvalue does not compile: a reference into the temporary would dangle,
				 * and the deleted operator FBitSet&() const && also rejects by-value copies from an rvalue.
				 * A temporary factory bound to a const or rvalue factory or builder reference parameter is an lvalue inside the callee
				 * and converts there; that reference dies with the temporary.
				 */
				operator FBitSet&() const &
				{
					return FBitSetStorage::BitSetInstance;
				}

				operator FBitSet&() const && = delete;
			};

			/**
			 * Returns the single, process-wide FStructTracker for this domain. Defined out of line per domain
			 * (see MassBitSetRegistry.cpp) so there is exactly one tracker per domain - the invariant that makes
			 * the builder's cached GetTypeIndex<T>() correct.
			 */
			static FStructTracker& GetStructTracker();

			/**
			 * Creates a bitset builder for an existing bitset.
			 * @param BitSet the bitset instance to modify
			 * @return A new FBitSetBuilder instance
			 */
			[[nodiscard]] inline FBitSetBuilder MakeBuilder(FBitSet& BitSet) const
			{
				return FBitSetBuilder(GetStructTracker(), BitSet);
			}

			/**
			 * Guards against binding a temporary (e.g. a value-returning operator's result): the returned builder
			 * stores a reference to BitSet, which would dangle at the end of the full expression.
			 */
			FBitSetBuilder MakeBuilder(FBitSet&& BitSet) const = delete;

			/**
			 * Creates a factory for building new bitsets, essentially a FBitSetBuilder-BitSet combo.
			 * @return A new FBitSetFactory instance.
			 */
			[[nodiscard]] inline FBitSetFactory MakeBuilder() const
			{
				return FBitSetFactory(GetStructTracker());
			}

			/**
			 * Registers a type with the struct tracker.
			 * @param Type the UScriptStruct representing the type to register.
			 * @return The index assigned to the registered type.
			 */
			inline int32 RegisterType(TNotNull<const UScriptStruct*> Type) const
			{
				return GetStructTracker().Register(Type);
			}

			/**
			 * Template method to register a type with the struct tracker.
			 * @param TType the type to register.
			 * @return The index assigned to the registered type.
			 */
			template<typename TType>
			inline int32 RegisterType() const
			{
				return RegisterType(TType::StaticStruct());
			}

			/**
			 * Specialized struct tracker for bitsets, disabling serialization.
			 * Inherits from FStructTracker.
			 */
			struct FBitSetStructTracker : public FStructTracker
			{
				/**
				 * Constructor that initializes the base type and optional type validation function.
				 * @param InBaseType the base UStruct type.
				 * @param InTypeValidation Optional function for type validation.
				 */
				FBitSetStructTracker(const UStruct* InBaseType, const FTypeValidation& InTypeValidation = FTypeValidation())
					: FStructTracker(InBaseType, InTypeValidation)
				{
					// Disable serialization, temporarily, until serialization is implemented for the new bitset type
					bIsSerializable = false;
				}
			};
		};
	} // namespace Private

	/** Alias for the fragment bit registry */
	using FFragmentBitRegistry = Private::TBitTypeRegistry<FMassFragment>;
	/** Alias for the fragment bitset builder */
	using FFragmentBitSetBuilder = FFragmentBitRegistry::FBitSetBuilder;
	/** Alias for a read-only fragment bitset builder */
	using FFragmentBitSetReader = const FFragmentBitSetBuilder;
	/** Alias for the fragment bitset factory */
	using FFragmentBitSetFactory = FFragmentBitRegistry::FBitSetFactory;

	/** Alias for the tag bit registry */
	using FTagBitRegistry = Private::TBitTypeRegistry<FMassTag>;
	/** Alias for the tag bitset builder */
	using FTagBitSetBuilder = FTagBitRegistry::FBitSetBuilder;
	/** Alias for a read-only tag bitset builder */
	using FTagBitSetReader = const FTagBitSetBuilder;
	/** Alias for the tag bitset factory */
	using FTagBitSetFactory = FTagBitRegistry::FBitSetFactory;

	/** The per-domain struct trackers are defined out of line in MassBitSetRegistry.cpp. */
	template<>
	UE_API FStructTracker& FFragmentBitRegistry::GetStructTracker();

	template<>
	UE_API FStructTracker& FTagBitRegistry::GetStructTracker();

} // namespace UE::Mass

using FMassFragmentBitSet_WIP = UE::Mass::FFragmentBitRegistry::FBitSet;
using FMassTagBitSet_WIP = UE::Mass::FTagBitRegistry::FBitSet;

#undef UE_API
