// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/DataDefinitionQueries.h"

#include "Compiler/Ast/Expression.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

// 1 - initial version
static constexpr uint32 GDataDefinitionTypeQueryVersion = 1;

// 1 - initial version
static constexpr uint32 GDataDefinitionValueQueryVersion = 1;

static void RegisterDataDefinitionQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&DataDefinitionTypeQuery, "DataDefinitionTypeQuery")
		.SetVersion(GDataDefinitionTypeQueryVersion);

	Session.RegisterQuery(&DataDefinitionValueQuery, "DataDefinitionValueQuery")
		.SetVersion(GDataDefinitionValueQueryVersion);
}
static const FQueryRegistrar GDataDefinitionQueriesRegistrar(&RegisterDataDefinitionQueries);

// As the AnalyzeType task of AnalyzeDataDefinition of the legacy compiler, and the branches for a definition with no value domain
void DataDefinitionTypeQuery(IQueryContext& Context, TOutputHandle<FDataDefinitionType> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FDeclaration> Definition)
{
	const FDeclaration& Declaration = *Definition.Get();
	check(Declaration.Kind == EDeclarationKind::Data);

	const VerseInc::CExpressionBase* Node = Declaration.Node.Get();
	check(Node != nullptr && Node->GetNodeType() == VerseInc::EAstNodeType::Definition);
	const VerseInc::CExprDefinition& DefinitionNode = static_cast<const VerseInc::CExprDefinition&>(*Node);
	const VerseInc::CExpressionBase* ValueDomain = DefinitionNode.ValueDomain().Get();

	// The identifier the definition names, as DeclarationQuery finds it
	const VerseInc::CExpressionBase* Element = DefinitionNode.Element().Get();
	if (Element->GetNodeType() == VerseInc::EAstNodeType::Definition_Var)
	{
		Element = static_cast<const VerseInc::CExprVar&>(*Element).Operand().Get();
	}
	else if (Element->GetNodeType() == VerseInc::EAstNodeType::Definition_Live)
	{
		Element = static_cast<const VerseInc::CExprLive&>(*Element).Operand().Get();
	}
	check(Element->GetNodeType() == VerseInc::EAstNodeType::Identifier_Unresolved);
	const bool bExtensionField = static_cast<const VerseInc::CExprIdentifierUnresolved&>(*Element).Context().IsValid();

	// TODO: data members of classes, structs and interfaces (AnalyzeDataDefinition in a class scope)

	FDataDefinitionType Result;
	if (bExtensionField)
	{
		// TODO: `(Lhs).Name:t` is ErrSemantic_Unimplemented and no data member (AnalyzeDataDefinition, LSA:21296-21304)
	}
	else if (ValueDomain == nullptr)
	{
		// Not reached for a module's declaration, which is a type alias with no value domain.
		// TODO: ErrSemantic_MutableMissingType for `var` and `live`, ErrSemantic_ExpectedType in a class or other non-control scope,
		// and inference from the initializer for a local (the branches after AnalyzeType in AnalyzeDataDefinition)
	}
	else
	{
		Result.ValueDomain = Context.Execute(TypeExpressionQuery, Project, Declaration.Parent, MakeAstNodeRef(Declaration.Node, *ValueDomain));
		const FTypeExpression& TypeExpression = *Result.ValueDomain.Get();

		if (TypeExpression.Kind != ETypeExpressionKind::IsType)
		{
			// TODO: not handled, or not a type: the unknown type (GetFunctionTypes, GetDefaultUnknownType)
		}
		else if (Declaration.bVar || Declaration.bLive)
		{
			// TODO: `var` and `live`: pointer and reference types and their checks (GetOrCreatePointerType, GetOrCreateReferenceType in AnalyzeType)
		}
		else
		{
			// TODO: an externally writable persistent map has its negative value type made `false` (IsExternallyWritable, GetPersistenceExternalAccess)
			// TODO: an attribute class is not a type of data (ValidateNonAttributeType)
			Result.Kind = EDataDefinitionTypeKind::HasType;
			Result.NegativeType = TypeExpression.NegativeType;
			Result.PositiveType = TypeExpression.PositiveType;
		}
	}

	OutHandle.Finalize(MoveTemp(Result));
}

