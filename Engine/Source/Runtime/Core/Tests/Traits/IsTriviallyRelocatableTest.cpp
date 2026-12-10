// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Traits/IsTriviallyRelocatable.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Templates/Atomic.h"
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::IsTriviallyRelocatableTest::Private
{
	struct FTrivial
	{
		int32 X;
	};

	struct FImmovable
	{
		FImmovable();
		FImmovable(const FImmovable&) = delete;
		FImmovable(FImmovable&&) = delete;
	};

	struct FDeclaredNotRelocatable
	{
	};

	struct FDerivedFromNotRelocatable : FDeclaredNotRelocatable
	{
	};
}

template <>
struct TIsTriviallyRelocatable<UE::IsTriviallyRelocatableTest::Private::FDeclaredNotRelocatable>
{
	static inline constexpr bool Value = false;
};

TEST_CASE_NAMED(FCoreTraitsIsTriviallyRelocatableTest, "System::Core::Traits::IsTriviallyRelocatable", "[Core][Traits][SmokeFilter]")
{
	using namespace UE::IsTriviallyRelocatableTest::Private;

	SECTION("The trait defaults to true")
	{
		STATIC_CHECK(TIsTriviallyRelocatable_V<int32>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<int32*>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<FTrivial>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<FString>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<TArray<int32>>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<TUniquePtr<int32>>);

		// UE assumes every type is trivially relocatable unless it says otherwise, so a type which cannot be
		// moved at all is still reported as relocatable.  Types which are genuinely address-sensitive have to
		// declare themselves, which is what the rest of these cases exercise.
		STATIC_CHECK(TIsTriviallyRelocatable_V<FImmovable>);
	}

	SECTION("The variable template agrees with the trait")
	{
		STATIC_CHECK(TIsTriviallyRelocatable<int32>::Value == TIsTriviallyRelocatable_V<int32>);
		STATIC_CHECK(TIsTriviallyRelocatable<FDeclaredNotRelocatable>::Value == TIsTriviallyRelocatable_V<FDeclaredNotRelocatable>);
	}

	SECTION("A type can declare itself not relocatable")
	{
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<FDeclaredNotRelocatable>);

		// Specializing the trait for a base says nothing about types derived from it.  A derived type which is
		// also address-sensitive has to declare itself, or be matched by a constrained specialization.
		STATIC_CHECK(TIsTriviallyRelocatable_V<FDerivedFromNotRelocatable>);
	}

	SECTION("Cv-qualifiers are transparent")
	{
		STATIC_CHECK(TIsTriviallyRelocatable_V<const          int32>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<      volatile int32>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<const volatile int32>);

		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<const          FDeclaredNotRelocatable>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<      volatile FDeclaredNotRelocatable>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<const volatile FDeclaredNotRelocatable>);
	}

	SECTION("Atomics are not relocatable")
	{
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TAtomic<int32>>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TAtomic<void*>>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<const TAtomic<int32>>);
	}

	SECTION("TOptional propagates from its value type")
	{
		STATIC_CHECK(TIsTriviallyRelocatable_V<TOptional<int32>>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<TOptional<FString>>);

		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TOptional<FDeclaredNotRelocatable>>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TOptional<TAtomic<int32>>>);
	}

	SECTION("TTuple propagates from all of its element types")
	{
		STATIC_CHECK(TIsTriviallyRelocatable_V<TTuple<>>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<TTuple<int32>>);
		STATIC_CHECK(TIsTriviallyRelocatable_V<TTuple<int32, FString>>);

		// Any one non-relocatable element is enough, wherever it appears
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TTuple<FDeclaredNotRelocatable>>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TTuple<int32, FDeclaredNotRelocatable>>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TTuple<FDeclaredNotRelocatable, int32>>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TTuple<int32, TOptional<TAtomic<int32>>>>);
	}

	SECTION("Arrays propagate from their element type")
	{
		STATIC_CHECK(TIsTriviallyRelocatable_V<int32[3]>);

		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<FDeclaredNotRelocatable[3]>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TAtomic<int32>[3]>);

		// Extents are looked through however many there are
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<TAtomic<int32>[2][3]>);

		// Cv-qualified arrays are matched by both the cv and the extent specializations, so they need their
		// own, or they are ambiguous
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<const          TAtomic<int32>[3]>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<      volatile TAtomic<int32>[3]>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<const volatile TAtomic<int32>[3]>);
		STATIC_CHECK_FALSE(TIsTriviallyRelocatable_V<const          TAtomic<int32>[2][3]>);

		STATIC_CHECK(TIsTriviallyRelocatable_V<const int32[3]>);
	}
}

#endif // WITH_TESTS
