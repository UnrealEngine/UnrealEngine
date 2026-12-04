// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/TypeExpressionQueries.h"

#include "Compiler/Ast/Expression.h"
#include "Compiler/BuiltInQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"

// 1 - initial version
static constexpr uint32 GTypeExpressionQueryVersion = 1;

static void RegisterTypeExpressionQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&TypeExpressionQuery, "TypeExpressionQuery")
		.SetVersion(GTypeExpressionQueryVersion);
}
static const FQueryRegistrar GTypeExpressionQueriesRegistrar(&RegisterTypeExpressionQueries);

// As the TypeAlias case of AnalyzeIdentifier and MaybeFunctionTypes of the legacy compiler
static void AnalyzeTypeIdentifier(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExprIdentifierUnresolved& Identifier, FTypeExpression& Result)
{
	if (Identifier.Context() || Identifier.Qualifier())
	{
		// TODO: a qualified identifier `(Qualifier:)Name` and a member `Context.Name` (AnalyzeIdentifier, AnalyzeQualifier).
		return;
	}

	// TODO: attributes on the identifier are an error (MaybeAppendAttributesNotAllowedError).

	Result.Resolved = Context.Execute(ResolveIdentifierQuery, Project, Scope, uLang::CUTF8String(Identifier._Symbol.GetText()));
	const FResolvedIdentifier& Resolved = *Result.Resolved.Get();

	if (Resolved.Kind == EResolvedKind::Declaration)
	{
		// TODO: a source type alias and its "depends on itself" error (RunDefinitionTask with _DeferredTypeTasks)
		// TODO: a class, interface, enum, union or type variable (CClass::GetTypeType and the like)
		return;
	}
	if (Resolved.Kind != EResolvedKind::BuiltIn)
	{
		// TODO: a module, nothing, or more than one definition: ErrSemantic_ExpectedType (GetFunctionTypes, AppendExpectedTypeGlitch)
		return;
	}

	const FBuiltInDefinition& BuiltIn = *Resolved.BuiltIn.Get();
	if (BuiltIn.Kind != EBuiltInKind::TypeAlias)
	{
		// TODO: an access level is an attribute class, so a type (CClass::GetTypeType)
		return;
	}
	if (BuiltIn.AliasType.Identity.IsZero())
	{
		// TODO: `string` and `type`, whose alias has no type yet (_stringAlias, _typeAlias)
		return;
	}

	// A built-in alias has one type for both (CTypeAlias::InitType in CreateGlobalTypeAlias).
	// TODO: the legacy compiler's types here are a CAliasType of the alias (CTypeAlias::InitType)
	Result.Kind = ETypeExpressionKind::IsType;
	Result.NegativeType = BuiltIn.AliasType;
	Result.PositiveType = BuiltIn.AliasType;
}

void TypeExpressionQuery(IQueryContext& Context, TOutputHandle<FTypeExpression> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, SAstNodeRef Expression)
{
	const VerseInc::CExpressionBase* Node = Expression.Get();
	check(Node != nullptr);

	FTypeExpression Result;
	if (Node->GetNodeType() == VerseInc::EAstNodeType::Identifier_Unresolved)
	{
		AnalyzeTypeIdentifier(Context, Project, Scope, static_cast<const VerseInc::CExprIdentifierUnresolved&>(*Node), Result);
	}

	// TODO: type formers, macros, functions in type position and ErrSemantic_ExpectedType
	// (AnalyzeExpressionAst with WithResultIsUsedAsType, MaybeFunctionTypes, GetFunctionTypes)

	OutHandle.Finalize(MoveTemp(Result));
}
