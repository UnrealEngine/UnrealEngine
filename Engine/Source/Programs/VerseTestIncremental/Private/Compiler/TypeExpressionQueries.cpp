// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/TypeExpressionQueries.h"

#include "Compiler/Ast/Expression.h"
#include "Compiler/BuiltInQueries.h"
#include "Compiler/DeclarationQueries.h"
#include "Compiler/Legacy/Parser/ReservedSymbols.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"

// 1 - initial version
// 2 - an array type former
// 3 - a map type former
// 4 - every built-in type alias has a type
// 5 - an option type former and a call of `tuple`
static constexpr uint32 GTypeExpressionQueryVersion = 5;

struct FTypeExpressionWords
{
	/** The callee of a tuple type */
	uLang::CUTF8String TupleCall;
};
NESS_REFLECT_STRUCT(, FTypeExpressionWords, void, TupleCall);

// From the reserved symbols of the legacy compiler
static FTypeExpressionWords MakeTypeExpressionWords()
{
	FTypeExpressionWords Words;
	Words.TupleCall = uLang::CUTF8String(VerseLegacy::GetReservedSymbol(VerseLegacy::EReservedSymbol::Tuple));

	return Words;
}

static void RegisterTypeExpressionQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&TypeExpressionQuery, "TypeExpressionQuery")
		.AddVersion(GTypeExpressionQueryVersion)
		.AddData(MakeTypeExpressionWords());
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
	if (BuiltIn.Kind != EDefinitionKind::TypeAlias)
	{
		// TODO: an access level is an attribute class, so a type (CClass::GetTypeType)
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
	Result.NegativeType = Context.Execute(ArrayTypeQuery, Element.NegativeType);
	Result.PositiveType = Context.Execute(ArrayTypeQuery, Element.PositiveType);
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
	Result.NegativeType = Context.Execute(MapTypeQuery, Key.NegativeType, Value.NegativeType);
	Result.PositiveType = Context.Execute(MapTypeQuery, Key.PositiveType, Value.PositiveType);
}

static void AnalyzeOptionTypeFormer(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExprOptionTypeFormer& Former, FTypeExpression& Result)
{
	FTypeExpression Value;
	AnalyzeTypeExpression(Context, Project, Scope, *Former.GetInnerTypeAst(), Value);
	if (Value.Kind != ETypeExpressionKind::IsType)
	{
		// TODO: not handled, or not a type: ErrSemantic_NamedOrOptNonType for a `?named` argument, else ErrSemantic_ExpectedType (MaybeFunctionTypes)
		return;
	}

	// TODO: an attribute class is not a type of value (ValidateNonAttributeType)
	Result.Kind = ETypeExpressionKind::IsType;
	Result.NegativeType = Context.Execute(OptionTypeQuery, Value.NegativeType);
	Result.PositiveType = Context.Execute(OptionTypeQuery, Value.PositiveType);
}

static void AnalyzeTupleType(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExprInvocation& Invocation, FTypeExpression& Result)
{
	// TODO: square brackets are an error, and the type is made anyway (ErrSemantic_IncompatibleFailure)

	// One element, or a tuple of them
	TArray<const VerseInc::CExpressionBase*> ElementNodes;
	const VerseInc::CExpressionBase& Argument = *Invocation.GetArgument();
	if (Argument.GetNodeType() == VerseInc::EAstNodeType::Invoke_MakeTuple)
	{
		for (const uLang::TSRef<VerseInc::CExpressionBase>& SubExpr : static_cast<const VerseInc::CExprMakeTuple&>(Argument).GetSubExprs())
		{
			ElementNodes.Add(SubExpr.Get());
		}
	}
	else
	{
		ElementNodes.Add(&Argument);
	}

	FTypeList NegativeTypes;
	FTypeList PositiveTypes;
	for (const VerseInc::CExpressionBase* ElementNode : ElementNodes)
	{
		FTypeExpression Element;
		AnalyzeTypeExpression(Context, Project, Scope, *ElementNode, Element);
		if (Element.Kind != ETypeExpressionKind::IsType)
		{
			// TODO: not handled, or not a type: ErrSemantic_ExpectedType (GetTypeTypes)
			return;
		}

		NegativeTypes.Types.Add(Element.NegativeType);
		PositiveTypes.Types.Add(Element.PositiveType);
	}

	// TODO: an attribute class is not a type of element (ValidateNonAttributeType)
	Result.Kind = ETypeExpressionKind::IsType;
	Result.NegativeType = Context.Execute(TupleTypeQuery, MoveTemp(NegativeTypes));
	Result.PositiveType = Context.Execute(TupleTypeQuery, MoveTemp(PositiveTypes));
}

static void AnalyzeTypeInvocation(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const TQueryHandle<FModuleParts>& Scope, const VerseInc::CExprInvocation& Invocation, FTypeExpression& Result)
{
	const VerseInc::CExpressionBase* Callee = Invocation.GetCallee().Get();
	if (Callee == nullptr || !VerseInc::IsPlainIdentifier(*Callee, Context.GetQueryData<FTypeExpressionWords>()->TupleCall))
	{
		// TODO: `subtype` and the `castable_subtype` family (AnalyzeSubtype), and other calls in type position
		return;
	}

	AnalyzeTupleType(Context, Project, Scope, Invocation, Result);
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
	case VerseInc::EAstNodeType::Invoke_OptionFormer:
		AnalyzeOptionTypeFormer(Context, Project, Scope, static_cast<const VerseInc::CExprOptionTypeFormer&>(Node), Result);
		break;
	case VerseInc::EAstNodeType::Invoke_Invocation:
		AnalyzeTypeInvocation(Context, Project, Scope, static_cast<const VerseInc::CExprInvocation&>(Node), Result);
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
