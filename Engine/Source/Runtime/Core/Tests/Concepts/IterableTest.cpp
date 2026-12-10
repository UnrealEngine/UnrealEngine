// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Concepts/Iterable.h"
#include "Concepts/ReverseIterable.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::IterableTest::Private
{
	// Forward-iterable only
	struct FForwardOnly
	{
		int32* begin();
		int32* end();
	};

	// Iterable only when non-const
	struct FMutableOnly
	{
		int32* begin();
		int32* end();
		int32* rbegin();
		int32* rend();
	};

	// begin/end found only via ADL, which is deliberately not supported
	struct FFriendOnly
	{
		friend int32* begin(FFriendOnly&);
		friend int32* end(FFriendOnly&);
	};

	// begin without end
	struct FBeginOnly
	{
		int32* begin();
	};
}

TEST_CASE_NAMED(FCoreConceptsIterableTest, "System::Core::Concepts::Iterable", "[Core][Concepts][SmokeFilter]")
{
	using namespace UE::IterableTest::Private;

	SECTION("Arrays are iterable and reverse-iterable")
	{
		STATIC_CHECK(UE::CIterable<int32[4]>);
		STATIC_CHECK(UE::CIterable<const int32[4]>);
		STATIC_CHECK(UE::CIterable<int32(&)[4]>);
		STATIC_CHECK(UE::CReverseIterable<int32[4]>);
		STATIC_CHECK(UE::CReverseIterable<const int32(&)[4]>);
	}

	SECTION("Containers and views are iterable and reverse-iterable")
	{
		STATIC_CHECK(UE::CIterable<TArray<int32>>);
		STATIC_CHECK(UE::CIterable<const TArray<int32>&>);
		STATIC_CHECK(UE::CIterable<TArray<int32>&&>);
		STATIC_CHECK(UE::CIterable<TArrayView<int32>>);
		STATIC_CHECK(UE::CIterable<FString>);
		STATIC_CHECK(UE::CIterable<FStringView>);

		STATIC_CHECK(UE::CReverseIterable<TArray<int32>>);
		STATIC_CHECK(UE::CReverseIterable<const TArray<int32>&>);
		STATIC_CHECK(UE::CReverseIterable<TArrayView<int32>>);
		STATIC_CHECK(UE::CReverseIterable<FString>);
		STATIC_CHECK(UE::CReverseIterable<FStringView>);
	}

	SECTION("Forward-only ranges are not reverse-iterable")
	{
		STATIC_CHECK(UE::CIterable<FForwardOnly>);
		STATIC_CHECK_FALSE(UE::CReverseIterable<FForwardOnly>);
	}

	SECTION("Constness of the range is respected")
	{
		STATIC_CHECK(UE::CIterable<FMutableOnly>);
		STATIC_CHECK(UE::CIterable<FMutableOnly&>);
		STATIC_CHECK_FALSE(UE::CIterable<const FMutableOnly>);
		STATIC_CHECK_FALSE(UE::CIterable<const FMutableOnly&>);

		STATIC_CHECK(UE::CReverseIterable<FMutableOnly>);
		STATIC_CHECK_FALSE(UE::CReverseIterable<const FMutableOnly&>);
	}

	SECTION("Non-member begin/end found via ADL is not supported")
	{
		STATIC_CHECK_FALSE(UE::CIterable<FFriendOnly>);
		STATIC_CHECK_FALSE(UE::CReverseIterable<FFriendOnly>);
	}

	SECTION("Non-ranges are not iterable")
	{
		STATIC_CHECK_FALSE(UE::CIterable<int32>);
		STATIC_CHECK_FALSE(UE::CIterable<int32*>);
		STATIC_CHECK_FALSE(UE::CIterable<FBeginOnly>);
		STATIC_CHECK_FALSE(UE::CReverseIterable<int32>);
		STATIC_CHECK_FALSE(UE::CReverseIterable<int32*>);
	}
}

#endif // WITH_TESTS