// As the AnalyzeValueExpression task of AnalyzeDataDefinition of the legacy compiler (LSA:21550), and AnalyzeNumberLiteral (LSA:12375)
void DataDefinitionValueQuery(IQueryContext& Context, TOutputHandle<FDataDefinitionValue> OutHandle, TQueryHandle<FDeclaration> Definition)
{
	const FDeclaration& Declaration = *Definition.Get();
	check(Declaration.Kind == EDeclarationKind::Data);

	const VerseInc::CExpressionBase* Node = Declaration.Node.Get();
	check(Node != nullptr && Node->GetNodeType() == VerseInc::EAstNodeType::Definition);
	const VerseInc::CExpressionBase* Value = static_cast<const VerseInc::CExprDefinition&>(*Node).Value().Get();

	// A `-` on a number literal folds into it, and two of them fold away (AnalyzeUnaryArithmetic, LSA:16855)
	bool bNegative = false;
	while (Value != nullptr && Value->GetNodeType() == VerseInc::EAstNodeType::Invoke_UnaryArithmetic)
	{
		const VerseInc::CExprUnaryArithmetic& Negation = static_cast<const VerseInc::CExprUnaryArithmetic&>(*Value);
		check(Negation.Op() == VerseInc::CExprUnaryArithmetic::EOp::Negate);
		bNegative = !bNegative;
		Value = Negation.Operand().Get();
	}

	FDataDefinitionValue Result;
	if (Value == nullptr)
	{
		// TODO: ErrSemantic_MissingValueInitializer in a module or control scope, ErrSemantic_MissingFinalFieldInitializer (LSA:21669-21691)
	}
	else if (Declaration.bVar || Declaration.bLive)
	{
		// TODO: `var` and `live`: the value is of the pointer's value type and is wrapped in a CExprNewPointer, with a capture scope for `live`
	}
	else if (Value->GetNodeType() != VerseInc::EAstNodeType::Literal_Number)
	{
		// TODO: every other expression (AnalyzeExpressionAst). A `-` on one is a call of the negation operator.
	}
	else
	{
		const VerseInc::CExprNumber& Number = static_cast<const VerseInc::CExprNumber&>(*Value);
		if (!Number._bIsFloat)
		{
			// The negative side has one more
			const uint64 MaxMagnitude = static_cast<uint64>(MAX_int64) + (bNegative ? 1 : 0);
			if (Number._bOverflowed || Number._Magnitude > MaxMagnitude)
			{
				// TODO: ErrSemantic_IntegerLiteralOutOfRange
			}
			else
			{
				// TODO: WarnSemantic_DeprecatedOctalLiteral if _bLegacyOctalUsed
				const FIntBound Bound{true, static_cast<int64>(bNegative ? ~Number._Magnitude + 1 : Number._Magnitude)};
				Result.Kind = EDataDefinitionValueKind::NumberLiteral;
				Result.IntValue = Bound.Value;
				Result.Type = Context.Execute(IntTypeQuery, Bound, Bound);
			}
		}
		else if (Number._FloatFormat != VerseInc::CExprNumber::EFloatFormat::F64)
		{
			// TODO: ErrSemantic_Unsupported: a rational literal, or a float format that is not f64
		}
		else if (Number._bFloatOutOfRange)
		{
			// TODO: ErrSemantic_FloatLiteralOutOfRange
		}
		else
		{
			Result.Kind = EDataDefinitionValueKind::NumberLiteral;
			Result.bFloat = true;
			Result.FloatValue = bNegative ? -Number._FloatValue : Number._FloatValue;
			Result.Type = Context.Execute(FloatTypeQuery, Result.FloatValue, Result.FloatValue);
		}
	}

	// TODO: the definition's type applied to the value: the constraint and the CExprInvokeType (ApplyTypeToExpression, LSA:21641)
	// TODO: the effects of the value (RequireEffects), ErrSemantic_ExpectedExternal in an external package, ValidateControlFlow

	OutHandle.Finalize(MoveTemp(Result));
}
