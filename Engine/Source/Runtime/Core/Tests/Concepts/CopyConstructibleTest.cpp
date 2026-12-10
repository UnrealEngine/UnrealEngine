// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Concepts/CopyConstructible.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/UniquePtr.h"
#include "Tests/TestHarnessAdapter.h"

#include <type_traits>

namespace UE::CopyConstructibleTest::Private
{
	struct FAggregate
	{
		int32 X;
	};

	struct FUserDefined
	{
		FUserDefined();
		FUserDefined(const FUserDefined&);
		~FUserDefined();
	};

	struct FMoveOnly
	{
		FMoveOnly();
		FMoveOnly(FMoveOnly&&);
		FMoveOnly(const FMoveOnly&) = delete;
	};

	struct FDeletedCopy
	{
		FDeletedCopy();
		FDeletedCopy(const FDeletedCopy&) = delete;
	};

	struct FPrivateCopy
	{
		FPrivateCopy();

	private:
		FPrivateCopy(const FPrivateCopy&);
	};

	struct FPolymorphic
	{
		FPolymorphic();
		FPolymorphic(const FPolymorphic&);
		virtual ~FPolymorphic();
	};

	struct FMoveOnlyMember
	{
		FMoveOnly Member;
	};

	// A copy constructor which only accepts a non-const lvalue still makes the type copy-constructible
	// from a mutable lvalue, but not from a const one - so the concept must report false.
	struct FNonConstCopy
	{
		FNonConstCopy();
		FNonConstCopy(FNonConstCopy&);
	};

	// Subsumption probe.  The second overload is only more constrained than the first if
	// CCopyConstructible<const T> and CCopyConstructible<T> normalize to the same atomic
	// constraints.  If they don't subsume, the call is ambiguous and this fails to compile.
	// Only const is probed, because volatile deliberately is not normalized away.
	template <typename T> requires UE::CCopyConstructible<T>
	constexpr int32 ConstProbe() { return 1; }

	template <typename T> requires (UE::CCopyConstructible<const T> && std::is_class_v<T>)
	constexpr int32 ConstProbe() { return 2; }
}

TEST_CASE_NAMED(FCoreConceptsCopyConstructibleTest, "System::Core::Concepts::CopyConstructible", "[Core][Concepts][SmokeFilter]")
{
	using namespace UE::CopyConstructibleTest::Private;

	SECTION("Fundamental and pointer types")
	{
		STATIC_CHECK(UE::CCopyConstructible<int32>);
		STATIC_CHECK(UE::CCopyConstructible<float>);
		STATIC_CHECK(UE::CCopyConstructible<int32*>);
		STATIC_CHECK(UE::CCopyConstructible<const int32*>);
	}

	SECTION("Class types")
	{
		STATIC_CHECK(UE::CCopyConstructible<FAggregate>);
		STATIC_CHECK(UE::CCopyConstructible<FUserDefined>);
		STATIC_CHECK(UE::CCopyConstructible<FPolymorphic>);
		STATIC_CHECK(UE::CCopyConstructible<FString>);
		STATIC_CHECK(UE::CCopyConstructible<TArray<int32>>);

		STATIC_CHECK_FALSE(UE::CCopyConstructible<FMoveOnly>);
		STATIC_CHECK_FALSE(UE::CCopyConstructible<FDeletedCopy>);
		STATIC_CHECK_FALSE(UE::CCopyConstructible<FPrivateCopy>);
		STATIC_CHECK_FALSE(UE::CCopyConstructible<TUniquePtr<int32>>);

		// TArray's copy constructor is declared unconditionally rather than being constrained on
		// the element type, so the concept reports true even though copying it would fail to
		// compile.  This is a property of TArray, not of the concept.
		STATIC_CHECK(UE::CCopyConstructible<TArray<TUniquePtr<int32>>>);

		// A move-only member suppresses the implicit copy constructor
		STATIC_CHECK_FALSE(UE::CCopyConstructible<FMoveOnlyMember>);

		// Copying is defined as construction from a const lvalue, so a non-const copy
		// constructor does not satisfy the concept
		STATIC_CHECK_FALSE(UE::CCopyConstructible<FNonConstCopy>);
	}

	SECTION("Reference types")
	{
		// References are always copy-constructible, even to a non-copyable referent
		STATIC_CHECK(UE::CCopyConstructible<int32&>);
		STATIC_CHECK(UE::CCopyConstructible<const int32&>);
		STATIC_CHECK(UE::CCopyConstructible<FMoveOnly&>);
	}

	SECTION("Array types")
	{
		STATIC_CHECK_FALSE(UE::CCopyConstructible<int32[3]>);
		STATIC_CHECK_FALSE(UE::CCopyConstructible<FUserDefined[3]>);
	}

	SECTION("Const-qualification is transparent")
	{
		// The concept routes the type through an impl concept as const, so const-qualifying
		// the type must not change the answer.
		STATIC_CHECK(UE::CCopyConstructible<const int32>);
		STATIC_CHECK(UE::CCopyConstructible<const FUserDefined>);
		STATIC_CHECK(UE::CCopyConstructible<const FString>);

		STATIC_CHECK_FALSE(UE::CCopyConstructible<const FMoveOnly>);
		STATIC_CHECK_FALSE(UE::CCopyConstructible<const TUniquePtr<int32>>);
	}

	SECTION("Volatile class types are not copy-constructible")
	{
		// Deliberate: volatile is not added by the concept, because copy constructors aren't
		// volatile-qualified, so a volatile class type genuinely cannot be copied.
		STATIC_CHECK_FALSE(UE::CCopyConstructible<volatile FUserDefined>);
		STATIC_CHECK_FALSE(UE::CCopyConstructible<const volatile FUserDefined>);
		STATIC_CHECK_FALSE(UE::CCopyConstructible<volatile FString>);

		// Scalars are unaffected
		STATIC_CHECK(UE::CCopyConstructible<volatile int32>);
		STATIC_CHECK(UE::CCopyConstructible<const volatile int32>);
	}

	SECTION("Const-qualification subsumes")
	{
		// See Concepts/ConceptDefinitionRules.md.  There is deliberately no volatile equivalent
		// of this check, because CCopyConstructible is not volatile-transparent.
		STATIC_CHECK(ConstProbe<FUserDefined>() == 2);
	}
}

#endif // WITH_TESTS
