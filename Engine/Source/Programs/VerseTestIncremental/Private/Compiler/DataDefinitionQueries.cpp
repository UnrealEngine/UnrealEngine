// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/DataDefinitionQueries.h"

#include "Compiler/Ast/Expression.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

// 1 - initial version
static constexpr uint32 GDataDefinitionTypeQueryVersion = 1;

static void RegisterDataDefinitionQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&DataDefinitionTypeQuery, "DataDefinitionTypeQuery")
		.SetVersion(GDataDefinitionTypeQueryVersion);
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
