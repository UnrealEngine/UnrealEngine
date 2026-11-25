// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "FakeTraceProvider.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "Online/Trace/AttributeKey.h"
#include "Online/Trace/OnlineTracingConfig.h"
#include "Online/Trace/SpanName.h"
#include "Online/Trace/TraceLiteral.h"
#include "Online/Trace/TraceProvider.h"
#include "Online/Trace/TraceScope.h"
#include "Online/Trace/TraceTypes.h"
#include "TestDeclarations.h"
#include "TestHarness.h"
#include "TestMacros/Assertions.h"
#include "Tests/EnsureScope.h"
#include "UObject/NameTypes.h"

#include <type_traits>

namespace UE::Online::Trace
{

static_assert(UE_ONLINE_TRACING_ENABLED == 1, "The test target builds with tracing compiled in");

// A scope and a span name are usable in constant expressions, so their construction never runs at startup.
static_assert(FTraceScope("Constant.Scope").GetName().Len() == 14);
static_assert(FSpanName("Constant.Span").IsLiteral());

// Scope names use only letters, digits, '.', '_' and '-', so each can name a configuration section.
static_assert(FTraceScope("Scope.With_All-Allowed.Characters09").GetName().Len() == 35);
static_assert(Private::IsTraceScopeName("Online.Scope_1-a", 16));
static_assert(!Private::IsTraceScopeName("Has space", 9));
static_assert(!Private::IsTraceScopeName("Has/slash", 9));
static_assert(!Private::IsTraceScopeName("Has[bracket]", 12));
static_assert(!Private::IsTraceScopeName("", 0));

// Keys keep their declared type and class in constant expressions.
static_assert(TestAttributes::Count.GetType() == EAttributeType::Int64);
static_assert(TestAttributes::Flag.GetType() == EAttributeType::Bool);
static_assert(TestAttributes::Ratio.GetType() == EAttributeType::Double);
static_assert(TestAttributes::Label.GetType() == EAttributeType::String);
static_assert(TestAttributes::Ratio.GetSensitivity() == EAttributeSensitivity::Pii);

// Each key type accepts only values of its declared type.
static_assert(CAttributeValueOf<bool, EAttributeType::Bool>);
static_assert(!CAttributeValueOf<int32, EAttributeType::Bool>);
static_assert(!CAttributeValueOf<const TCHAR*, EAttributeType::Bool>);

static_assert(CAttributeValueOf<int32, EAttributeType::Int64>);
static_assert(CAttributeValueOf<const int64&, EAttributeType::Int64>);
static_assert(CAttributeValueOf<uint8, EAttributeType::Int64>);
static_assert(CAttributeValueOf<uint32, EAttributeType::Int64>);
static_assert(CAttributeValueOf<uint16, EAttributeType::Int64>);
static_assert(CAttributeValueOf<uint16, EAttributeType::Double>);
static_assert(CAttributeValueOf<const uint16&, EAttributeType::Int64>);
static_assert(CAttributeValueOf<int16, EAttributeType::Int64>);
static_assert(CAttributeValueOf<int8, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<uint64, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<uint64, EAttributeType::Double>);
#if defined(__SIZEOF_INT128__)
// Where the compiler has 128-bit integers, an int64 would narrow them, so they are refused, signed or not.
static_assert(!CAttributeValueOf<__int128, EAttributeType::Int64> && !CAttributeValueOf<unsigned __int128, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<__int128, EAttributeType::Double>);
#endif
static_assert(!CAttributeValueOf<bool, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<double, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<TCHAR, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<char, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<wchar_t, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<char8_t, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<char16_t, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<char32_t, EAttributeType::Double>);
static_assert(!CAttributeValueOf<ESpanKind, EAttributeType::Int64>);
static_assert(!CAttributeValueOf<FString, EAttributeType::Int64>);

static_assert(CAttributeValueOf<double, EAttributeType::Double>);
static_assert(CAttributeValueOf<float, EAttributeType::Double>);
static_assert(CAttributeValueOf<int32, EAttributeType::Double>);
static_assert(!CAttributeValueOf<bool, EAttributeType::Double>);
static_assert(!CAttributeValueOf<FStringView, EAttributeType::Double>);

static_assert(CAttributeValueOf<FString, EAttributeType::String>);
static_assert(CAttributeValueOf<const FString&, EAttributeType::String>);
static_assert(CAttributeValueOf<FStringView, EAttributeType::String>);
static_assert(CAttributeValueOf<const TCHAR*, EAttributeType::String>);
static_assert(CAttributeValueOf<const ANSICHAR (&)[4], EAttributeType::String>);
static_assert(CAttributeValueOf<FAnsiStringView, EAttributeType::String>);
static_assert(CAttributeValueOf<FUtf8StringView, EAttributeType::String>);
static_assert(!CAttributeValueOf<int32, EAttributeType::String>);
static_assert(!CAttributeValueOf<bool, EAttributeType::String>);
static_assert(!CAttributeValueOf<FName, EAttributeType::String>);

// The registration type is named after UE_ONLINE_TRACING_ENABLED, so a module that defines a scope with the other
// value fails to link; nothing but the scope is passed.
static_assert(std::is_same_v<Private::FTraceScopeRegistration, Private::CompiledIn::FTraceScopeRegistration>);
static_assert(!std::is_constructible_v<Private::FTraceScopeRegistration, FTraceScope&, const void*>);

// A key and a value of another type do not make an attribute, so a wrong-typed write does not compile.
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Count), int32>);
static_assert(!std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Count), FString>);
static_assert(!std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Flag), int32>);
static_assert(!std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), int64>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), const FString&>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), FString>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), TStringBuilder<16>&>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), const ANSICHAR*>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), const TCHAR*>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), const ANSICHAR (&)[4]>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), FStringView>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Label), FUtf8StringView>);
// Views take the overload that is not bound by lifetime, which would bind the attribute to the view itself.
static_assert(std::is_trivially_copyable_v<FStringView> && std::is_trivially_copyable_v<FUtf8StringView> && !std::is_trivially_copyable_v<FString>);
static_assert(std::is_constructible_v<FSpanAttribute, decltype(TestAttributes::Ratio), float>);

