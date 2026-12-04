// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/TypeExpressionQueries.h"

#include "Compiler/Ast/Expression.h"
#include "Compiler/BuiltInQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"

// 1 - initial version
// 2 - an array type former
// 3 - a map type former
static constexpr uint32 GTypeExpressionQueryVersion = 3;

static void RegisterTypeExpressionQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&TypeExpressionQuery, "TypeExpressionQuery")
		.SetVersion(GTypeExpressionQueryVersion);
}
static const FQueryRegistrar GTypeExpressionQueriesRegistrar(&RegisterTypeExpressionQueries);

static void AnalyzeTypeExpression(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExpressionBase& Node, FTypeExpression& Result);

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

static void AnalyzeArrayTypeFormer(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExprArrayTypeFormer& Former, FTypeExpression& Result)
{
	FTypeExpression Element;
	AnalyzeTypeExpression(Context, Project, Scope, *Former.GetInnerTypeAst(), Element);
	if (Element.Kind != ETypeExpressionKind::IsType)
	{
		// TODO: not handled, or not a type: ErrSemantic_ExpectedType (GetTypeTypes)
		return;
	}

	// TODO: an attribute class is not a type of element (ValidateNonAttributeType)
	Result.Kind = ETypeExpressionKind::IsType;
	Result.NegativeType = Context.Execute(ArrayTypeQuery, TLazyQueryHandle<FType>(Element.NegativeType));
	Result.PositiveType = Context.Execute(ArrayTypeQuery, TLazyQueryHandle<FType>(Element.PositiveType));
}

static void AnalyzeMapTypeFormer(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExprMapTypeFormer& Former, FTypeExpression& Result)
{
	if (Former.KeyTypeAsts().Num() != 1)
	{
		// TODO: ErrSemantic_IncompatibleArgument, "Map type constructor expects exactly one key type argument"
		return;
	}

	FTypeExpression Key;
	AnalyzeTypeExpression(Context, Project, Scope, *Former.KeyTypeAsts()[0], Key);

	FTypeExpression Value;
	AnalyzeTypeExpression(Context, Project, Scope, *Former.ValueTypeAst(), Value);

	if (Key.Kind != ETypeExpressionKind::IsType || Value.Kind != ETypeExpressionKind::IsType)
	{
		// TODO: not handled, or not a type: ErrSemantic_ExpectedType (GetTypeTypes)
		return;
	}

	// TODO: an attribute class is not a type of key or value (ValidateNonAttributeType)
	// TODO: a key that is not comparable is an error (ValidateMapKeyType)
	Result.Kind = ETypeExpressionKind::IsType;
	Result.NegativeType = Context.Execute(MapTypeQuery, TLazyQueryHandle<FType>(Key.NegativeType), TLazyQueryHandle<FType>(Value.NegativeType));
	Result.PositiveType = Context.Execute(MapTypeQuery, TLazyQueryHandle<FType>(Key.PositiveType), TLazyQueryHandle<FType>(Value.PositiveType));
}

PRAGMA_DISABLE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS
static void AnalyzeTypeExpression(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExpressionBase& Node, FTypeExpression& Result)
{
	switch (Node.GetNodeType())
	{
	case VerseInc::EAstNodeType::Identifier_Unresolved:
		AnalyzeTypeIdentifier(Context, Project, Scope, static_cast<const VerseInc::CExprIdentifierUnresolved&>(Node), Result);
		break;
	case VerseInc::EAstNodeType::Invoke_ArrayFormer:
		AnalyzeArrayTypeFormer(Context, Project, Scope, static_cast<const VerseInc::CExprArrayTypeFormer&>(Node), Result);
		break;
	case VerseInc::EAstNodeType::Invoke_MapFormer:
		AnalyzeMapTypeFormer(Context, Project, Scope, static_cast<const VerseInc::CExprMapTypeFormer&>(Node), Result);
		break;
	default:
		// TODO: the other type formers, macros, functions in type position and ErrSemantic_ExpectedType (MaybeFunctionTypes, GetFunctionTypes)
		break;
	}
}
PRAGMA_RESTORE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS

void TypeExpressionQuery(IQueryContext& Context, TOutputHandle<FTypeExpression> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, SAstNodeRef Expression)
{
	const VerseInc::CExpressionBase* Node = Expression.Get();
	check(Node != nullptr);

	FTypeExpression Result;
	AnalyzeTypeExpression(Context, Project, Scope, *Node, Result);

	OutHandle.Finalize(MoveTemp(Result));
}
