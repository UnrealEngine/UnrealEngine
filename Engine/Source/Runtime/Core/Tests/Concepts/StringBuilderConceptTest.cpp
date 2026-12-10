// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Concepts/StringBuilder.h"

// Checked before any header which defines TStringBuilderBase is included, so that the concept is exercised
// against nothing more than the forward declaration it makes for itself.  Spelled with char rather than TCHAR
// so that stating it needs no other Core header, which would bring in the definition.
static_assert(UE::CStringBuilder<TStringBuilderBase<char>>);

#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/StringBuilder.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::StringBuilderConceptTest::Private
{
	class FPubliclyDerived : public TStringBuilderBase<TCHAR>
	{
	};

	class FPrivatelyDerived : private TStringBuilderBase<TCHAR>
	{
	};

	class FIndirectlyDerived : public TStringBuilder<64>
	{
	};

	struct FUnrelated
	{
	};
}

TEST_CASE_NAMED(FCoreConceptsStringBuilderTest, "System::Core::Concepts::StringBuilder", "[Core][Concepts][SmokeFilter]")
{
	using namespace UE::StringBuilderConceptTest::Private;

	SECTION("Base builders")
	{
		STATIC_CHECK(UE::CStringBuilder<FStringBuilderBase>);
		STATIC_CHECK(UE::CStringBuilder<FAnsiStringBuilderBase>);
		STATIC_CHECK(UE::CStringBuilder<FWideStringBuilderBase>);
		STATIC_CHECK(UE::CStringBuilder<FUtf8StringBuilderBase>);
	}

	SECTION("Builders with inline buffers")
	{
		STATIC_CHECK(UE::CStringBuilder<TStringBuilder<128>>);
		STATIC_CHECK(UE::CStringBuilder<TAnsiStringBuilder<128>>);
		STATIC_CHECK(UE::CStringBuilder<TWideStringBuilder<128>>);
		STATIC_CHECK(UE::CStringBuilder<TUtf8StringBuilder<128>>);

		// The buffer size is not part of the concept
		STATIC_CHECK(UE::CStringBuilder<TStringBuilder<1>>);
	}

	SECTION("Builders over external storage")
	{
		STATIC_CHECK(UE::CStringBuilder<TExternalStringBuilder<TCHAR>>);
		STATIC_CHECK(UE::CStringBuilder<TExternalStringBuilder<UTF8CHAR>>);
	}

	SECTION("Derived types")
	{
		STATIC_CHECK(UE::CStringBuilder<FPubliclyDerived>);
		STATIC_CHECK(UE::CStringBuilder<FIndirectlyDerived>);

		// The base has to be reachable for the conversion which detects it to be viable
		STATIC_CHECK_FALSE(UE::CStringBuilder<FPrivatelyDerived>);
	}

	SECTION("Cv-qualified builders")
	{
		STATIC_CHECK(UE::CStringBuilder<const TStringBuilder<128>>);
		STATIC_CHECK(UE::CStringBuilder<volatile TStringBuilder<128>>);
		STATIC_CHECK(UE::CStringBuilder<const volatile TStringBuilder<128>>);
		STATIC_CHECK(UE::CStringBuilder<const FStringBuilderBase>);
		STATIC_CHECK(UE::CStringBuilder<const FPubliclyDerived>);
	}

	SECTION("Class types which are not builders")
	{
		STATIC_CHECK_FALSE(UE::CStringBuilder<FUnrelated>);
		STATIC_CHECK_FALSE(UE::CStringBuilder<FString>);
		STATIC_CHECK_FALSE(UE::CStringBuilder<FStringView>);
	}

	// No incomplete class type is testable here, except TStringBuilderBase itself.  Such a type satisfies
	// UE::CClass, because std::is_class is well defined for incomplete types, but cannot be known to derive
	// from a builder, so evaluation reaches the concept's UE::CCompleteType disjunct.  Note that
	// UE::CCompleteType is not a predicate: it is either true or a hard error, never false, so that disjunct
	// does not silently answer true - it fails to compile, which is the intent.
	//
	// A forward-declared TStringBuilderBase is the exception, and does not rely on that disjunct at all: it
	// satisfies the first one by identity conversion, which needs no completeness, and short-circuits before
	// completeness is considered.  That is what the assert at the top of this file covers.
	//
	// The cases below confirm that UE::CClass rejects the non-class types first, which is what keeps the
	// completeness requirement from reaching them.

	SECTION("Non-class types are rejected before completeness is required")
	{
		STATIC_CHECK_FALSE(UE::CStringBuilder<int32>);
		STATIC_CHECK_FALSE(UE::CStringBuilder<void>);
		STATIC_CHECK_FALSE(UE::CStringBuilder<TCHAR[128]>);
		STATIC_CHECK_FALSE(UE::CStringBuilder<TStringBuilder<128>[4]>);

		// A reference or pointer to a builder is not itself a builder
		STATIC_CHECK_FALSE(UE::CStringBuilder<FStringBuilderBase&>);
		STATIC_CHECK_FALSE(UE::CStringBuilder<FStringBuilderBase&&>);
		STATIC_CHECK_FALSE(UE::CStringBuilder<FStringBuilderBase*>);
		STATIC_CHECK_FALSE(UE::CStringBuilder<TStringBuilder<128>*>);
	}
}

#endif // WITH_TESTS
