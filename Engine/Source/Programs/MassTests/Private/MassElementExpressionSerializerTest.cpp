// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassElementExpression.h"
#include "MassElementExpressionMatcher.h"
#include "MassElementExpressionSerializer.h"
#include "MassElementExpressionTestCommon.h"
#include "MassEntityLLTTypes.h"

#include "TestHarness.h"

#if WITH_MASS_EXPRESSION_SERIALIZATION

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

namespace ElementSerializerTest
{
	using FSerializer = TMassDefaultExpressionSerializer;
	using FMatcher = TMassElementExpressionMatcher<FMassNoCompileArguments, FMassMatchContext>;

	// Returns the typed element format: TMassElement<FCppName>()
	static FString Wrap(const UScriptStruct* Struct)
	{
		return FString::Printf(TEXT("TMassElement<%s%s>()"), Struct->GetPrefixCPP(), *Struct->GetName());
	}

	// Returns the runtime element format: TMassElement("FullPath")
	static FString WrapPath(const UScriptStruct* Struct)
	{
		return FString::Printf(TEXT("TMassElement(\"%s\")"), *Struct->GetPathName());
	}

	// Compiles, serializes to a string, then reloads via stored Import handlers.
	// Verifies the second ToString is identical to the first (idempotent).
	static bool RoundTrip(const FMassExpressionBuilder& Builder, FString& OutString)
	{
		FMassExpression Expr = Builder.Compile(FMassNoCompileArguments{});
		OutString = FSerializer::ToString(Expr);
		if (FSerializer::FromString(Expr, OutString))
		{
			const FString Second = FSerializer::ToString(Expr);
			return OutString == Second;
		}
		return false;
	}

	static bool RunMatch(const FMassExpression& Expression, FMassMatchContext Context)
	{
		return FMatcher{}.Match(Expression, Context);
	}
}

// -----------------------------------------------------------------------
// ToString - verify the wrapper format for each expression shape
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::ToString", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FMassNoCompileArguments Args{};
	const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
	const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());
	const FString WrapC = Wrap(FTestFragment_Bool::StaticStruct());

	INFO("Empty");
	CHECK(FSerializer::ToString(FMassExpression()) == FString());
	INFO("Single");
	CHECK(FSerializer::ToString(FMassExpressionBuilder(ElemA()).Compile(Args)) == WrapA);
	INFO("A&&B");
	CHECK(FSerializer::ToString((ElemA() && ElemB()).Compile(Args)) == WrapA + TEXT(" && ") + WrapB);
	INFO("A||B");
	CHECK(FSerializer::ToString((ElemA() || ElemB()).Compile(Args)) == WrapA + TEXT(" || ") + WrapB);
	INFO("!A");
	CHECK(FSerializer::ToString((!ElemA()).Compile(Args)) == TEXT("!") + WrapA);
	INFO("!A&&B");
	CHECK(FSerializer::ToString((!ElemA() && ElemB()).Compile(Args)) == TEXT("!") + WrapA + TEXT(" && ") + WrapB);
	INFO("A&&!B");
	CHECK(FSerializer::ToString((ElemA() && !ElemB()).Compile(Args)) == WrapA + TEXT(" && !") + WrapB);
	INFO("!(A||B)");
	CHECK(FSerializer::ToString((!(ElemA() || ElemB())).Compile(Args)) == TEXT("!( ") + WrapA + TEXT(" || ") + WrapB + TEXT(" )"));
	INFO("A&&(B||C)");
	CHECK(FSerializer::ToString((ElemA() && (ElemB() || ElemC())).Compile(Args)) == WrapA + TEXT(" && ( ") + WrapB + TEXT(" || ") + WrapC + TEXT(" )"));
	INFO("A&&!(B||C)");
	CHECK(FSerializer::ToString((ElemA() && !(ElemB() || ElemC())).Compile(Args))
		== WrapA + TEXT(" && ( !( ") + WrapB + TEXT(" || ") + WrapC + TEXT(" ) )"));
}

