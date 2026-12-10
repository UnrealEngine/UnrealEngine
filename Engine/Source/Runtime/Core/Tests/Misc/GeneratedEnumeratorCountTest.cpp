// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// The implementation identifies an unnamed enumerator by walking backwards over the printed value,
	// which accepts hexadecimal digits.  These enumerator names are made entirely of characters which
	// could be mistaken for part of a number, so they check that the walk stops at the scope resolution
	// operator rather than running on into the type name.
	enum class EHexLikeNames
	{
		abc,
		deadbeef,
		ABCDEF,
		fade,
		Val0,
		x,
		X,
		e5
	};

	// Documented limitation: enumerators are assumed to start at zero.  An enum which does not name zero
	// reports a count of zero.
	enum class EStartsAtOne
	{
		Val1 = 1,
		Val2 = 2
	};

	// Documented limitation: enumerators are assumed to increment without skipping values.  The search
	// halves the range rather than walking it, so for an enum with a gap it may step over the gap and
	// carry on above it.  The result is arbitrary - this enum's gap is narrow enough to be found, but a
	// wider one would not be.
	enum class EWithGap
	{
		Val0 = 0,
		Val1 = 1,
		Val3 = 3
	};

	// Regression test for the search probing a value which is out of range of the underlying type.  The
	// doubling search probes 128, and for an int8 underlying type that wraps to -128.  Clang prints such a
	// value in signed decimal, so the backward walk must accept the minus sign - otherwise it stops on the
	// sign and reports the unnamed value as named, the search runs past the bound, and this perfectly
	// valid enum fails to compile.  65 enumerators is the smallest count which makes 64 named and so
	// forces the probe at 128.  MSVC prints the value in hexadecimal and never hits this.
	enum class EInt8BackedPastProbe : int8
	{
		Val00, Val01, Val02, Val03, Val04, Val05, Val06, Val07,
		Val08, Val09, Val10, Val11, Val12, Val13, Val14, Val15,
		Val16, Val17, Val18, Val19, Val20, Val21, Val22, Val23,
		Val24, Val25, Val26, Val27, Val28, Val29, Val30, Val31,
		Val32, Val33, Val34, Val35, Val36, Val37, Val38, Val39,
		Val40, Val41, Val42, Val43, Val44, Val45, Val46, Val47,
		Val48, Val49, Val50, Val51, Val52, Val53, Val54, Val55,
		Val56, Val57, Val58, Val59, Val60, Val61, Val62, Val63,
		Val64
	};

	// The largest enum the implementation supports - UE::Private::EnumeratorCount::MaxEnumeratorValue is 128,
	// and GetGeneratedEnumeratorCount static_asserts that the result is less than that.  An enum with 128
	// enumerators is a deliberate compile error and so cannot be covered by a test.
	enum class EMaxSupported
	{
		Val000, Val001, Val002, Val003, Val004, Val005, Val006, Val007,
		Val008, Val009, Val010, Val011, Val012, Val013, Val014, Val015,
		Val016, Val017, Val018, Val019, Val020, Val021, Val022, Val023,
		Val024, Val025, Val026, Val027, Val028, Val029, Val030, Val031,
		Val032, Val033, Val034, Val035, Val036, Val037, Val038, Val039,
		Val040, Val041, Val042, Val043, Val044, Val045, Val046, Val047,
		Val048, Val049, Val050, Val051, Val052, Val053, Val054, Val055,
		Val056, Val057, Val058, Val059, Val060, Val061, Val062, Val063,
		Val064, Val065, Val066, Val067, Val068, Val069, Val070, Val071,
		Val072, Val073, Val074, Val075, Val076, Val077, Val078, Val079,
		Val080, Val081, Val082, Val083, Val084, Val085, Val086, Val087,
		Val088, Val089, Val090, Val091, Val092, Val093, Val094, Val095,
		Val096, Val097, Val098, Val099, Val100, Val101, Val102, Val103,
		Val104, Val105, Val106, Val107, Val108, Val109, Val110, Val111,
		Val112, Val113, Val114, Val115, Val116, Val117, Val118, Val119,
		Val120, Val121, Val122, Val123, Val124, Val125, Val126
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
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EInt8BackedPastProbe> == 65);
	}

	SECTION("Type naming")
	{
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EEnum2Digits3> == 2);
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EHexLikeNames> == 8);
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
		STATIC_REQUIRE(UE::GeneratedEnumeratorCount<EMaxSupported> == 127);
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