// An attribute views its text for one write, so it can be neither copied nor moved: nothing can keep one past the write.
static_assert(!std::is_copy_constructible_v<FSpanAttribute>);
static_assert(!std::is_move_constructible_v<FSpanAttribute>);
static_assert(!std::is_copy_assignable_v<FSpanAttribute>);
static_assert(!std::is_move_assignable_v<FSpanAttribute>);

namespace Private
{
	int32 CountRegistrations(const FTraceScope& Wanted)
	{
		int32 Count = 0;
		ForEachTraceScope([&Wanted, &Count](const FTraceScope& Scope)
		{
			if (&Scope == &Wanted)
			{
				++Count;
			}
		});
		return Count;
	}
}

TEST_CASE("FTraceScope - a defined scope is named, registered once and disabled", "[OnlineTracing][Scope]")
{
	REQUIRE(GetTraceProvider() == nullptr);

	CHECK(OnlineTracingTestScope.GetName().Equals(ANSITEXTVIEW("OnlineTracing.Test"), ESearchCase::CaseSensitive));
	CHECK(OnlineTracingOtherTestScope.GetName().Equals(ANSITEXTVIEW("OnlineTracing.OtherTest"), ESearchCase::CaseSensitive));

	CHECK_FALSE(OnlineTracingTestScope.IsEnabled());
	CHECK_FALSE(OnlineTracingOtherTestScope.IsEnabled());

	CHECK(Private::CountRegistrations(OnlineTracingTestScope) == 1);
	CHECK(Private::CountRegistrations(OnlineTracingOtherTestScope) == 1);
}

TEST_CASE("FTraceScope - a scope whose registration has gone is not in the list and stays disabled", "[OnlineTracing][Scope]")
{
	FTraceScope Scope("OnlineTracing.Unregistered");
	{
		const Private::FTraceScopeRegistration Registration(Scope);
		CHECK(Private::CountRegistrations(Scope) == 1);
	}
	CHECK(Private::CountRegistrations(Scope) == 0);

	Test::FFakeTraceProvider Provider;
	Provider.EnableScope(Scope);
	CHECK_FALSE(Scope.IsEnabled());
}