// -----------------------------------------------------------------------
// Literal format
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::LiteralFormat", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FMassNoCompileArguments Args{};
	const FString NameA = FString(FTestFragment_Float::StaticStruct()->GetPrefixCPP()) +
		FTestFragment_Float::StaticStruct()->GetName();
	const FString NameB = FString(FTestFragment_Int::StaticStruct()->GetPrefixCPP()) +
		FTestFragment_Int::StaticStruct()->GetName();

	const FString LiteralAAndB = FString::Printf(TEXT("TMassElement<%s>() && TMassElement<%s>()"), *NameA, *NameB);
	const FString LiteralNotA = FString::Printf(TEXT("!TMassElement<%s>()"), *NameA);

	INFO("A&&B literal matches ToString");
	CHECK(FSerializer::ToString((ElemA() && ElemB()).Compile(Args)) == LiteralAAndB);
	INFO("!A literal matches ToString");
	CHECK(FSerializer::ToString((!ElemA()).Compile(Args)) == LiteralNotA);

	FMassExpression ExprAB = (ElemA() && ElemB()).Compile(Args);
	INFO("Literal A&&B parses");
	CHECK(FSerializer::FromString(ExprAB, LiteralAAndB));
	INFO("Literal A&&B: element count");
	CHECK(ExprAB.NumElements() == 2);

	FMassExpression ExprNotA = (!ElemA()).Compile(Args);
	INFO("Literal !A parses");
	CHECK(FSerializer::FromString(ExprNotA, LiteralNotA));

	// Void variant: TMassElement("FullPath")
	const FString LiteralVoidA = WrapPath(FTestFragment_Float::StaticStruct());
	INFO("void element literal matches ToString");
	CHECK(FSerializer::ToString(FMassExpressionBuilder(TMassElement(FTestFragment_Float::StaticStruct())).Compile(Args)) == LiteralVoidA);

	FMassExpression ExprVoid = FMassExpressionBuilder(TMassElement(FTestFragment_Float::StaticStruct())).Compile(Args);
	INFO("Literal void parses");
	CHECK(FSerializer::FromString(ExprVoid, LiteralVoidA));
	INFO("void element count after reload");
	CHECK(ExprVoid.NumElements() == 1);
}

// -----------------------------------------------------------------------
// Round-trip - each case also verifies the intermediate export string
// to catch symmetric bugs where Export and Import errors cancel each other.
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::RoundTrip", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
	const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());
	const FString WrapC = Wrap(FTestFragment_Bool::StaticStruct());
	const FString WrapD = Wrap(FTestFragment_Large::StaticStruct());

	// Pre-computed format strings for multi-operand cases that would exceed 140 chars inline.
	const FString AAndBOrC = WrapA + TEXT(" && ( ") + WrapB + TEXT(" || ") + WrapC + TEXT(" )");
	const FString AOrBAndCOrD = TEXT("( ") + WrapA + TEXT(" || ") + WrapB + TEXT(" ) && ( ") + WrapC + TEXT(" || ") + WrapD + TEXT(" )");
	const FString AAndNotBOrC = WrapA + TEXT(" && ( !( ") + WrapB + TEXT(" || ") + WrapC + TEXT(" ) )");

	struct FCase
	{
		const ANSICHAR* Name;
		TFunction<FMassExpressionBuilder()> Build;
		FString ExpectedFormat;
	};

	const FCase Cases[] =
	{
		{ "Single",         [](){ return FMassExpressionBuilder(ElemA()); }, WrapA },
		{ "A&&B",           [](){ return ElemA() && ElemB(); }, WrapA + TEXT(" && ") + WrapB },
		{ "A||B",           [](){ return ElemA() || ElemB(); }, WrapA + TEXT(" || ") + WrapB },
		{ "!A",             [](){ return !ElemA(); }, TEXT("!") + WrapA },
		{ "!A&&B",          [](){ return !ElemA() && ElemB(); }, TEXT("!") + WrapA + TEXT(" && ") + WrapB },
		{ "!(A||B)",        [](){ return !(ElemA() || ElemB()); }, TEXT("!( ") + WrapA + TEXT(" || ") + WrapB + TEXT(" )") },
		{ "A&&(B||C)",      [](){ return ElemA() && (ElemB() || ElemC()); }, AAndBOrC },
		{ "(A||B)&&(C||D)", [](){ return (ElemA() || ElemB()) && (ElemC() || ElemD()); }, AOrBAndCOrD },
		{ "A&&!(B||C)",     [](){ return ElemA() && !(ElemB() || ElemC()); }, AAndNotBOrC },
		{ "!!A",            [](){ return !!ElemA(); }, TEXT("!!") + WrapA },
		{ "!!!A",           [](){ return !!!ElemA(); }, TEXT("!!!") + WrapA },
	};

	for (const FCase& Case : Cases)
	{
		CAPTURE(Case.Name);
		FString Result;
		CHECK(RoundTrip(Case.Build(), Result));
		CHECK(Result == Case.ExpectedFormat);
	}
}

