// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassElementExpression.h"
#include "MassElementExpressionTestCommon.h"
#include "MassEntityLLTTypes.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

namespace ElementExpressionTest
{
	// Returns the UScriptStruct* stored at element Index in the compiled expression.
	// Callers gate on NumElements() with REQUIRE before indexing: GetElement indexes the element array
	// directly, and Catch2 CHECK does not abort the test case.
	static const UScriptStruct* ElementType(const FMassExpression& Expr, int32 Index)
	{
		return static_cast<const FMassDefaultElementBase&>(Expr.GetElement(Index)).Type.Get();
	}
}

// -----------------------------------------------------------------------
// Empty / single element
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementExpression::DefaultIsEmpty", "[Mass][ElementExpression]")
{
	FMassExpression Expr;
	INFO("Default-constructed expression must be empty");
	CHECK(Expr.IsEmpty());
	INFO("Default-constructed expression has 0 elements");
	CHECK(Expr.NumElements() == 0);
	INFO("Default-constructed expression has 0 tokens");
	CHECK(Expr.GetTokens().Num() == 0);
}

TEST_CASE("Mass::ElementExpression::SingleElement", "[Mass][ElementExpression]")
{
	FMassExpression Expr = FMassExpressionBuilder(ElemA()).Compile(FMassNoCompileArguments{});
	INFO("Single-element expression is not empty");
	CHECK_FALSE(Expr.IsEmpty());
	INFO("Single-element expression has 1 element");
	REQUIRE(Expr.NumElements() == 1);
	INFO("Single-element expression has 0 tokens");
	CHECK(Expr.GetTokens().Num() == 0);
	INFO("Element 0 is FTestFragment_Float");
	CHECK(ElementExpressionTest::ElementType(Expr, 0) == FTestFragment_Float::StaticStruct());
}

// -----------------------------------------------------------------------
// Structural expression table
//
// Each case verifies element count and token sequence for a given builder
// expression. Operator semantics are in the truth-table fixtures in
// MassElementExpressionMatcherTest.cpp.
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementExpression::StructureTable", "[Mass][ElementExpression]")
{
	using T = EMassExpressionToken;
	const T And = T::And, Or = T::Or, Not = T::Not, SO = T::ScopeOpen, SC = T::ScopeClose;
	const FMassNoCompileArguments Args{};

	struct FCase
	{
		const ANSICHAR* Name;
		TFunction<FMassExpression()> Build;
		int32 NumElements;
		TArray<T> Tokens;
	};

	// operator&&(FCollector, T) appends And without scope wrapping.
	// operator||(FCollector, T) wraps the existing collector when it has >1 element.
	const FCase Cases[] =
	{
		{ "A&&B",           [&](){ return (ElemA() && ElemB()).Compile(Args); }, 2, {And} },
		{ "A||B",           [&](){ return (ElemA() || ElemB()).Compile(Args); }, 2, {Or} },
		{ "A&&B&&C",        [&](){ return (ElemA() && ElemB() && ElemC()).Compile(Args); }, 3, {And, And} },
		{ "A||B||C",        [&](){ return (ElemA() || ElemB() || ElemC()).Compile(Args); }, 3, {SO, Or, SC, Or} },
		{ "(A||B)&&C",      [&](){ return ((ElemA() || ElemB()) && ElemC()).Compile(Args); }, 3, {Or, And} },
		{ "A&&(B||C)",      [&](){ return (ElemA() && (ElemB() || ElemC())).Compile(Args); }, 3, {And, SO, Or, SC} },
		{ "(A||B)&&(C||D)", [&](){ return ((ElemA() || ElemB()) && (ElemC() || ElemD())).Compile(Args); }, 4, {SO, Or, SC, And, SO, Or, SC} },
		{ "A&&(B||C)&&D",   [&](){ return (ElemA() && (ElemB() || ElemC()) && ElemD()).Compile(Args); }, 4, {And, SO, Or, SC, And} },
		{ "!A",             [&](){ return (!ElemA()).Compile(Args); }, 1, {Not} },
		{ "!A&&B",          [&](){ return (!ElemA() && ElemB()).Compile(Args); }, 2, {Not, And} },
		{ "A&&!B",          [&](){ return (ElemA() && !ElemB()).Compile(Args); }, 2, {And, Not} },
		{ "!(A||B)",        [&](){ return (!(ElemA() || ElemB())).Compile(Args); }, 2, {Not, SO, Or, SC} },
		{ "!(A&&B)",        [&](){ return (!(ElemA() && ElemB())).Compile(Args); }, 2, {Not, SO, And, SC} },
		{ "!A||!B",         [&](){ return (!ElemA() || !ElemB()).Compile(Args); }, 2, {Not, Or, Not} },
		{ "!A&&!B",         [&](){ return (!ElemA() && !ElemB()).Compile(Args); }, 2, {Not, And, Not} },
		{ "A&&!(B||C)",     [&](){ return (ElemA() && !(ElemB() || ElemC())).Compile(Args); }, 3, {And, SO, Not, SO, Or, SC, SC} },
		{ "A||(B&&C)",      [&](){ return (ElemA() || (ElemB() && ElemC())).Compile(Args); }, 3, {Or, SO, And, SC} },
		{ "(A&&B)||(C&&D)", [&](){ return ((ElemA() && ElemB()) || (ElemC() && ElemD())).Compile(Args); }, 4, {SO, And, SC, Or, SO, And, SC} },
	};

	for (const FCase& Case : Cases)
	{
		CAPTURE(Case.Name);
		FMassExpression Expr = Case.Build();
		CHECK(Expr.NumElements() == Case.NumElements);
		VerifyTokenSequence(Expr, Case.Tokens);
	}
}

