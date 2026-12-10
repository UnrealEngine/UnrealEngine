// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Concepts/Constructible.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/UniquePtr.h"
#include "Tests/TestHarnessAdapter.h"

#include <type_traits>

namespace UE::ConstructibleTest::Private
{
	struct FAggregate
	{
		int32 X;
	};

	struct FUserDefined
	{
		FUserDefined();
		explicit FUserDefined(int32);
		FUserDefined(int32, float);
		FUserDefined(const FUserDefined&);
		~FUserDefined();
	};

	struct FNoDefaultConstructor
	{
		explicit FNoDefaultConstructor(int32);
	};

	struct FMoveOnly
	{
		FMoveOnly();
		FMoveOnly(FMoveOnly&&);
		FMoveOnly(const FMoveOnly&) = delete;
	};

	struct FPolymorphic
	{
		FPolymorphic();
		explicit FPolymorphic(int32);
		virtual ~FPolymorphic();
	};

	struct FReferenceMember
	{
		int32& Ref;
	};

	struct FPrivateDefaultConstructor
	{
	private:
		FPrivateDefaultConstructor();
	};

	struct FDeletedDestructor
	{
		FDeletedDestructor();
		~FDeletedDestructor() = delete;
	};

	// Subsumption probes.  The second overload of each pair is constrained by the cv-qualified form
	// of the concept plus an extra conjunct, so it is only more constrained than the first if the
	// two forms of the concept normalize to the same atomic constraints.  If they don't subsume,
	// the overloads are unordered and the call is ambiguous - so these fail to compile rather than
	// failing an assertion.
	template <typename T> requires UE::CConstructible<T, int32>
	constexpr int32 ConstProbe() { return 1; }

	template <typename T> requires (UE::CConstructible<const T, int32> && std::is_class_v<T>)
	constexpr int32 ConstProbe() { return 2; }

	template <typename T> requires UE::CConstructible<T, int32>
	constexpr int32 VolatileProbe() { return 1; }

	template <typename T> requires (UE::CConstructible<volatile T, int32> && std::is_class_v<T>)
	constexpr int32 VolatileProbe() { return 2; }

	template <typename T> requires UE::CConstructible<T, int32>
	constexpr int32 ConstVolatileProbe() { return 1; }

	template <typename T> requires (UE::CConstructible<const volatile T, int32> && std::is_class_v<T>)
	constexpr int32 ConstVolatileProbe() { return 2; }
}