// -----------------------------------------------------------------------
// FromString - whitespace tolerance
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::FromString_Whitespace", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FMassNoCompileArguments Args{};
	const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
	const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());

	FMassExpression Expr1 = FMassExpressionBuilder(ElemA()).Compile(Args);
	FMassExpression Expr2 = (ElemA() && ElemB()).Compile(Args);

	INFO("Whitespace only is valid");
	CHECK(FSerializer::FromString(Expr1, TEXT("")));
	INFO("Whitespace only produces empty");
	CHECK(Expr1.IsEmpty());
	INFO("Extra spaces around &&");
	CHECK(FSerializer::FromString(Expr2, FString::Printf(TEXT("  %s  &&  %s  "), *WrapA, *WrapB)));
	INFO("Extra spaces: 2 elements");
	CHECK(Expr2.NumElements() == 2);

	Expr1 = FMassExpressionBuilder(ElemA()).Compile(Args);
	INFO("Leading whitespace");
	CHECK(FSerializer::FromString(Expr1, FString::Printf(TEXT("\t %s"), *WrapA)));
	INFO("Leading whitespace: 1 element");
	CHECK(Expr1.NumElements() == 1);
}

// -----------------------------------------------------------------------
// FromString - malformed input
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::FromString_Malformed", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FMassNoCompileArguments Args{};
	const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
	const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());

	FMassExpression Expr1 = FMassExpressionBuilder(ElemA()).Compile(Args);
	FMassExpression Expr2 = (ElemA() && ElemB()).Compile(Args);

	INFO("Trailing &&");
	CHECK_FALSE(FSerializer::FromString(Expr2, WrapA + TEXT(" &&")));
	INFO("Leading &&");
	CHECK_FALSE(FSerializer::FromString(Expr1, TEXT("&& ") + WrapA));
	INFO("Unmatched open paren");
	CHECK_FALSE(FSerializer::FromString(Expr2, TEXT("( ") + WrapA + TEXT(" || ") + WrapB));
	INFO("Unmatched close paren");
	CHECK_FALSE(FSerializer::FromString(Expr2, WrapA + TEXT(" || ") + WrapB + TEXT(" )")));
	INFO("Empty group");
	CHECK_FALSE(FSerializer::FromString(Expr1, TEXT("( )")));
	INFO("! with no operand");
	CHECK_FALSE(FSerializer::FromString(Expr2, WrapA + TEXT(" && !")));
	INFO("Double operator");
	CHECK_FALSE(FSerializer::FromString(Expr2, WrapA + TEXT(" && && ") + WrapB));
	INFO("Two elements no op");
	CHECK_FALSE(FSerializer::FromString(Expr2, WrapA + TEXT(" ") + WrapB));
}