TEST_CASE("FTraceScope - registering a scope twice is refused and leaves the list intact", "[OnlineTracing][Scope]")
{
	FTraceScope Scope("OnlineTracing.Twice");
	const Private::FTraceScopeRegistration First(Scope);
	{
		TOptional<Private::FTraceScopeRegistration> Second;
		ResetEnsureState();
		CHECK_ENSURE(Second.Emplace(Scope));
		CHECK(Private::CountRegistrations(Scope) == 1);
		CHECK(Private::CountRegistrations(OnlineTracingTestScope) == 1);
		// The refused registration owns nothing, so destroying it leaves the first one listed.
		Second.Reset();
	}
	CHECK(Private::CountRegistrations(Scope) == 1);
}

TEST_CASE("FTraceScope - a scope named like a listed one is reported and still listed", "[OnlineTracing][Scope]")
{
	FTraceScope First("OnlineTracing.SameName");
	FTraceScope Second("OnlineTracing.SameName");
	// Configuration sections ignore case, so a name that differs only in case is the same name.
	FTraceScope OtherCase("OnlineTracing.samename");
	const Private::FTraceScopeRegistration FirstRegistration(First);

	TOptional<Private::FTraceScopeRegistration> SecondRegistration;
	ResetEnsureState();
	CHECK_ENSURE(SecondRegistration.Emplace(Second));
	TOptional<Private::FTraceScopeRegistration> OtherCaseRegistration;
	ResetEnsureState();
	CHECK_ENSURE(OtherCaseRegistration.Emplace(OtherCase));

	CHECK(Private::CountRegistrations(First) == 1);
	CHECK(Private::CountRegistrations(Second) == 1);
	CHECK(Private::CountRegistrations(OtherCase) == 1);
}

TEST_CASE("Trace names - a name that is not a literal is still checked when the program runs", "[OnlineTracing][SpanName]")
{
	// A runtime buffer reaches the checks only where consteval is not available; they must still fail there.
	ANSICHAR Runtime[16] = "Valid.Name";
	REQUIRE_CHECK(Private::CheckTraceLiteral(Runtime, 0));
	Runtime[2] = '\n';
	REQUIRE_CHECK(Private::CheckTraceLiteral(Runtime, 10));
	REQUIRE_CHECK(Private::CheckTraceScopeName("Has space", 9));
	Private::CheckTraceLiteral("Fine", 4);
	Private::CheckTraceScopeName("Fine.Scope", 10);
}

TEST_CASE("FSpanName - a None FName is reported and named unnamed, not fatal", "[OnlineTracing][SpanName]")
{
	TOptional<FSpanName> FromNone;
	ResetEnsureState();
	CHECK_ENSURE(FromNone.Emplace(FName()));
	REQUIRE(FromNone.IsSet());
	CHECK(FromNone->IsLiteral());
	CHECK(FromNone->GetLiteral().Equals(ANSITEXTVIEW("unnamed"), ESearchCase::CaseSensitive));
	CHECK(FromNone->GetFName().IsNone());

	ResetEnsureState();
	CHECK_ENSURE(FSpanName(NAME_None));

	const FSpanName Named(FName("Fixed.Name"));
	CHECK_FALSE(Named.IsLiteral());
}

TEST_CASE("FAttributeKey - a key must be classified None, Pii or Sensitive", "[OnlineTracing][AttributeKey]")
{
	// A declared key runs this check at compile time, where an Unclassified key fails to compile, a case a test cannot
	// host; a runtime value reaches it only where consteval is not available, and must still fail there.
	REQUIRE_CHECK(Private::CheckAttributeSensitivity(EAttributeSensitivity::Unclassified));
	REQUIRE_CHECK(Private::CheckAttributeSensitivity(static_cast<EAttributeSensitivity>(200)));
	Private::CheckAttributeSensitivity(EAttributeSensitivity::None);
	Private::CheckAttributeSensitivity(EAttributeSensitivity::Pii);
	Private::CheckAttributeSensitivity(EAttributeSensitivity::Sensitive);
}

