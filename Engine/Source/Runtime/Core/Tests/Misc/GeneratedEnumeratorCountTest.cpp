// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "Misc/GeneratedEnumeratorCount.h"

#include "Tests/TestHarnessAdapter.h"

#include <type_traits>

namespace UE::GeneratedEnumeratorCountTest
{
	enum class EEmpty : uint8
	{
	};

	enum class EOne
	{
		Val0
	};

	enum class EFive
	{
		Val0,
		Val1,
		Val2,
		Val3,
		Val4
	};

	// Explicitly numbered, but still contiguous from zero.
	enum class EExplicitlyNumbered
	{
		Val0 = 0,
		Val1 = 1,
		Val2 = 2
	};

	// Trailing count enumerator - it is a named enumerator like any other, so it is included in the count.
	enum class EWithCount
	{
		Val0,
		Val1,
		Val2,
		Count
	};

	// Two names for the value zero.  Compilers pick one of them for the function signature, but either way
	// the value is a named enumerator, so the count is unaffected.
	enum class EWithAlias
	{
		Val0,
		Val1,
		Val2,
		First = Val0
	};

	// Underlying type variations.
	enum class EInt8Backed : int8
	{
		Val0,
		Val1
	};

	enum class EUint8Backed : uint8
	{
		Val0,
		Val1,
		Val2
	};

	enum class EInt64Backed : int64
	{
		Val0,
		Val1,
		Val2,
		Val3
	};

	enum class EUint64Backed : uint64
	{
		Val0
	};

	// A digit in the type name must not be mistaken for an invalid enumerator value.
	enum class EEnum2Digits3
	{
		Val0,
		Val1
	};

	struct FOuter
	{
		enum class EInner
		{
			Val0,
			Val1,
			Val2
		};
	};

	// Clang never resolves an enumerator of an enum nested in a class template back to its name - it always
	// prints the cast form, e.g. "E = (TOuter<3>::EInner)0", even for a valid enumerator.  The implementation
	// treats a close parenthesis followed by a digit as proof of an invalid enumerator, so it stops at zero
	// and silently reports a count of 0.  See the "Known issue" section below.
	template <int N>
	struct TOuter
	{
		enum class EInner
		{
			Val0,
			Val1
		};
	};

	// Documented limitation: enumerators are assumed to start at zero.  An enum which does not name zero
	// reports a count of zero.
	enum class EStartsAtOne
	{
		Val1 = 1,
		Val2 = 2
	};

	// Documented limitation: enumerators are assumed to increment without skipping values.  Counting stops
	// at the first unnamed value.
	enum class EWithGap
	{
		Val0 = 0,
		Val1 = 1,
		Val3 = 3
	};

	// The largest enum the implementation supports - UE::Private::EnumeratorCount::MaxEnumeratorValue is 64,
	// and GetGeneratedEnumeratorCount static_asserts that the result is less than that.  An enum with 64
	// enumerators is a deliberate compile error and so cannot be covered by a test.
	enum class EMaxSupported
	{
		Val00, Val01, Val02, Val03, Val04, Val05, Val06, Val07,
		Val08, Val09, Val10, Val11, Val12, Val13, Val14, Val15,
		Val16, Val17, Val18, Val19, Val20, Val21, Val22, Val23,
		Val24, Val25, Val26, Val27, Val28, Val29, Val30, Val31,
		Val32, Val33, Val34, Val35, Val36, Val37, Val38, Val39,
		Val40, Val41, Val42, Val43, Val44, Val45, Val46, Val47,
		Val48, Val49, Val50, Val51, Val52, Val53, Val54, Val55,
		Val56, Val57, Val58, Val59, Val60, Val61, Val62
	};

	enum EUnscoped
	{
		Unscoped_Val0,
		Unscoped_Val1
	};

	// Detects whether GeneratedEnumeratorCount is usable for a given type, i.e. whether it satisfies the
	// CScopedEnum constraint.
	template <typename T>
	concept CHasGeneratedEnumeratorCount = requires
	{
		UE::GeneratedEnumeratorCount<T>;
	};
}

// An enum in an anonymous namespace is qualified as "(anonymous namespace)::EAnonymous" in the function
// signature.  The close parenthesis is exactly what the implementation searches for when detecting an
// invalid enumerator, so this exercises that it is not misdetected.  An anonymous namespace is required
// here - a type cannot be given internal linkage with the `static` keyword.
namespace
{
	enum class EAnonymous
	{
		Val0,
		Val1,
		Val2
	};
}

namespace UE::GeneratedEnumeratorCountTest
{

TEST_CASE_NAMED(FGeneratedEnumeratorCountTest, "System::Core::Misc::GeneratedEnumeratorCount", "[ApplicationContextMask][SmokeFilter]")
{
	SECTION("Counting")
	{
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EEmpty> == 0);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EOne> == 1);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EFive> == 5);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EExplicitlyNumbered> == 3);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EWithCount> == 4);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EWithAlias> == 3);
	}

	SECTION("Underlying types")
	{
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EInt8Backed> == 2);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EUint8Backed> == 3);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EInt64Backed> == 4);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EUint64Backed> == 1);
	}

	SECTION("Type naming")
	{
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EEnum2Digits3> == 2);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<FOuter::EInner> == 3);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EAnonymous> == 3);
	}

	SECTION("Known issue - enum nested in a class template")
	{
		// The correct answer here is 2, but on Clang the count is silently reported as 0 because Clang
		// always prints the cast form of the enumerator for an enum nested in a class template.  This is a
		// wrong answer rather than a compile error, so it is asserted here to make the behavior visible and
		// to catch the day it is fixed.  Not asserted on other compilers, whose formatting may differ.
#if defined(__clang__)
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<TOuter<3>::EInner> == 0);
#endif
	}

	SECTION("Documented limitations")
	{
		// Enumerators are assumed to start at zero and increment without skipping values.  These results
		// are not "correct" counts - they lock in the documented behavior for enums which break that
		// assumption, so that a change in behavior is noticed.
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EStartsAtOne> == 0);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EWithGap> == 2);
	}

	SECTION("Maximum supported size")
	{
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EMaxSupported> == 63);
	}

	SECTION("Constraint")
	{
		STATIC_REQUIRE(CHasGeneratedEnumeratorCount<EFive>);
		STATIC_REQUIRE(!CHasGeneratedEnumeratorCount<EUnscoped>);
		STATIC_REQUIRE(!CHasGeneratedEnumeratorCount<int>);
		STATIC_REQUIRE(!CHasGeneratedEnumeratorCount<FOuter>);
	}

	SECTION("Result type")
	{
		STATIC_REQUIRE(std::is_same_v<decltype(UE::GeneratedEnumeratorCount<EFive>), const uint32>);
	}
}

}  // namespace UE::GeneratedEnumeratorCountTest

#endif	// WITH_TESTS