// -----------------------------------------------------------------------
// FromString with stored handlers
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::FromString_WithHandlers", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FMassNoCompileArguments Args{};
	FMassExpression Expr = (ElemA() && ElemB()).Compile(Args);
	const FString Str = FSerializer::ToString(Expr);

	INFO("FromString with handlers succeeds");
	CHECK(FSerializer::FromString(Expr, Str));
	INFO("Handler reload: element count");
	CHECK(Expr.NumElements() == 2);
	INFO("ToString after reload is idempotent");
	CHECK(FSerializer::ToString(Expr) == Str);

	// Builder approach rebuilds from the string rather than patching in place, so
	// parsing a different-typed expression succeeds and produces the new element types.
	const FString StrCD = FSerializer::ToString((ElemC() && ElemD()).Compile(Args));
	FMassExpression ExprAB = (ElemA() && ElemB()).Compile(Args);
	INFO("Parsing different types into existing expression succeeds");
	CHECK(FSerializer::FromString(ExprAB, StrCD));
	INFO("Rebuilt expression has correct element count");
	CHECK(ExprAB.NumElements() == 2);
	INFO("Rebuilt expression round-trips correctly");
	CHECK(FSerializer::ToString(ExprAB) == StrCD);

	FMassExpression ExprNested = (ElemA() && (ElemB() || ElemC())).Compile(Args);
	const FString StrNested = FSerializer::ToString(ExprNested);
	INFO("Nested handler reload succeeds");
	CHECK(FSerializer::FromString(ExprNested, StrNested));
	INFO("Nested reload: element count");
	CHECK(ExprNested.NumElements() == 3);
}

// -----------------------------------------------------------------------
// TMassElement<void> variant - exact format verified
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::VoidVariant", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FMassNoCompileArguments Args{};
	const UScriptStruct* StructA = FTestFragment_Float::StaticStruct();
	const UScriptStruct* StructB = FTestFragment_Int::StaticStruct();

	FMassExpression Expr = FMassExpressionBuilder(TMassElement(StructA)).Compile(Args);
	const FString Str = FSerializer::ToString(Expr);
	INFO("void element format");
	CHECK(Str == WrapPath(StructA));
	INFO("void element handler reload succeeds");
	CHECK(FSerializer::FromString(Expr, Str));
	INFO("void element count preserved");
	CHECK(Expr.NumElements() == 1);

	FString RoundTripResult;
	INFO("void&&void round-trips");
	CHECK(RoundTrip(TMassElement(StructA) && TMassElement(StructB), RoundTripResult));
	INFO("void&&void: format");
	CHECK(RoundTripResult == WrapPath(StructA) + TEXT(" && ") + WrapPath(StructB));

	// TMassElement<void>("path") is an alternate import syntax; FMassTypedElement::Import
	// must return MatchFailure (not ImportFailure) for <void> so FMassRuntimeElement gets tried.
	const FString VoidFormA = FString::Printf(TEXT("TMassElement<void>(\"%s\")"), *StructA->GetPathName());
	FMassExpression ExprVoidForm;
	INFO("TMassElement<void> parses");
	CHECK(FSerializer::FromString(ExprVoidForm, VoidFormA));
	INFO("TMassElement<void>: 1 element");
	CHECK(ExprVoidForm.NumElements() == 1);
	INFO("TMassElement<void> exports as canonical form");
	CHECK(FSerializer::ToString(ExprVoidForm) == WrapPath(StructA));
}

// -----------------------------------------------------------------------
// Additional failure paths
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::FromString_FailurePaths", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FMassNoCompileArguments Args{};
	const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
	const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());

	FMassExpression Expr1 = FMassExpressionBuilder(ElemA()).Compile(Args);
	FMassExpression Expr2 = (ElemA() && ElemB()).Compile(Args);

	INFO("Standalone !");
	CHECK_FALSE(FSerializer::FromString(Expr1, TEXT("!")));
	INFO("Two opens one close");
	CHECK_FALSE(FSerializer::FromString(Expr2, TEXT("( ( ") + WrapA + TEXT(" && ") + WrapB + TEXT(" )")));
	INFO("Missing RHS in group");
	CHECK_FALSE(FSerializer::FromString(Expr1, TEXT("( ") + WrapA + TEXT(" && )")));

	FMassExpression ExprWithHandlers = (ElemA() && ElemB()).Compile(Args);
	INFO("Empty string with handlers produces empty");
	CHECK(FSerializer::FromString(ExprWithHandlers, TEXT("")));
	INFO("Result is empty");
	CHECK(ExprWithHandlers.IsEmpty());
}

