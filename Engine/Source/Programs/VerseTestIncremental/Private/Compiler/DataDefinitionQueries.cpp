// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/DataDefinitionQueries.h"

#include "Compiler/Ast/Expression.h"
#include "Compiler/GlitchQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

// 1 - initial version
static constexpr uint32 GDataDefinitionTypeQueryVersion = 1;

// 1 - initial version
// 2 - reports the glitches of a number literal and of a definition with no value, in a glitch list that is the output's metadata.
//     A value it reports an error of has the kind Error.
static constexpr uint32 GDataDefinitionValueQueryVersion = 2;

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
	FGlitchList Glitches;
	if (Value == nullptr)
	{
		// TODO: in a type scope there is no glitch, but ErrSemantic_MissingFinalFieldInitializer for a final data member (LSA:21669-21691)
		ReportGlitch(Glitches, *Node, VerseLegacy::EDiagnostic::ErrSemantic_MissingValueInitializer,
			"Data definitions at this scope must be initialized with a value.");
		Result.Kind = EDataDefinitionValueKind::Error;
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
			// Before the range check, as AnalyzeNumberLiteral
			if (Number._bLegacyOctalUsed)
			{
				ReportGlitch(Glitches, Number, VerseLegacy::EDiagnostic::WarnSemantic_DeprecatedOctalLiteral);
			}

			// The negative side has one more
			const uint64 MaxMagnitude = static_cast<uint64>(MAX_int64) + (bNegative ? 1 : 0);
			if (Number._bOverflowed || Number._Magnitude > MaxMagnitude)
			{
				ReportGlitch(Glitches, Number, VerseLegacy::EDiagnostic::ErrSemantic_IntegerLiteralOutOfRange,
					uLang::CUTF8String("Integer literal must be in the range %lld to %lld.", static_cast<long long>(MIN_int64), static_cast<long long>(MAX_int64)));
				Result.Kind = EDataDefinitionValueKind::Error;
			}
			else
			{
				const FIntBound Bound{true, static_cast<int64>(bNegative ? ~Number._Magnitude + 1 : Number._Magnitude)};
				Result.Kind = EDataDefinitionValueKind::NumberLiteral;
				Result.IntValue = Bound.Value;
				Result.Type = Context.Execute(IntTypeQuery, Bound, Bound);
			}
		}
		else if (Number._FloatFormat != VerseInc::CExprNumber::EFloatFormat::F64)
		{
			// AnalyzeNumberLiteral has another message for a float with no format, a rational. The parser makes none.
			check(Number._FloatFormat != VerseInc::CExprNumber::EFloatFormat::Unspecified);
			ReportGlitch(Glitches, Number, VerseLegacy::EDiagnostic::ErrSemantic_Unsupported,
				"Unsupported float format, only 'f64' is supported");
			Result.Kind = EDataDefinitionValueKind::Error;
		}
		else if (Number._bFloatOutOfRange)
		{
			ReportGlitch(Glitches, Number, VerseLegacy::EDiagnostic::ErrSemantic_FloatLiteralOutOfRange,
				"Float literal must be smaller than 1.7976931348623158e+308.");
			Result.Kind = EDataDefinitionValueKind::Error;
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

	FinalizeWithGlitches(OutHandle, MoveTemp(Result), MoveTemp(Glitches));
}
