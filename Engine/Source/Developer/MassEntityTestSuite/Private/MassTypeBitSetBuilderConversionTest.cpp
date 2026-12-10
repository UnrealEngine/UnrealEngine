// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MassEntityTestTypes.h"
#include "Mass/TypeBitSetBuilder.h"
#include "Mass/BitSetRegistry.h"

#include <type_traits>

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::BitSetBuilder
{
	using namespace UE::Mass;

	struct FConversionReturnsReference : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FFragmentBitRegistry BitRegistry;
			FMassFragmentBitSet_WIP Storage;
			FFragmentBitSetBuilder Builder = BitRegistry.MakeBuilder(Storage);

			FMassFragmentBitSet_WIP& Converted = Builder;
			AITEST_TRUE("The conversion operator hands out the container the builder wraps, not a copy", &Converted == &Storage);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FConversionReturnsReference, "System.Mass.BitSetBuilder.ConversionReturnsReference");

	// The deleted half of FBitSetFactory's conversion pair is only reachable through a compile error, so these
	// assertions are the only place either half is checked for the qualification it is supposed to have.
	static_assert(std::is_convertible_v<FFragmentBitSetFactory&, FMassFragmentBitSet_WIP&>
		, "A named factory must still convert to the bitset it owns.");
	static_assert(!std::is_convertible_v<FFragmentBitSetFactory&&, FMassFragmentBitSet_WIP&>
		, "Converting a factory rvalue must not compile: the resulting reference would outlive the factory's storage.");

	// A factory's builder base is bound to the factory's own storage, so the factory must not be copied, moved or sliced from an rvalue.
	static_assert(!std::is_copy_constructible_v<FFragmentBitSetFactory> && !std::is_move_constructible_v<FFragmentBitSetFactory>
		, "A copied or moved factory's builder base would stay bound to the source factory's storage.");
	static_assert(!std::is_copy_assignable_v<FFragmentBitSetFactory> && !std::is_move_assignable_v<FFragmentBitSetFactory>
		, "Implicit move assignment would empty both factories; copy assignment is deleted for consistency with the other special members.");
	static_assert(!std::is_constructible_v<FFragmentBitSetBuilder, FFragmentBitSetFactory&&>
		, "A builder sliced from a factory rvalue would stay bound to the dying factory's storage.");
	static_assert(std::is_constructible_v<FFragmentBitSetBuilder, FFragmentBitSetFactory&>
		, "A builder sliced from a named factory must still compile.");

	struct FFactoryConversionAliasesOwnStorage : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			FFragmentBitRegistry BitRegistry;
			FFragmentBitSetFactory Factory = BitRegistry.MakeBuilder();

			const FMassFragmentBitSet_WIP& Converted = Factory;
			const FMassFragmentBitSet_WIP Snapshot = Converted;

			Factory.Add<FTestFragment_Int>();
			AITEST_NOT_EQUAL("The reference a named factory converts to reflects later mutations through the factory"
				, Snapshot, Converted);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FFactoryConversionAliasesOwnStorage, "System.Mass.BitSetBuilder.FactoryConversionAliasesOwnStorage");

	// This test is the only call site that instantiates the static GetTypeIndex overload.
	struct FStaticGetTypeIndexInstantiates : FEntityTestBase
	{
		virtual bool InstantTest() override
		{
			const int32 TypeIndex = FFragmentBitSetBuilder::GetTypeIndex(FFragmentBitRegistry::GetStructTracker()
				, TNotNull<const UScriptStruct*>(FTestFragment_Int::StaticStruct()));
			AITEST_NOT_EQUAL("The static GetTypeIndex overload yields a valid index", TypeIndex, (int32)INDEX_NONE);
			AITEST_EQUAL("The static GetTypeIndex overload returns the same index as the cached lookup"
				, TypeIndex, FFragmentBitSetBuilder::GetTypeIndex<FTestFragment_Int>());

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FStaticGetTypeIndexInstantiates, "System.Mass.BitSetBuilder.StaticGetTypeIndexInstantiates");
} // UE::Mass::Test::BitSetBuilder

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
