// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MassElementExpression.h"
#include "MassEntityTestTypes.h"
#include "MassElementExpressionTestCommon.h"

#define LOCTEXT_NAMESPACE "MassElementExpressionTests"

namespace FMassElementExpressionTest
{
	using namespace UE::Mass;
	using namespace MassElementExpressionTestCommon;

	// Returns the UScriptStruct* stored at element Index in the compiled expression.
	static const UScriptStruct* ElementType(const FMassExpression& Expr, int32 Index)
	{
		return static_cast<const FMassDefaultElementBase&>(Expr.GetElement(Index)).Type.Get();
	}

	// -----------------------------------------------------------------------
	// Empty / single element
	// -----------------------------------------------------------------------

	struct FExpr_DefaultIsEmpty : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FMassExpression Expr;
			AITEST_TRUE("Default-constructed expression must be empty", Expr.IsEmpty());
			AITEST_EQUAL("Default-constructed expression has 0 elements", Expr.NumElements(), 0);
			AITEST_EQUAL("Default-constructed expression has 0 tokens",   Expr.GetTokens().Num(), 0);
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_DefaultIsEmpty, "System.Mass.ElementExpression.DefaultIsEmpty");

	struct FExpr_SingleElement : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FMassExpression Expr = FMassExpressionBuilder(ElemA()).Compile(FMassNoCompileArguments{});
			AITEST_FALSE("Single-element expression is not empty", Expr.IsEmpty());
			AITEST_EQUAL("Single-element expression has 1 element", Expr.NumElements(), 1);
			AITEST_EQUAL("Single-element expression has 0 tokens",  Expr.GetTokens().Num(), 0);
			AITEST_EQUAL("Element 0 is FTestFragment_Float", ElementType(Expr, 0), FTestFragment_Float::StaticStruct());
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_SingleElement, "System.Mass.ElementExpression.SingleElement");

	// -----------------------------------------------------------------------
	// Structural expression table (Task 50c)
	//
	// Each case verifies element count and token sequence for a given builder
	// expression.  Operator semantics are in the truth-table fixtures in
	// MassElementExpressionMatcherTests.cpp.
	// -----------------------------------------------------------------------

	struct FExpr_StructureTable : FAITestBase
	{
		virtual bool InstantTest() override
		{
			using T = EMassExpressionToken;
			const T And = T::And, Or = T::Or, Not = T::Not, SO = T::ScopeOpen, SC = T::ScopeClose;
			const FMassNoCompileArguments Args{};

			struct FCase
			{
				const TCHAR* Name;
				TFunction<FMassExpression()> Build;
				int32 NumElements;
				TArray<T> Tokens;
			};

			// operator&&(FCollector, T) appends And without scope wrapping.
			// operator||(FCollector, T) wraps the existing collector when it has >1 element.
			const FCase Cases[] =
			{
				{ TEXT("A&&B"),           [&](){ return (ElemA() && ElemB()).Compile(Args); }, 2, {And} },
				{ TEXT("A||B"),           [&](){ return (ElemA() || ElemB()).Compile(Args); }, 2, {Or} },
				{ TEXT("A&&B&&C"),        [&](){ return (ElemA() && ElemB() && ElemC()).Compile(Args); }, 3, {And, And} },
				{ TEXT("A||B||C"),        [&](){ return (ElemA() || ElemB() || ElemC()).Compile(Args); }, 3, {SO, Or, SC, Or} },
				{ TEXT("(A||B)&&C"),      [&](){ return ((ElemA() || ElemB()) && ElemC()).Compile(Args); }, 3, {Or, And} },
				{ TEXT("A&&(B||C)"),      [&](){ return (ElemA() && (ElemB() || ElemC())).Compile(Args); }, 3, {And, SO, Or, SC} },
				{ TEXT("(A||B)&&(C||D)"), [&](){ return ((ElemA() || ElemB()) && (ElemC() || ElemD())).Compile(Args); }, 4, {SO, Or, SC, And, SO, Or, SC} },
				{ TEXT("A&&(B||C)&&D"),   [&](){ return (ElemA() && (ElemB() || ElemC()) && ElemD()).Compile(Args); }, 4, {And, SO, Or, SC, And} },
				{ TEXT("!A"),             [&](){ return (!ElemA()).Compile(Args); }, 1, {Not} },
				{ TEXT("!A&&B"),          [&](){ return (!ElemA() && ElemB()).Compile(Args); }, 2, {Not, And} },
				{ TEXT("A&&!B"),          [&](){ return (ElemA() && !ElemB()).Compile(Args); }, 2, {And, Not} },
				{ TEXT("!(A||B)"),        [&](){ return (!(ElemA() || ElemB())).Compile(Args); }, 2, {Not, SO, Or, SC} },
				{ TEXT("!(A&&B)"),        [&](){ return (!(ElemA() && ElemB())).Compile(Args); }, 2, {Not, SO, And, SC} },
				{ TEXT("!A||!B"),         [&](){ return (!ElemA() || !ElemB()).Compile(Args); }, 2, {Not, Or, Not} },
				{ TEXT("!A&&!B"),         [&](){ return (!ElemA() && !ElemB()).Compile(Args); }, 2, {Not, And, Not} },
				{ TEXT("A&&!(B||C)"),     [&](){ return (ElemA() && !(ElemB() || ElemC())).Compile(Args); }, 3, {And, SO, Not, SO, Or, SC, SC} },
				{ TEXT("A||(B&&C)"),      [&](){ return (ElemA() || (ElemB() && ElemC())).Compile(Args); }, 3, {Or, SO, And, SC} },
				{ TEXT("(A&&B)||(C&&D)"), [&](){ return ((ElemA() && ElemB()) || (ElemC() && ElemD())).Compile(Args); }, 4, {SO, And, SC, Or, SO, And, SC} },
			};

			bool bOK = true;
			for (const FCase& Case : Cases)
			{
				FMassExpression Expr = Case.Build();
				bOK &= GetTestRunner().TestEqual(*FString::Printf(TEXT("%s NumElements"), Case.Name), Expr.NumElements(), Case.NumElements);
				bOK &= VerifyTokenSequence(GetTestRunner(), Expr, Case.Tokens);
			}
			return bOK;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_StructureTable, "System.Mass.ElementExpression.StructureTable");

	// -----------------------------------------------------------------------
	// Element order preservation
	// -----------------------------------------------------------------------

	struct FExpr_ElementOrderPreserved : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FMassExpression Expr = (ElemA() && ElemB() && ElemC() && ElemD()).Compile(FMassNoCompileArguments{});
			AITEST_EQUAL("element[0] is Float", ElementType(Expr, 0), FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("element[1] is Int",   ElementType(Expr, 1), FTestFragment_Int::StaticStruct());
			AITEST_EQUAL("element[2] is Bool",  ElementType(Expr, 2), FTestFragment_Bool::StaticStruct());
			AITEST_EQUAL("element[3] is Large", ElementType(Expr, 3), FTestFragment_Large::StaticStruct());
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_ElementOrderPreserved, "System.Mass.ElementExpression.ElementOrderPreserved");

	// -----------------------------------------------------------------------
	// TMassElement<void> from raw pointer
	// -----------------------------------------------------------------------

	struct FExpr_VoidVariant : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const UScriptStruct* StructPointer = FTestFragment_Float::StaticStruct();
			FMassExpression Expr = FMassExpressionBuilder(TMassElement(StructPointer)).Compile(FMassNoCompileArguments{});
			AITEST_EQUAL("void variant has 1 element",    Expr.NumElements(), 1);
			AITEST_EQUAL("void variant element is Float", ElementType(Expr, 0), FTestFragment_Float::StaticStruct());
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_VoidVariant, "System.Mass.ElementExpression.VoidVariant");

	// Not tokens do not add elements.
	struct FExpr_NotDoesNotAddElements : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FMassExpression ExprA = (!ElemA()).Compile(FMassNoCompileArguments{});
			FMassExpression ExprB = (!(ElemA() && ElemB())).Compile(FMassNoCompileArguments{});
			FMassExpression ExprC = (!ElemA() && !ElemB() && !ElemC()).Compile(FMassNoCompileArguments{});
			AITEST_EQUAL("!A has 1 element",          ExprA.NumElements(), 1);
			AITEST_EQUAL("!(A&&B) has 2 elements",    ExprB.NumElements(), 2);
			AITEST_EQUAL("!A&&!B&&!C has 3 elements", ExprC.NumElements(), 3);
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_NotDoesNotAddElements, "System.Mass.ElementExpression.NotDoesNotAddElements");

	// -----------------------------------------------------------------------
	// FMassExpressionBuilder::IsEmpty()
	// -----------------------------------------------------------------------

	struct FExpr_BuilderIsEmpty : FAITestBase
	{
		virtual bool InstantTest() override
		{
			FMassExpressionBuilder Empty;
			AITEST_TRUE("Default builder is empty",             Empty.IsEmpty());

			FMassExpressionBuilder WithOne = ElemA();
			AITEST_FALSE("Builder with one element is not empty", WithOne.IsEmpty());

			FMassExpressionBuilder WithTwo = ElemA() && ElemB();
			AITEST_FALSE("Builder with two elements is not empty", WithTwo.IsEmpty());
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_BuilderIsEmpty, "System.Mass.ElementExpression.BuilderIsEmpty");

	// -----------------------------------------------------------------------
	// TMassElement<void> in operator expressions
	// -----------------------------------------------------------------------

	struct FExpr_VoidVariantInOperator : FAITestBase
	{
		virtual bool InstantTest() override
		{
			const UScriptStruct* StructA = FTestFragment_Float::StaticStruct();
			const UScriptStruct* StructB = FTestFragment_Int::StaticStruct();

			// void && void
			FMassExpression ExprVoidVoid = (TMassElement(StructA) && TMassElement(StructB)).Compile(FMassNoCompileArguments{});
			AITEST_EQUAL("void&&void has 2 elements",      ExprVoidVoid.NumElements(), 2);
			AITEST_EQUAL("void&&void element[0] is Float", ElementType(ExprVoidVoid, 0), FTestFragment_Float::StaticStruct());
			AITEST_EQUAL("void&&void element[1] is Int",   ElementType(ExprVoidVoid, 1), FTestFragment_Int::StaticStruct());

			// typed && void
			FMassExpression ExprTypedVoid = (ElemA() && TMassElement(StructB)).Compile(FMassNoCompileArguments{});
			AITEST_EQUAL("typed&&void has 2 elements",     ExprTypedVoid.NumElements(), 2);
			AITEST_EQUAL("typed&&void element[1] is Int",  ElementType(ExprTypedVoid, 1), FTestFragment_Int::StaticStruct());

			// !void
			FMassExpression ExprNotVoid = (!TMassElement(StructA)).Compile(FMassNoCompileArguments{});
			AITEST_EQUAL("!void has 1 element",   ExprNotVoid.NumElements(), 1);
			AITEST_EQUAL("!void has 1 token",     ExprNotVoid.GetTokens().Num(), 1);
			AITEST_EQUAL("!void token[0] is Not", ExprNotVoid.GetTokens()[0], EMassExpressionToken::Not);
			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_VoidVariantInOperator, "System.Mass.ElementExpression.VoidVariantInOperator");

	// -----------------------------------------------------------------------
	// Empty-collector identity table (Task 50d)
	//
	// An empty FMassExpressionBuilder is identity for && and ||, so the accumulator
	// pattern (Acc = Acc && Elem) produces a well-formed expression rather than
	// a dangling And/Or token.
	// -----------------------------------------------------------------------

	struct FExpr_IdentityTable : FAITestBase
	{
		virtual bool InstantTest() override
		{
			using T = EMassExpressionToken;
			const T And = T::And, Or = T::Or, SO = T::ScopeOpen, SC = T::ScopeClose;
			const FMassNoCompileArguments Args{};

			struct FCase
			{
				const TCHAR* Name;
				TFunction<FMassExpression()> Build;
				bool bExpectEmpty;
				int32 NumElements;
				TArray<T> Tokens;
				TArray<const UScriptStruct*> ElementTypes;  // empty means skip type check
			};

			const FCase Cases[] =
			{
				{
					TEXT("empty&&A"),
					[&](){ return (FMassExpressionBuilder{} && ElemA()).Compile(Args); },
					false, 1, {},
					{ FTestFragment_Float::StaticStruct() }
				},
				{
					TEXT("empty||A"),
					[&](){ return (FMassExpressionBuilder{} || ElemA()).Compile(Args); },
					false, 1, {},
					{ FTestFragment_Float::StaticStruct() }
				},
				{
					TEXT("accumulator&&"),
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
					TEXT("accumulator||"),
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
					TEXT("empty&&(A&&B)"),
					[&]()
					{
						FMassExpressionBuilder AB = ElemA() && ElemB();
						return (FMassExpressionBuilder{} && AB).Compile(Args);
					},
					false, 2, {And}, {}
				},
				{
					TEXT("!empty"),
					[&](){ return (!FMassExpressionBuilder{}).Compile(Args); },
					true, 0, {}, {}
				},
			};

			bool bOK = true;
			for (const FCase& Case : Cases)
			{
				FMassExpression Expr = Case.Build();
				bOK &= GetTestRunner().TestEqual(*FString::Printf(TEXT("%s IsEmpty"), Case.Name), Expr.IsEmpty(), Case.bExpectEmpty);
				bOK &= GetTestRunner().TestEqual(*FString::Printf(TEXT("%s NumElements"), Case.Name), Expr.NumElements(), Case.NumElements);
				bOK &= VerifyTokenSequence(GetTestRunner(), Expr, Case.Tokens);
				if (Case.ElementTypes.Num() > 0)
				{
					bOK &= VerifyElementTypes(GetTestRunner(), Expr, Case.ElementTypes);
				}
			}
			return bOK;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FExpr_IdentityTable, "System.Mass.ElementExpression.IdentityTable");

} // namespace FMassElementExpressionTest

#undef LOCTEXT_NAMESPACE