TEST_CASE("FAttributeKey - keeps its name, type and class", "[OnlineTracing][AttributeKey]")
{
	const FAttributeKey& Count = TestAttributes::Count;
	CHECK(Count.GetName().Equals(ANSITEXTVIEW("test.count"), ESearchCase::CaseSensitive));
	CHECK(Count.GetType() == EAttributeType::Int64);
	CHECK(Count.GetSensitivity() == EAttributeSensitivity::None);

	const FAttributeKey& Label = TestAttributes::Label;
	CHECK(Label.GetName().Equals(ANSITEXTVIEW("test.label"), ESearchCase::CaseSensitive));
	CHECK(Label.GetType() == EAttributeType::String);
	CHECK(Label.GetSensitivity() == EAttributeSensitivity::Sensitive);

	CHECK(TestAttributes::Flag.GetType() == EAttributeType::Bool);
	CHECK(TestAttributes::Ratio.GetType() == EAttributeType::Double);
	CHECK(TestAttributes::Ratio.GetSensitivity() == EAttributeSensitivity::Pii);
}

TEST_CASE("FSpanAttribute - stores the value in the key's type", "[OnlineTracing][AttributeKey]")
{
	SECTION("Int64 from a narrower integer.")
	{
		const int32 Value = -42;
		const FSpanAttribute Attribute(TestAttributes::Count, Value);
		CHECK(&Attribute.GetKey() == &TestAttributes::Count);
		REQUIRE(Attribute.GetValue().GetType() == EAttributeType::Int64);
		CHECK(Attribute.GetValue().GetInt64() == -42);
	}

	SECTION("Bool.")
	{
		const FSpanAttribute Attribute(TestAttributes::Flag, true);
		REQUIRE(Attribute.GetValue().GetType() == EAttributeType::Bool);
		CHECK(Attribute.GetValue().GetBool());
	}

	SECTION("Double from a float and from an integer.")
	{
		const FSpanAttribute FromFloat(TestAttributes::Ratio, 0.5f);
		REQUIRE(FromFloat.GetValue().GetType() == EAttributeType::Double);
		CHECK(FromFloat.GetValue().GetDouble() == 0.5);

		const FSpanAttribute FromInteger(TestAttributes::Ratio, 3);
		REQUIRE(FromInteger.GetValue().GetType() == EAttributeType::Double);
		CHECK(FromInteger.GetValue().GetDouble() == 3.0);
	}

	SECTION("String from TCHAR text is kept as TCHAR text.")
	{
		const FString Text(TEXT("Hello"));
		const FSpanAttribute Attribute(TestAttributes::Label, Text);
		REQUIRE(Attribute.GetValue().GetType() == EAttributeType::String);
		REQUIRE(Attribute.GetValue().IsTcharString());
		CHECK(Attribute.GetValue().GetTcharString().Equals(TEXT("Hello"), ESearchCase::CaseSensitive));
		CHECK(Attribute.GetValue().GetTcharString().GetData() == *Text);
	}

	SECTION("String from narrow and UTF-8 text is kept as UTF-8.")
	{
		const FSpanAttribute FromLiteral(TestAttributes::Label, "narrow");
		REQUIRE(FromLiteral.GetValue().GetType() == EAttributeType::String);
		REQUIRE_FALSE(FromLiteral.GetValue().IsTcharString());
		CHECK(FromLiteral.GetValue().GetUtf8String().Equals(UTF8TEXTVIEW("narrow"), ESearchCase::CaseSensitive));

		const FUtf8StringView Utf8 = UTF8TEXTVIEW("utf8");
		const FSpanAttribute FromUtf8(TestAttributes::Label, Utf8);
		REQUIRE_FALSE(FromUtf8.GetValue().IsTcharString());
		CHECK(FromUtf8.GetValue().GetUtf8String().Equals(UTF8TEXTVIEW("utf8"), ESearchCase::CaseSensitive));
		CHECK(FromUtf8.GetValue().GetUtf8String().GetData() == Utf8.GetData());
	}
}

// A pointer never becomes a Bool value.
static_assert(!std::is_constructible_v<FAttributeValue, const int32*>);