TEST_CASE_NAMED(FCoreConceptsConstructibleTest, "System::Core::Concepts::Constructible", "[Core][Concepts][SmokeFilter]")
{
	using namespace UE::ConstructibleTest::Private;

	SECTION("Default construction")
	{
		STATIC_CHECK(UE::CConstructible<int32>);
		STATIC_CHECK(UE::CConstructible<float>);
		STATIC_CHECK(UE::CConstructible<void*>);
		STATIC_CHECK(UE::CConstructible<FAggregate>);
		STATIC_CHECK(UE::CConstructible<FUserDefined>);
		STATIC_CHECK(UE::CConstructible<FMoveOnly>);
		STATIC_CHECK(UE::CConstructible<FPolymorphic>);
		STATIC_CHECK(UE::CConstructible<FString>);
		STATIC_CHECK(UE::CConstructible<TArray<int32>>);
		STATIC_CHECK(UE::CConstructible<TUniquePtr<int32>>);

		STATIC_CHECK_FALSE(UE::CConstructible<FNoDefaultConstructor>);
		STATIC_CHECK_FALSE(UE::CConstructible<FReferenceMember>);
		STATIC_CHECK_FALSE(UE::CConstructible<FPrivateDefaultConstructor>);

		// A type must be destructible to be constructible
		STATIC_CHECK_FALSE(UE::CConstructible<FDeletedDestructor>);
	}

	SECTION("Single-argument construction")
	{
		STATIC_CHECK(UE::CConstructible<int32, int32>);
		STATIC_CHECK(UE::CConstructible<int32, double>);
		STATIC_CHECK(UE::CConstructible<FUserDefined, int32>);
		STATIC_CHECK(UE::CConstructible<FUserDefined, const FUserDefined&>);
		STATIC_CHECK(UE::CConstructible<FNoDefaultConstructor, int32>);
		STATIC_CHECK(UE::CConstructible<FString, const TCHAR*>);
		STATIC_CHECK(UE::CConstructible<FPolymorphic, int32>);

		STATIC_CHECK_FALSE(UE::CConstructible<int32, void*>);
		STATIC_CHECK_FALSE(UE::CConstructible<FUserDefined, const TCHAR*>);
		STATIC_CHECK_FALSE(UE::CConstructible<FString, int32>);

		// Explicit constructors count, because the concept models direct-initialization
		STATIC_CHECK(UE::CConstructible<FNoDefaultConstructor, const FNoDefaultConstructor&>);
	}

	SECTION("Multiple-argument construction")
	{
		STATIC_CHECK(UE::CConstructible<FUserDefined, int32, float>);

		STATIC_CHECK_FALSE(UE::CConstructible<FUserDefined, int32, float, int32>);
		STATIC_CHECK_FALSE(UE::CConstructible<FAggregate, int32, int32>);
	}

	SECTION("Move-only types")
	{
		STATIC_CHECK(UE::CConstructible<FMoveOnly, FMoveOnly&&>);
		STATIC_CHECK(UE::CConstructible<FMoveOnly, FMoveOnly>);
		STATIC_CHECK(UE::CConstructible<TUniquePtr<int32>, TUniquePtr<int32>&&>);

		STATIC_CHECK_FALSE(UE::CConstructible<FMoveOnly, const FMoveOnly&>);
		STATIC_CHECK_FALSE(UE::CConstructible<FMoveOnly, FMoveOnly&>);
		STATIC_CHECK_FALSE(UE::CConstructible<TUniquePtr<int32>, const TUniquePtr<int32>&>);
	}

	SECTION("Pointer and reference types")
	{
		STATIC_CHECK(UE::CConstructible<int32*>);
		STATIC_CHECK(UE::CConstructible<int32*, int32*>);
		STATIC_CHECK(UE::CConstructible<const int32*, int32*>);
		STATIC_CHECK(UE::CConstructible<int32&, int32&>);
		STATIC_CHECK(UE::CConstructible<const int32&, int32>);
		STATIC_CHECK(UE::CConstructible<int32&&, int32>);

		STATIC_CHECK_FALSE(UE::CConstructible<int32*, const int32*>);
		STATIC_CHECK_FALSE(UE::CConstructible<int32&>);
		STATIC_CHECK_FALSE(UE::CConstructible<int32&, int32>);
		STATIC_CHECK_FALSE(UE::CConstructible<int32&&, int32&>);
	}

	SECTION("Array types")
	{
		STATIC_CHECK(UE::CConstructible<int32[3]>);
		STATIC_CHECK(UE::CConstructible<FUserDefined[3]>);

		// Constructing an array from initializers for its elements is deliberately not covered
		// here.  Clang implements C++20 parenthesized aggregate initialization for arrays (P0960)
		// and reports true, MSVC does not and reports false, so the result isn't portable.

		// Arrays are not constructible from other arrays, and cannot be default-constructed
		// if the element type cannot be
		STATIC_CHECK_FALSE(UE::CConstructible<int32[3], int32[3]>);
		STATIC_CHECK_FALSE(UE::CConstructible<FNoDefaultConstructor[3]>);
	}

	SECTION("Target cv-qualification is transparent")
	{
		// The concept routes the type through an impl concept as const volatile, so cv-qualifying
		// the target must not change the answer.  Constructors and destructors may be invoked for
		// cv-qualified objects, so this holds even for class types with non-volatile constructors.
		STATIC_CHECK(UE::CConstructible<const FUserDefined>);
		STATIC_CHECK(UE::CConstructible<volatile FUserDefined>);
		STATIC_CHECK(UE::CConstructible<const volatile FUserDefined>);

		STATIC_CHECK(UE::CConstructible<const FUserDefined, int32>);
		STATIC_CHECK(UE::CConstructible<volatile FUserDefined, int32>);
		STATIC_CHECK(UE::CConstructible<const volatile FUserDefined, int32>);

		STATIC_CHECK(UE::CConstructible<const int32>);
		STATIC_CHECK(UE::CConstructible<volatile int32, int32>);
		STATIC_CHECK(UE::CConstructible<const volatile int32, int32>);

		STATIC_CHECK_FALSE(UE::CConstructible<const FNoDefaultConstructor>);
		STATIC_CHECK_FALSE(UE::CConstructible<volatile FNoDefaultConstructor>);
		STATIC_CHECK_FALSE(UE::CConstructible<const volatile FNoDefaultConstructor>);
	}

	SECTION("Target cv-qualification subsumes")
	{
		// Value-equality above is not enough - the cv-qualified forms must also normalize to the
		// same atomic constraints, so that overloads constrained on them can be partially ordered.
		// See Concepts/ConceptDefinitionRules.md.
		STATIC_CHECK(ConstProbe<FUserDefined>() == 2);
		STATIC_CHECK(VolatileProbe<FUserDefined>() == 2);
		STATIC_CHECK(ConstVolatileProbe<FUserDefined>() == 2);
	}
}

#endif // WITH_TESTS
