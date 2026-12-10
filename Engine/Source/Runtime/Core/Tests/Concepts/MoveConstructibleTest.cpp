// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Concepts/MoveConstructible.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/UniquePtr.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::MoveConstructibleTest::Private
{
	struct FAggregate
	{
		int32 X;
	};

	struct FCopyOnly
	{
		FCopyOnly();
		FCopyOnly(const FCopyOnly&);
		~FCopyOnly();
	};

	struct FMoveOnly
	{
		FMoveOnly();
		FMoveOnly(FMoveOnly&&);
		FMoveOnly(const FMoveOnly&) = delete;
	};

	struct FImmovable
	{
		FImmovable();
		FImmovable(const FImmovable&) = delete;
		FImmovable(FImmovable&&) = delete;
	};

	struct FDeletedMoveOnly
	{
		FDeletedMoveOnly();
		FDeletedMoveOnly(const FDeletedMoveOnly&);
		FDeletedMoveOnly(FDeletedMoveOnly&&) = delete;
	};

	struct FPolymorphic
	{
		FPolymorphic();
		FPolymorphic(FPolymorphic&&);
		virtual ~FPolymorphic();
	};

	struct FImmovableMember
	{
		FImmovable Member;
	};
}

TEST_CASE_NAMED(FCoreConceptsMoveConstructibleTest, "System::Core::Concepts::MoveConstructible", "[Core][Concepts][SmokeFilter]")
{
	using namespace UE::MoveConstructibleTest::Private;

	SECTION("Fundamental and pointer types")
	{
		STATIC_CHECK(UE::CMoveConstructible<int32>);
		STATIC_CHECK(UE::CMoveConstructible<float>);
		STATIC_CHECK(UE::CMoveConstructible<int32*>);
		STATIC_CHECK(UE::CMoveConstructible<const int32*>);
	}

	SECTION("Class types")
	{
		STATIC_CHECK(UE::CMoveConstructible<FAggregate>);
		STATIC_CHECK(UE::CMoveConstructible<FMoveOnly>);
		STATIC_CHECK(UE::CMoveConstructible<FPolymorphic>);
		STATIC_CHECK(UE::CMoveConstructible<FString>);
		STATIC_CHECK(UE::CMoveConstructible<TArray<int32>>);
		STATIC_CHECK(UE::CMoveConstructible<TUniquePtr<int32>>);

		// A copyable type is move-constructible, because the copy constructor binds to an rvalue
		STATIC_CHECK(UE::CMoveConstructible<FCopyOnly>);

		STATIC_CHECK_FALSE(UE::CMoveConstructible<FImmovable>);
		STATIC_CHECK_FALSE(UE::CMoveConstructible<FImmovableMember>);

		// An explicitly deleted move constructor is still selected by overload resolution,
		// so it suppresses the fallback to the copy constructor
		STATIC_CHECK_FALSE(UE::CMoveConstructible<FDeletedMoveOnly>);
	}

	SECTION("Reference types")
	{
		// References are always move-constructible, even to an immovable referent
		STATIC_CHECK(UE::CMoveConstructible<int32&>);
		STATIC_CHECK(UE::CMoveConstructible<int32&&>);
		STATIC_CHECK(UE::CMoveConstructible<FImmovable&>);
	}

	SECTION("Array types")
	{
		STATIC_CHECK_FALSE(UE::CMoveConstructible<int32[3]>);
		STATIC_CHECK_FALSE(UE::CMoveConstructible<FMoveOnly[3]>);
	}

	SECTION("Const-qualification is not transparent")
	{
		// Unlike CCopyConstructible, this concept does not normalize away const, because a move
		// is performed on a non-const object.  A const type is therefore move-constructible only
		// if it is copyable, since the const rvalue falls back to the copy constructor.
		STATIC_CHECK(UE::CMoveConstructible<const int32>);
		STATIC_CHECK(UE::CMoveConstructible<const FCopyOnly>);
		STATIC_CHECK(UE::CMoveConstructible<const FString>);

		STATIC_CHECK_FALSE(UE::CMoveConstructible<const FMoveOnly>);
		STATIC_CHECK_FALSE(UE::CMoveConstructible<const TUniquePtr<int32>>);
	}

	SECTION("Volatile class types are not move-constructible")
	{
		STATIC_CHECK_FALSE(UE::CMoveConstructible<volatile FMoveOnly>);
		STATIC_CHECK_FALSE(UE::CMoveConstructible<volatile FString>);

		// Scalars are unaffected
		STATIC_CHECK(UE::CMoveConstructible<volatile int32>);
		STATIC_CHECK(UE::CMoveConstructible<const volatile int32>);
	}
}

#endif // WITH_TESTS
