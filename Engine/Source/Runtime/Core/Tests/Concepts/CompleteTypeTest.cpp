// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Concepts/CompleteType.h"

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Tests/TestHarnessAdapter.h"

#include <type_traits>

namespace UE::CompleteTypeTest::Private
{
	struct FIncomplete;

	struct FComplete
	{
		int32 X;
	};

	using FFunction = void(int32);

	// Subsumption probe.  CCompleteType is always satisfied, so the second overload is viable for
	// every class type and can only be chosen if CCompleteType<const T> subsumes CCompleteType<T>.
	// If they don't subsume, the overloads are unordered and the call is ambiguous - so this fails
	// to compile rather than failing an assertion.
	template <typename T> requires UE::CCompleteType<T>
	constexpr int32 ConstProbe() { return 1; }

	template <typename T> requires (UE::CCompleteType<const T> && std::is_class_v<T>)
	constexpr int32 ConstProbe() { return 2; }

	template <typename T> requires UE::CCompleteType<T>
	constexpr int32 ConstVolatileProbe() { return 1; }

	template <typename T> requires (UE::CCompleteType<const volatile T> && std::is_class_v<T>)
	constexpr int32 ConstVolatileProbe() { return 2; }
}

TEST_CASE_NAMED(FCoreConceptsCompleteTypeTest, "System::Core::Concepts::CompleteType", "[Core][Concepts][SmokeFilter]")
{
	using namespace UE::CompleteTypeTest::Private;

	// An incomplete type is a hard compile error by design, so only the satisfied cases can be
	// asserted here.  The unsatisfied cases are covered by the commented-out block in
	// Misc/StaticAssertCompleteType.h.

	SECTION("Complete types")
	{
		STATIC_CHECK(UE::CCompleteType<int32>);
		STATIC_CHECK(UE::CCompleteType<FComplete>);
		STATIC_CHECK(UE::CCompleteType<FString>);
		STATIC_CHECK(UE::CCompleteType<int32[3]>);

		// Zero-sized arrays are deliberately not covered here.  StaticAssertCompleteType.h handles
		// them, but MSVC rejects naming int32[0] at all (C2466), so the case can only arise through
		// deduction rather than being spelled out.  It is covered by the #if 0 block in that header.
	}

	SECTION("Types which are complete despite naming an incomplete type")
	{
		STATIC_CHECK(UE::CCompleteType<FIncomplete*>);
		STATIC_CHECK(UE::CCompleteType<FIncomplete&>);
		STATIC_CHECK(UE::CCompleteType<FIncomplete&&>);
		STATIC_CHECK(UE::CCompleteType<FIncomplete* const volatile>);
	}

	SECTION("Function and reference types")
	{
		// cv-qualification is ignored by the language for function and reference types, so the
		// concept's internal normalization must not disturb them
		STATIC_CHECK(UE::CCompleteType<FFunction>);
		STATIC_CHECK(UE::CCompleteType<FFunction&>);
		STATIC_CHECK(UE::CCompleteType<FFunction*>);
		STATIC_CHECK(UE::CCompleteType<int32&>);
		STATIC_CHECK(UE::CCompleteType<int32&&>);
		STATIC_CHECK(UE::CCompleteType<const int32&>);
	}

	SECTION("cv-qualification is transparent")
	{
		STATIC_CHECK(UE::CCompleteType<const FComplete>);
		STATIC_CHECK(UE::CCompleteType<volatile FComplete>);
		STATIC_CHECK(UE::CCompleteType<const volatile FComplete>);
		STATIC_CHECK(UE::CCompleteType<const volatile int32>);
	}

	SECTION("cv-qualification subsumes")
	{
		// CCompleteType is routed through a private impl concept as const volatile so that it
		// normalizes to a single atomic constraint regardless of the cv-qualification it is
		// invoked with.  Without this, every concept which conjoins CCompleteType would lose the
		// subsumption its own normalization is trying to establish.
		// See Concepts/ConceptDefinitionRules.md.
		STATIC_CHECK(ConstProbe<FComplete>() == 2);
		STATIC_CHECK(ConstVolatileProbe<FComplete>() == 2);
	}
}

#endif // WITH_TESTS