// -----------------------------------------------------------------------
// ImportFailure paths: recognized keyword but unresolvable or malformed data
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::ImportFailurePaths", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	FMassExpression Expr = FMassExpressionBuilder(ElemA()).Compile(FMassNoCompileArguments{});

	// Known keyword, struct name not in the type registry - ImportFailure.
	INFO("Unknown typed struct");
	CHECK_FALSE(FSerializer::FromString(Expr, TEXT("TMassElement<FNoSuchStructDefinitelyNotRegistered>()")));

	// Known keyword, fully-qualified path that doesn't resolve - ImportFailure.
	INFO("Unresolvable path");
	CHECK_FALSE(FSerializer::FromString(Expr, TEXT("TMassElement(\"/Script/Nonexistent.DefinitelyMissingStruct\")")));

	// Unterminated quoted string - tokenizer marks bSuccess=false before Import is attempted.
	INFO("Unterminated quoted string");
	CHECK_FALSE(FSerializer::FromString(Expr, TEXT("TMassElement(\"/Script/Foo")));
}

// -----------------------------------------------------------------------
// Semantic round-trip: parse then evaluate via matcher
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementSerializer::SemanticRoundTrip", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FMassNoCompileArguments Args{};

	auto Parse = [&Args](const FMassExpressionBuilder& Builder, FMassExpression& OutExpr) -> bool
	{
		OutExpr = Builder.Compile(Args);
		const FString Str = FSerializer::ToString(OutExpr);
		return FSerializer::FromString(OutExpr, Str);
	};

	FMassExpression Expr;
	INFO("A&&B: parse");
	CHECK(Parse(ElemA() && ElemB(), Expr));
	INFO("A&&B: not empty");
	CHECK_FALSE(Expr.IsEmpty());
	INFO("A||B: parse");
	CHECK(Parse(ElemA() || ElemB(), Expr));
	INFO("!A: parse");
	CHECK(Parse(!ElemA(), Expr));
	INFO("A&&(B||C): parse");
	CHECK(Parse(ElemA() && (ElemB() || ElemC()), Expr));

	// Verify matching works after a parse round-trip.
	FMassExpression ExprAB = (ElemA() && ElemB()).Compile(Args);
	INFO("A&&B: reload");
	CHECK(FSerializer::FromString(ExprAB, FSerializer::ToString(ExprAB)));

	TArray<TWeakObjectPtr<const UScriptStruct>> BothAB = { FTestFragment_Float::StaticStruct(), FTestFragment_Int::StaticStruct() };
	TArray<TWeakObjectPtr<const UScriptStruct>> OnlyA = { FTestFragment_Float::StaticStruct() };
	INFO("A&&B matches {A,B} after reload");
	CHECK(RunMatch(ExprAB, FMassMatchContext{ BothAB }));
	INFO("A&&B fails {A only} after reload");
	CHECK_FALSE(RunMatch(ExprAB, FMassMatchContext{ OnlyA }));
}

// -----------------------------------------------------------------------
// Over-limit expressions - FromString must return false, not crash
// -----------------------------------------------------------------------

// 65 elements joined by && exceeds MaxElementCount (64); FromString must reject without
// calling Compile() and leave the output expression unchanged.
TEST_CASE("Mass::ElementSerializer::OverElementLimit", "[Mass][ElementExpression][Serializer]")
{
	using namespace ElementSerializerTest;

	const FString ElemStr = Wrap(FTestFragment_Float::StaticStruct());
	FString OverLimitStr;
	for (int32 Index = 0; Index < 65; ++Index)
	{
		if (Index > 0)
		{
			OverLimitStr += TEXT(" && ");
		}
		OverLimitStr += ElemStr;
	}

	FMassExpression Expr;
	INFO("65-element expression is rejected");
	CHECK_FALSE(FSerializer::FromString(Expr, OverLimitStr));
	INFO("output expression stays empty");
	CHECK(Expr.IsEmpty());
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_MASS_EXPRESSION_SERIALIZATION