TEST_CASE("FAttributeValue - text of any width is a String, never a Bool", "[OnlineTracing][AttributeKey]")
{
	const FString Text(TEXT("text"));
	CHECK(FAttributeValue(TEXT("x")).GetType() == EAttributeType::String);
	CHECK(FAttributeValue(TEXT("x")).IsTcharString());
	CHECK(FAttributeValue("x").GetType() == EAttributeType::String);
	CHECK_FALSE(FAttributeValue("x").IsTcharString());
	CHECK(FAttributeValue(*Text).GetType() == EAttributeType::String);
	CHECK(FAttributeValue(*Text).GetTcharString().Equals(TEXT("text"), ESearchCase::CaseSensitive));

	CHECK(FAttributeValue(true).GetType() == EAttributeType::Bool);
	CHECK(FAttributeValue(true).GetBool());
}

TEST_CASE("FAttributeValue - Visit passes the value as its own type", "[OnlineTracing][AttributeKey]")
{
	struct FDescribe
	{
		FString operator()(const bool bValue) const
		{
			return bValue ? TEXT("bool true") : TEXT("bool false");
		}

		FString operator()(const int64 Value) const
		{
			return FString::Printf(TEXT("int64 %lld"), Value);
		}

		FString operator()(const double Value) const
		{
			return FString::Printf(TEXT("double %.17g"), Value);
		}

		FString operator()(const FUtf8StringView Value) const
		{
			return TEXT("utf8 ") + FString(Value);
		}

		FString operator()(const FStringView Value) const
		{
			return TEXT("tchar ") + FString(Value);
		}
	};

	const FString Text(TEXT("wide"));
	CHECK(FAttributeValue(false).Visit(FDescribe()).Equals(TEXT("bool false"), ESearchCase::CaseSensitive));
	CHECK(FAttributeValue(int64(-3)).Visit(FDescribe()).Equals(TEXT("int64 -3"), ESearchCase::CaseSensitive));
	CHECK(FAttributeValue(0.25).Visit(FDescribe()).Equals(TEXT("double 0.25"), ESearchCase::CaseSensitive));
	CHECK(FAttributeValue(UTF8TEXTVIEW("narrow")).Visit(FDescribe()).Equals(TEXT("utf8 narrow"), ESearchCase::CaseSensitive));
	CHECK(FAttributeValue(FStringView(Text)).Visit(FDescribe()).Equals(TEXT("tchar wide"), ESearchCase::CaseSensitive));
}

TEST_CASE("FSpanAttribute - narrow text must be ASCII; UTF-8 and TCHAR text may hold any character", "[OnlineTracing][AttributeKey]")
{
#if DO_CHECK
	const ANSICHAR* const NotAscii = "caf\xC3\xA9";
	ResetEnsureState();
	CHECK_ENSURE(FSpanAttribute(TestAttributes::Label, NotAscii));
#endif

	ResetEnsureState();
	FEnsureScope Ensures;
	const FSpanAttribute Ascii(TestAttributes::Label, "cafe");
	const FUtf8StringView Utf8Text = UTF8TEXTVIEW("caf\u00E9");
	const FSpanAttribute Utf8(TestAttributes::Label, Utf8Text);
	const FSpanAttribute Tchar(TestAttributes::Label, TEXT("caf\u00E9"));
	CHECK(Ensures.GetCount() == 0);
	CHECK(Ascii.GetValue().GetUtf8String().Len() == 4);
	CHECK(Utf8.GetValue().GetUtf8String().Len() == 5);
	CHECK(Tchar.GetValue().GetTcharString().Len() == 4);
}

TEST_CASE("FSpanName - a literal or an FName", "[OnlineTracing][SpanName]")
{
	SECTION("Literal.")
	{
		const FSpanName Name("Profile.ApplyDelta");
		CHECK(Name.IsLiteral());
		CHECK(Name.GetLiteral().Equals(ANSITEXTVIEW("Profile.ApplyDelta"), ESearchCase::CaseSensitive));
		CHECK(Name.GetFName().IsNone());
	}

	SECTION("FName.")
	{
		const FName Fixed("Mcp.QueryProfile");
		const FSpanName Name(Fixed);
		CHECK_FALSE(Name.IsLiteral());
		CHECK(Name.GetLiteral().IsEmpty());
		CHECK(Name.GetFName() == Fixed);
		// The text of an FName keeps the casing of whichever use made it first, so compare the names, not that text.
		CHECK(Name.GetFName().IsEqual(Fixed, ENameCase::CaseSensitive));
	}
}

} // UE::Online::Trace
