// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MassElementExpression.h"
#include "MassElementExpressionSerializer.h"
#include "MassElementExpressionMatcher.h"
#include "MassEntityTestTypes.h"
#include "MassElementExpressionTestCommon.h"

#define LOCTEXT_NAMESPACE "MassElementExpressionSerializerTests"

#if WITH_MASS_EXPRESSION_SERIALIZATION

namespace FMassElementExpressionSerializerTest
{
	using namespace UE::Mass;
	using namespace MassElementExpressionTestCommon;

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

	// -----------------------------------------------------------------------
	// ToString - verify the wrapper format for each expression shape
	// -----------------------------------------------------------------------

	struct FSerializer_ToString : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FMassNoCompileArguments Args{};
			const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
			const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());
			const FString WrapC = Wrap(FTestFragment_Bool::StaticStruct());

			AITEST_EQUAL("Empty",      FSerializer::ToString(FMassExpression()), FString());
			AITEST_EQUAL("Single",     FSerializer::ToString(FMassExpressionBuilder(ElemA()).Compile(Args)), WrapA);
			AITEST_EQUAL("A&&B",       FSerializer::ToString((ElemA() && ElemB()).Compile(Args)), WrapA + TEXT(" && ") + WrapB);
			AITEST_EQUAL("A||B",       FSerializer::ToString((ElemA() || ElemB()).Compile(Args)), WrapA + TEXT(" || ") + WrapB);
			AITEST_EQUAL("!A",         FSerializer::ToString((!ElemA()).Compile(Args)), TEXT("!") + WrapA);
			AITEST_EQUAL("!A&&B",      FSerializer::ToString((!ElemA() && ElemB()).Compile(Args)), TEXT("!") + WrapA + TEXT(" && ") + WrapB);
			AITEST_EQUAL("A&&!B",      FSerializer::ToString((ElemA() && !ElemB()).Compile(Args)), WrapA + TEXT(" && !") + WrapB);
			AITEST_EQUAL("!(A||B)",    FSerializer::ToString((!(ElemA() || ElemB())).Compile(Args)), TEXT("!( ") + WrapA + TEXT(" || ") + WrapB + TEXT(" )"));
			AITEST_EQUAL("A&&(B||C)",  FSerializer::ToString((ElemA() && (ElemB() || ElemC())).Compile(Args)), WrapA + TEXT(" && ( ") + WrapB + TEXT(" || ") + WrapC + TEXT(" )"));
			AITEST_EQUAL("A&&!(B||C)", FSerializer::ToString((ElemA() && !(ElemB() || ElemC())).Compile(Args)), WrapA + TEXT(" && ( !( ") + WrapB + TEXT(" || ") + WrapC + TEXT(" ) )"));
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_ToString, "System.Mass.ElementSerializer.ToString");

	// -----------------------------------------------------------------------
	// Literal format
	// -----------------------------------------------------------------------

	struct FSerializer_LiteralFormat : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FMassNoCompileArguments Args{};
			const FString NameA = FString(FTestFragment_Float::StaticStruct()->GetPrefixCPP()) + 
				FTestFragment_Float::StaticStruct()->GetName();
			const FString NameB = FString(FTestFragment_Int::StaticStruct()->GetPrefixCPP()) + 
				FTestFragment_Int::StaticStruct()->GetName();

			const FString LiteralAAndB = FString::Printf(TEXT("TMassElement<%s>() && TMassElement<%s>()"), *NameA, *NameB);
			const FString LiteralNotA  = FString::Printf(TEXT("!TMassElement<%s>()"), *NameA);

			AITEST_EQUAL("A&&B literal matches ToString",
				FSerializer::ToString((ElemA() && ElemB()).Compile(Args)), LiteralAAndB);
			AITEST_EQUAL("!A literal matches ToString",
				FSerializer::ToString((!ElemA()).Compile(Args)), LiteralNotA);

			FMassExpression ExprAB = (ElemA() && ElemB()).Compile(Args);
			AITEST_TRUE("Literal A&&B parses", FSerializer::FromString(ExprAB, LiteralAAndB));
			AITEST_EQUAL("Literal A&&B: element count", ExprAB.NumElements(), 2);

			FMassExpression ExprNotA = (!ElemA()).Compile(Args);
			AITEST_TRUE("Literal !A parses", FSerializer::FromString(ExprNotA, LiteralNotA));

			// Void variant: TMassElement("FullPath")
			const FString LiteralVoidA = WrapPath(FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("void element literal matches ToString",
				FSerializer::ToString(FMassExpressionBuilder(TMassElement(FTestFragment_Float::StaticStruct())).Compile(Args)),
				LiteralVoidA);

			FMassExpression ExprVoid = FMassExpressionBuilder(TMassElement(FTestFragment_Float::StaticStruct())).Compile(Args);
			AITEST_TRUE("Literal void parses", FSerializer::FromString(ExprVoid, LiteralVoidA));
			AITEST_EQUAL("void element count after reload", ExprVoid.NumElements(), 1);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_LiteralFormat, "System.Mass.ElementSerializer.LiteralFormat");

	// -----------------------------------------------------------------------
	// Round-trip - each case also verifies the intermediate export string
	// to catch symmetric bugs where Export and Import errors cancel each other.
	// -----------------------------------------------------------------------

	struct FSerializer_RoundTrip : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
			const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());
			const FString WrapC = Wrap(FTestFragment_Bool::StaticStruct());
			const FString WrapD = Wrap(FTestFragment_Large::StaticStruct());

			// Pre-computed format strings for multi-operand cases that would exceed 140 chars inline.
			const FString AAndBOrC    = WrapA + TEXT(" && ( ") + WrapB + TEXT(" || ") + WrapC + TEXT(" )");
			const FString AOrBAndCOrD = TEXT("( ") + WrapA + TEXT(" || ") + WrapB + TEXT(" ) && ( ") + WrapC + TEXT(" || ") + WrapD + TEXT(" )");
			const FString AAndNotBOrC = WrapA + TEXT(" && ( !( ") + WrapB + TEXT(" || ") + WrapC + TEXT(" ) )");

			struct FCase
			{
				const TCHAR* Name;
				TFunction<FMassExpressionBuilder()> Build;
				FString ExpectedFormat;
			};

			const FCase Cases[] =
			{
				{ TEXT("Single"),         [](){ return FMassExpressionBuilder(ElemA()); }, WrapA },
				{ TEXT("A&&B"),           [](){ return ElemA() && ElemB(); }, WrapA + TEXT(" && ") + WrapB },
				{ TEXT("A||B"),           [](){ return ElemA() || ElemB(); }, WrapA + TEXT(" || ") + WrapB },
				{ TEXT("!A"),             [](){ return !ElemA(); }, TEXT("!") + WrapA },
				{ TEXT("!A&&B"),          [](){ return !ElemA() && ElemB(); }, TEXT("!") + WrapA + TEXT(" && ") + WrapB },
				{ TEXT("!(A||B)"),        [](){ return !(ElemA() || ElemB()); }, TEXT("!( ") + WrapA + TEXT(" || ") + WrapB + TEXT(" )") },
				{ TEXT("A&&(B||C)"),      [](){ return ElemA() && (ElemB() || ElemC()); }, AAndBOrC },
				{ TEXT("(A||B)&&(C||D)"), [](){ return (ElemA() || ElemB()) && (ElemC() || ElemD()); }, AOrBAndCOrD },
				{ TEXT("A&&!(B||C)"),     [](){ return ElemA() && !(ElemB() || ElemC()); }, AAndNotBOrC },
				{ TEXT("!!A"),            [](){ return !!ElemA(); }, TEXT("!!") + WrapA },
				{ TEXT("!!!A"),           [](){ return !!!ElemA(); }, TEXT("!!!") + WrapA },
			};

			for (const FCase& Case : Cases)
			{
				FString Result;
				AITEST_TRUE(*FString::Printf(TEXT("%s round-trips"), Case.Name), RoundTrip(Case.Build(), Result));
				AITEST_EQUAL(*FString::Printf(TEXT("%s format"), Case.Name), Result, Case.ExpectedFormat);
			}
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_RoundTrip, "System.Mass.ElementSerializer.RoundTrip");

	// -----------------------------------------------------------------------
	// FromString - whitespace tolerance
	// -----------------------------------------------------------------------

	struct FSerializer_FromString_Whitespace : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FMassNoCompileArguments Args{};
			const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
			const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());

			FMassExpression Expr1 = FMassExpressionBuilder(ElemA()).Compile(Args);
			FMassExpression Expr2 = (ElemA() && ElemB()).Compile(Args);

			AITEST_TRUE("Whitespace only is valid",         FSerializer::FromString(Expr1, TEXT("")));
			AITEST_TRUE("Whitespace only produces empty",   Expr1.IsEmpty());
			AITEST_TRUE("Extra spaces around &&",
				FSerializer::FromString(Expr2, FString::Printf(TEXT("  %s  &&  %s  "), *WrapA, *WrapB)));
			AITEST_EQUAL("Extra spaces: 2 elements", Expr2.NumElements(), 2);

			Expr1 = FMassExpressionBuilder(ElemA()).Compile(Args);
			AITEST_TRUE("Leading whitespace",
				FSerializer::FromString(Expr1, FString::Printf(TEXT("\t %s"), *WrapA)));
			AITEST_EQUAL("Leading whitespace: 1 element", Expr1.NumElements(), 1);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_FromString_Whitespace, "System.Mass.ElementSerializer.FromString_Whitespace");

	// -----------------------------------------------------------------------
	// FromString - malformed input
	// -----------------------------------------------------------------------

	struct FSerializer_FromString_Malformed : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FMassNoCompileArguments Args{};
			const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
			const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());

			FMassExpression Expr1 = FMassExpressionBuilder(ElemA()).Compile(Args);
			FMassExpression Expr2 = (ElemA() && ElemB()).Compile(Args);

			AITEST_FALSE("Trailing &&",           FSerializer::FromString(Expr2, WrapA + TEXT(" &&")));
			AITEST_FALSE("Leading &&",            FSerializer::FromString(Expr1, TEXT("&& ") + WrapA));
			AITEST_FALSE("Unmatched open paren",  FSerializer::FromString(Expr2, TEXT("( ") + WrapA + TEXT(" || ") + WrapB));
			AITEST_FALSE("Unmatched close paren", FSerializer::FromString(Expr2, WrapA + TEXT(" || ") + WrapB + TEXT(" )")));
			AITEST_FALSE("Empty group",           FSerializer::FromString(Expr1, TEXT("( )")));
			AITEST_FALSE("! with no operand",     FSerializer::FromString(Expr2, WrapA + TEXT(" && !")));
			AITEST_FALSE("Double operator",       FSerializer::FromString(Expr2, WrapA + TEXT(" && && ") + WrapB));
			AITEST_FALSE("Two elements no op",    FSerializer::FromString(Expr2, WrapA + TEXT(" ") + WrapB));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_FromString_Malformed, "System.Mass.ElementSerializer.FromString_Malformed");

	// -----------------------------------------------------------------------
	// FromString with stored handlers
	// -----------------------------------------------------------------------

	struct FSerializer_FromString_WithHandlers : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FMassNoCompileArguments Args{};
			FMassExpression Expr = (ElemA() && ElemB()).Compile(Args);
			const FString Str = FSerializer::ToString(Expr);

			AITEST_TRUE("FromString with handlers succeeds",    FSerializer::FromString(Expr, Str));
			AITEST_EQUAL("Handler reload: element count",       Expr.NumElements(), 2);
			AITEST_EQUAL("ToString after reload is idempotent", FSerializer::ToString(Expr), Str);

			// Builder approach rebuilds from the string rather than patching in place, so
			// parsing a different-typed expression succeeds and produces the new element types.
			const FString StrCD = FSerializer::ToString((ElemC() && ElemD()).Compile(Args));
			FMassExpression ExprAB = (ElemA() && ElemB()).Compile(Args);
			AITEST_TRUE("Parsing different types into existing expression succeeds", FSerializer::FromString(ExprAB, StrCD));
			AITEST_EQUAL("Rebuilt expression has correct element count", ExprAB.NumElements(), 2);
			AITEST_EQUAL("Rebuilt expression round-trips correctly", FSerializer::ToString(ExprAB), StrCD);

			FMassExpression ExprNested = (ElemA() && (ElemB() || ElemC())).Compile(Args);
			const FString StrNested = FSerializer::ToString(ExprNested);
			AITEST_TRUE("Nested handler reload succeeds",        FSerializer::FromString(ExprNested, StrNested));
			AITEST_EQUAL("Nested reload: element count",         ExprNested.NumElements(), 3);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_FromString_WithHandlers, "System.Mass.ElementSerializer.FromString_WithHandlers");

	// -----------------------------------------------------------------------
	// TMassElement<void> variant - exact format verified
	// -----------------------------------------------------------------------

	struct FSerializer_VoidVariant : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FMassNoCompileArguments Args{};
			const UScriptStruct* StructA = FTestFragment_Float::StaticStruct();
			const UScriptStruct* StructB = FTestFragment_Int::StaticStruct();

			FMassExpression Expr = FMassExpressionBuilder(TMassElement(StructA)).Compile(Args);
			const FString Str = FSerializer::ToString(Expr);
			AITEST_EQUAL("void element format",                  Str, WrapPath(StructA));
			AITEST_TRUE("void element handler reload succeeds",  FSerializer::FromString(Expr, Str));
			AITEST_EQUAL("void element count preserved",         Expr.NumElements(), 1);

			FString RoundTripResult;
			AITEST_TRUE("void&&void round-trips",
				RoundTrip(TMassElement(StructA) && TMassElement(StructB), RoundTripResult));
			AITEST_EQUAL("void&&void: format",
				RoundTripResult, WrapPath(StructA) + TEXT(" && ") + WrapPath(StructB));

			// TMassElement<void>("path") is an alternate import syntax; FMassTypedElement::Import
			// must return MatchFailure (not ImportFailure) for <void> so FMassRuntimeElement gets tried.
			const FString VoidFormA = FString::Printf(TEXT("TMassElement<void>(\"%s\")"), *StructA->GetPathName());
			FMassExpression ExprVoidForm;
			AITEST_TRUE("TMassElement<void> parses", FSerializer::FromString(ExprVoidForm, VoidFormA));
			AITEST_EQUAL("TMassElement<void>: 1 element", ExprVoidForm.NumElements(), 1);
			AITEST_EQUAL("TMassElement<void> exports as canonical form",
				FSerializer::ToString(ExprVoidForm), WrapPath(StructA));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_VoidVariant, "System.Mass.ElementSerializer.VoidVariant");

	// -----------------------------------------------------------------------
	// Additional failure paths
	// -----------------------------------------------------------------------

	struct FSerializer_FromString_FailurePaths : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FMassNoCompileArguments Args{};
			const FString WrapA = Wrap(FTestFragment_Float::StaticStruct());
			const FString WrapB = Wrap(FTestFragment_Int::StaticStruct());

			FMassExpression Expr1 = FMassExpressionBuilder(ElemA()).Compile(Args);
			FMassExpression Expr2 = (ElemA() && ElemB()).Compile(Args);

			AITEST_FALSE("Standalone !",           FSerializer::FromString(Expr1, TEXT("!")));
			AITEST_FALSE("Two opens one close",    FSerializer::FromString(Expr2, TEXT("( ( ") + WrapA + TEXT(" && ") + WrapB + TEXT(" )")));
			AITEST_FALSE("Missing RHS in group",   FSerializer::FromString(Expr1, TEXT("( ") + WrapA + TEXT(" && )")));

			FMassExpression ExprWithHandlers = (ElemA() && ElemB()).Compile(Args);
			AITEST_TRUE("Empty string with handlers produces empty", FSerializer::FromString(ExprWithHandlers, TEXT("")));
			AITEST_TRUE("Result is empty", ExprWithHandlers.IsEmpty());

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_FromString_FailurePaths, "System.Mass.ElementSerializer.FromString_FailurePaths");

	// -----------------------------------------------------------------------
	// ImportFailure paths: recognized keyword but unresolvable or malformed data
	// -----------------------------------------------------------------------

	struct FSerializer_ImportFailurePaths : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FMassExpression Expr = FMassExpressionBuilder(ElemA()).Compile(FMassNoCompileArguments{});

			// Known keyword, struct name not in the type registry - ImportFailure.
			AITEST_FALSE("Unknown typed struct",
				FSerializer::FromString(Expr, TEXT("TMassElement<FNoSuchStructDefinitelyNotRegistered>()")));

			// Known keyword, fully-qualified path that doesn't resolve - ImportFailure.
			AITEST_FALSE("Unresolvable path",
				FSerializer::FromString(Expr, TEXT("TMassElement(\"/Script/Nonexistent.DefinitelyMissingStruct\")")));

			// Unterminated quoted string - tokenizer marks bSuccess=false before Import is attempted.
			AITEST_FALSE("Unterminated quoted string",
				FSerializer::FromString(Expr, TEXT("TMassElement(\"/Script/Foo")));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_ImportFailurePaths, "System.Mass.ElementSerializer.ImportFailurePaths");

	// -----------------------------------------------------------------------
	// Semantic round-trip: parse then evaluate via matcher
	// -----------------------------------------------------------------------

	struct FSerializer_SemanticRoundTrip : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const FMassNoCompileArguments Args{};

			auto Parse = [&Args](const FMassExpressionBuilder& Builder, FMassExpression& OutExpr) -> bool
			{
				OutExpr = Builder.Compile(Args);
				const FString Str = FSerializer::ToString(OutExpr);
				return FSerializer::FromString(OutExpr, Str);
			};

			FMassExpression Expr;
			AITEST_TRUE("A&&B: parse",      Parse(ElemA() && ElemB(), Expr));
			AITEST_TRUE("A&&B: not empty",  !Expr.IsEmpty());
			AITEST_TRUE("A||B: parse",      Parse(ElemA() || ElemB(), Expr));
			AITEST_TRUE("!A: parse",        Parse(!ElemA(), Expr));
			AITEST_TRUE("A&&(B||C): parse", Parse(ElemA() && (ElemB() || ElemC()), Expr));

			// Verify matching works after a parse round-trip.
			FMassExpression ExprAB = (ElemA() && ElemB()).Compile(Args);
			AITEST_TRUE("A&&B: reload", FSerializer::FromString(ExprAB, FSerializer::ToString(ExprAB)));

			TArray<TWeakObjectPtr<const UScriptStruct>> BothAB = { FTestFragment_Float::StaticStruct(), FTestFragment_Int::StaticStruct() };
			TArray<TWeakObjectPtr<const UScriptStruct>> OnlyA  = { FTestFragment_Float::StaticStruct() };
			AITEST_TRUE("A&&B matches {A,B} after reload",   RunMatch(ExprAB, FMassMatchContext{ BothAB }));
			AITEST_FALSE("A&&B fails {A only} after reload", RunMatch(ExprAB, FMassMatchContext{ OnlyA }));

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_SemanticRoundTrip, "System.Mass.ElementSerializer.SemanticRoundTrip");

	// -----------------------------------------------------------------------
	// Over-limit expressions - FromString must return false, not crash
	// -----------------------------------------------------------------------

	// 65 elements joined by && exceeds MaxElementCount (64); FromString must reject without
	// calling Compile() and leave the output expression unchanged.
	struct FSerializer_OverElementLimit : FAITestBase
	{
		virtual bool InstantTest() override
		{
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
			AITEST_FALSE("65-element expression is rejected", FSerializer::FromString(Expr, OverLimitStr));
			AITEST_TRUE("output expression stays empty",      Expr.IsEmpty());
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FSerializer_OverElementLimit, "System.Mass.ElementSerializer.OverElementLimit");

} // namespace FMassElementExpressionSerializerTest

#endif // WITH_MASS_EXPRESSION_SERIALIZATION

#undef LOCTEXT_NAMESPACE