// -----------------------------------------------------------------------
// Element order preservation
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementExpression::ElementOrderPreserved", "[Mass][ElementExpression]")
{
	FMassExpression Expr = (ElemA() && ElemB() && ElemC() && ElemD()).Compile(FMassNoCompileArguments{});
	INFO("the conjunction has 4 elements");
	REQUIRE(Expr.NumElements() == 4);
	INFO("element[0] is Float");
	CHECK(ElementExpressionTest::ElementType(Expr, 0) == FTestFragment_Float::StaticStruct());
	INFO("element[1] is Int");
	CHECK(ElementExpressionTest::ElementType(Expr, 1) == FTestFragment_Int::StaticStruct());
	INFO("element[2] is Bool");
	CHECK(ElementExpressionTest::ElementType(Expr, 2) == FTestFragment_Bool::StaticStruct());
	INFO("element[3] is Large");
	CHECK(ElementExpressionTest::ElementType(Expr, 3) == FTestFragment_Large::StaticStruct());
}

// -----------------------------------------------------------------------
// TMassElement<void> from raw pointer
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementExpression::VoidVariant", "[Mass][ElementExpression]")
{
	const UScriptStruct* StructPointer = FTestFragment_Float::StaticStruct();
	FMassExpression Expr = FMassExpressionBuilder(TMassElement(StructPointer)).Compile(FMassNoCompileArguments{});
	INFO("void variant has 1 element");
	REQUIRE(Expr.NumElements() == 1);
	INFO("void variant element is Float");
	CHECK(ElementExpressionTest::ElementType(Expr, 0) == FTestFragment_Float::StaticStruct());
}

// Not tokens do not add elements.
TEST_CASE("Mass::ElementExpression::NotDoesNotAddElements", "[Mass][ElementExpression]")
{
	FMassExpression ExprA = (!ElemA()).Compile(FMassNoCompileArguments{});
	FMassExpression ExprB = (!(ElemA() && ElemB())).Compile(FMassNoCompileArguments{});
	FMassExpression ExprC = (!ElemA() && !ElemB() && !ElemC()).Compile(FMassNoCompileArguments{});
	INFO("!A has 1 element");
	CHECK(ExprA.NumElements() == 1);
	INFO("!(A&&B) has 2 elements");
	CHECK(ExprB.NumElements() == 2);
	INFO("!A&&!B&&!C has 3 elements");
	CHECK(ExprC.NumElements() == 3);
}

// -----------------------------------------------------------------------
// FMassExpressionBuilder::IsEmpty()
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementExpression::BuilderIsEmpty", "[Mass][ElementExpression]")
{
	FMassExpressionBuilder Empty;
	INFO("Default builder is empty");
	CHECK(Empty.IsEmpty());

	FMassExpressionBuilder WithOne = ElemA();
	INFO("Builder with one element is not empty");
	CHECK_FALSE(WithOne.IsEmpty());

	FMassExpressionBuilder WithTwo = ElemA() && ElemB();
	INFO("Builder with two elements is not empty");
	CHECK_FALSE(WithTwo.IsEmpty());
}

// -----------------------------------------------------------------------
// TMassElement<void> in operator expressions
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementExpression::VoidVariantInOperator", "[Mass][ElementExpression]")
{
	const UScriptStruct* StructA = FTestFragment_Float::StaticStruct();
	const UScriptStruct* StructB = FTestFragment_Int::StaticStruct();

	// void && void
	FMassExpression ExprVoidVoid = (TMassElement(StructA) && TMassElement(StructB)).Compile(FMassNoCompileArguments{});
	INFO("void&&void has 2 elements");
	REQUIRE(ExprVoidVoid.NumElements() == 2);
	INFO("void&&void element[0] is Float");
	CHECK(ElementExpressionTest::ElementType(ExprVoidVoid, 0) == FTestFragment_Float::StaticStruct());
	INFO("void&&void element[1] is Int");
	CHECK(ElementExpressionTest::ElementType(ExprVoidVoid, 1) == FTestFragment_Int::StaticStruct());

	// typed && void
	FMassExpression ExprTypedVoid = (ElemA() && TMassElement(StructB)).Compile(FMassNoCompileArguments{});
	INFO("typed&&void has 2 elements");
	REQUIRE(ExprTypedVoid.NumElements() == 2);
	INFO("typed&&void element[1] is Int");
	CHECK(ElementExpressionTest::ElementType(ExprTypedVoid, 1) == FTestFragment_Int::StaticStruct());

	// !void
	FMassExpression ExprNotVoid = (!TMassElement(StructA)).Compile(FMassNoCompileArguments{});
	INFO("!void has 1 element");
	REQUIRE(ExprNotVoid.NumElements() == 1);
	INFO("!void has 1 token");
	REQUIRE(ExprNotVoid.GetTokens().Num() == 1);
	INFO("!void token[0] is Not");
	CHECK(ExprNotVoid.GetTokens()[0] == EMassExpressionToken::Not);
}

// -----------------------------------------------------------------------
// Empty-collector identity table
//
// An empty FMassExpressionBuilder is identity for && and ||, so the accumulator
// pattern (Acc = Acc && Elem) produces a well-formed expression rather than
// a dangling And/Or token.
// -----------------------------------------------------------------------

TEST_CASE("Mass::ElementExpression::IdentityTable", "[Mass][ElementExpression]")
{
	using T = EMassExpressionToken;
	const T And = T::And, Or = T::Or, SO = T::ScopeOpen, SC = T::ScopeClose;
	const FMassNoCompileArguments Args{};

	struct FCase
	{
		const ANSICHAR* Name;
		TFunction<FMassExpression()> Build;
		bool bExpectEmpty;
		int32 NumElements;
		TArray<T> Tokens;
		TArray<const UScriptStruct*> ElementTypes;  // empty means skip type check
	};

	const FCase Cases[] =
	{
		{
			"empty&&A",
			[&](){ return (FMassExpressionBuilder{} && ElemA()).Compile(Args); },
			false, 1, {},
			{ FTestFragment_Float::StaticStruct() }
		},
		{
			"empty||A",
			[&](){ return (FMassExpressionBuilder{} || ElemA()).Compile(Args); },
			false, 1, {},
			{ FTestFragment_Float::StaticStruct() }
		},
		{
			"accumulator&&",
			[&]()
			{
				FMassExpressionBuilder Acc;
				Acc = Acc && ElemA();
				Acc = Acc && ElemB();
				Acc = Acc && ElemC();
				return Acc.Compile(Args);
			},
			false, 3, {And, And},
			{ FTestFragment_Float::StaticStruct(), FTestFragment_Int::StaticStruct(), FTestFragment_Bool::StaticStruct() }
		},
		{
			"accumulator||",
			[&]()
			{
				FMassExpressionBuilder Acc;
				Acc = Acc || ElemA();
				Acc = Acc || ElemB();
				Acc = Acc || ElemC();
				return Acc.Compile(Args);
			},
			false, 3, {SO, Or, SC, Or},
			{ FTestFragment_Float::StaticStruct(), FTestFragment_Int::StaticStruct(), FTestFragment_Bool::StaticStruct() }
		},
		{
			"empty&&(A&&B)",
			[&]()
			{
				FMassExpressionBuilder AB = ElemA() && ElemB();
				return (FMassExpressionBuilder{} && AB).Compile(Args);
			},
			false, 2, {And}, {}
		},
		{
			"!empty",
			[&](){ return (!FMassExpressionBuilder{}).Compile(Args); },
			true, 0, {}, {}
		},
	};

	for (const FCase& Case : Cases)
	{
		CAPTURE(Case.Name);
		FMassExpression Expr = Case.Build();
		CHECK(Expr.IsEmpty() == Case.bExpectEmpty);
		CHECK(Expr.NumElements() == Case.NumElements);
		VerifyTokenSequence(Expr, Case.Tokens);
		if (Case.ElementTypes.Num() > 0)
		{
			VerifyElementTypes(Expr, Case.ElementTypes);
		}
	}
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
