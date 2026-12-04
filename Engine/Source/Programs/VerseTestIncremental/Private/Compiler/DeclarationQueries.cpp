// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/DeclarationQueries.h"

#include "Compiler/Ast/Expression.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/Common/Text/UTF8StringView.h"
#include "Compiler/Legacy/Parser/ReservedSymbols.h"

// 1 - initial version
// 2 - takes the module the member is in, and outputs it
static const FQueryRegistration GDeclarationQueryRegistration(&DeclarationQuery, "DeclarationQuery", 2);
// 1 - initial version
// 2 - takes the module the snippet is in
static const FQueryRegistration GSnippetDeclarationsQueryRegistration(&SnippetDeclarationsQuery, "SnippetDeclarationsQuery", 2);
// 1 - initial version
static const FQueryRegistration GModuleMembersQueryRegistration(&ModuleMembersQuery, "ModuleMembersQuery", 1);

const char* ToString(EDeclarationKind Kind)
{
	switch (Kind)
	{
	case EDeclarationKind::NotADefinition: return "not a definition";
	case EDeclarationKind::NotDefinable: return "not definable";
	case EDeclarationKind::Using: return "using";
	case EDeclarationKind::Block: return "block";
	case EDeclarationKind::AssertKeep: return "assert keep";
	case EDeclarationKind::Function: return "function";
	case EDeclarationKind::TypeDefinition: return "type definition";
	case EDeclarationKind::TypeUnlessDefined: return "type unless defined";
	case EDeclarationKind::TypeIfGenerators: return "type if generators";
	case EDeclarationKind::Import: return "import";
	case EDeclarationKind::TypeAlias: return "type alias";
	case EDeclarationKind::Data: return "data";
	}
	return "";
}

namespace VerseInc
{
namespace
{

const CExprIdentifierUnresolved* AsUnresolvedIdentifier(const CExpressionBase& Expression)
{
	return Expression.GetNodeType() == EAstNodeType::Identifier_Unresolved ? static_cast<const CExprIdentifierUnresolved*>(&Expression) : nullptr;
}

// As IsIdentifierSymbol of the legacy analyzer
bool IsPlainIdentifier(const CExpressionBase& Expression, EReservedSymbol Symbol)
{
	const CExprIdentifierUnresolved* Identifier = AsUnresolvedIdentifier(Expression);
	return Identifier != nullptr
		&& !Identifier->Context()
		&& !Identifier->Qualifier()
		&& Identifier->_Symbol.GetText() == GetReservedSymbol(Symbol);
}

// The kind the value of a definition gives it, or Data if it gives none
EDeclarationKind GetValueKind(const CExpressionBase& Value)
{
	const EAstNodeType NodeType = Value.GetNodeType();
	if (NodeType == EAstNodeType::Invoke_ArrayFormer
		|| NodeType == EAstNodeType::Invoke_GeneratorFormer
		|| NodeType == EAstNodeType::Invoke_MapFormer
		|| NodeType == EAstNodeType::Invoke_OptionFormer
		|| NodeType == EAstNodeType::Invoke_Subtype
		|| NodeType == EAstNodeType::Invoke_TupleType
		|| NodeType == EAstNodeType::Invoke_Arrow)
	{
		return EDeclarationKind::TypeDefinition;
	}

	if (NodeType == EAstNodeType::Invoke_Invocation)
	{
		const CExpressionBase& Callee = *static_cast<const CExprInvocation&>(Value).GetCallee();
		if (IsPlainIdentifier(Callee, EReservedSymbol::Subtype) || IsPlainIdentifier(Callee, EReservedSymbol::Tuple))
		{
			return EDeclarationKind::TypeDefinition;
		}
		if (IsPlainIdentifier(Callee, EReservedSymbol::CastableSubtype)
			|| IsPlainIdentifier(Callee, EReservedSymbol::ConcreteSubtype)
			|| IsPlainIdentifier(Callee, EReservedSymbol::CastableConcreteSubtype))
		{
			return EDeclarationKind::TypeUnlessDefined;
		}
		if (IsPlainIdentifier(Callee, EReservedSymbol::Generator))
		{
			return EDeclarationKind::TypeIfGenerators;
		}
		if (IsPlainIdentifier(Callee, EReservedSymbol::Import))
		{
			return EDeclarationKind::Import;
		}
		return EDeclarationKind::Data;
	}

	if (NodeType == EAstNodeType::MacroCall)
	{
		const CExpressionBase& Name = *static_cast<const CExprMacroCall&>(Value).Name();
		for (const EReservedSymbol Macro : {EReservedSymbol::Enum, EReservedSymbol::Interface, EReservedSymbol::Class, EReservedSymbol::Module,
				 EReservedSymbol::Struct, EReservedSymbol::Type, EReservedSymbol::Union, EReservedSymbol::Scoped})
		{
			if (IsPlainIdentifier(Name, Macro))
			{
				return EDeclarationKind::TypeDefinition;
			}
		}
	}

	return EDeclarationKind::Data;
}

// As TryAnalyzeDefinitionLhs and the choice AnalyzeDefinition makes in the legacy analyzer, for a definition at module scope
void DeclareDefinition(const CExprDefinition& Definition, FDeclaration& Declaration)
{
	if (!Definition.Element())
	{
		Declaration.Kind = EDeclarationKind::NotADefinition;
		return;
	}

	// id, var id, live id, id(..), var id(..), live id(..), (..).id(..)
	const CExpressionBase* Element = Definition.Element().Get();
	if (Element->GetNodeType() == EAstNodeType::Definition_Var)
	{
		const CExprVar& Var = static_cast<const CExprVar&>(*Element);
		Declaration.bVar = true;
		Declaration.bLive = Var._bIsLive;
		Element = Var.Operand().Get();
	}
	else if (Element->GetNodeType() == EAstNodeType::Definition_Live)
	{
		Declaration.bLive = true;
		Element = static_cast<const CExprLive&>(*Element).Operand().Get();
	}

	const CExprInvocation* Invocation = nullptr;
	if (Element->GetNodeType() == EAstNodeType::Invoke_Invocation)
	{
		Invocation = static_cast<const CExprInvocation*>(Element);
		Element = Invocation->GetCallee().Get();
	}

	const CExprIdentifierUnresolved* Identifier = AsUnresolvedIdentifier(*Element);
	if (Identifier == nullptr)
	{
		Declaration.Kind = EDeclarationKind::NotDefinable;
		return;
	}

	Declaration.Name = Identifier->_Symbol.GetText();

	if (Invocation != nullptr)
	{
		Declaration.Kind = EDeclarationKind::Function;

		// An extension method, which the legacy analyzer rewrites to operator'.Name'(Lhs, Rhs)
		if (Identifier->Context())
		{
			const CExpressionBase* Context = Identifier->Context().Get();
			while (Context->GetNodeType() == EAstNodeType::Definition_Where)
			{
				Context = static_cast<const CExprWhere*>(Context)->Lhs().Get();
			}
			if (Context->GetNodeType() == EAstNodeType::Definition)
			{
				uLang::CUTF8StringBuilder Name;
				Name.Append("operator'.");
				Name.Append(Identifier->_Symbol.GetText());
				Name.Append("'");
				Declaration.Name = Name.MoveToString();
			}
		}
		return;
	}

	Declaration.Kind = Definition.Value() ? GetValueKind(*Definition.Value()) : EDeclarationKind::Data;
	if (Declaration.Kind == EDeclarationKind::Data && !Definition.ValueDomain())
	{
		Declaration.Kind = EDeclarationKind::TypeAlias;
	}
}

// As AnalyzeDefinitionExpression of the legacy analyzer
EDeclarationKind GetMacroKind(const CExprMacroCall& MacroCall)
{
	const CExprIdentifierUnresolved* Name = AsUnresolvedIdentifier(*MacroCall.Name());
	if (Name == nullptr)
	{
		return EDeclarationKind::NotADefinition;
	}

	const uLang::CUTF8StringView Text = Name->_Symbol.GetText();
	if (Text == GetReservedSymbol(EReservedSymbol::Using))
	{
		return EDeclarationKind::Using;
	}
	if (Text == GetReservedSymbol(EReservedSymbol::Block))
	{
		return EDeclarationKind::Block;
	}
	if (Text == "assert keep")
	{
		return EDeclarationKind::AssertKeep;
	}
	return EDeclarationKind::NotADefinition;
}
} // namespace

// What the member of a snippet's Ast declares
static void DeclareMember(const CExpressionBase& Member, FDeclaration& Declaration)
{
	if (Member.GetNodeType() == EAstNodeType::Definition)
	{
		DeclareDefinition(static_cast<const CExprDefinition&>(Member), Declaration);
	}
	else if (Member.GetNodeType() == EAstNodeType::MacroCall)
	{
		Declaration.Kind = GetMacroKind(static_cast<const CExprMacroCall&>(Member));
	}
}
} // namespace VerseInc

void DeclarationQuery(IQueryContext& Context, TOutputHandle<FDeclaration> OutHandle, SAstNodeRef Member, TLazyQueryHandle<FModuleParts> Parent)
{
	const VerseInc::CExpressionBase* Node = Member.Get();
	check(Node != nullptr);

	FDeclaration Declaration;
	Declaration.Node = Member;
	Declaration.Parent = Parent;
	VerseInc::DeclareMember(*Node, Declaration);
	OutHandle.Finalize(MoveTemp(Declaration));
}

uLang::CUTF8String GetQualifiedName(const FDeclaration& Declaration)
{
	return uLang::CUTF8String("(%s:)%s", Declaration.Parent.Get()->Path.AsCString(), Declaration.Name.AsCString());
}

void SnippetDeclarationsQuery(IQueryContext& Context, TOutputHandle<FSnippetDeclarations> OutHandle, TQueryHandle<FDesugaredSnippet> Snippet, TLazyQueryHandle<FModuleParts> Parent)
{
	FSnippetDeclarations Result;

	// Null if the snippet has errors
	const VerseInc::SAstSnippet& Ast = Snippet.Get()->Ast;
	if (Ast._Root)
	{
		// The nodes are in the order they are in the snippet, so one pass over them finds each member's id
		int32 NodeIndex = 0;
		for (const auto& Member : Ast._Root->Members())
		{
			while (Ast._Nodes[NodeIndex] != Member.Get())
			{
				++NodeIndex;
			}
			Result.Declarations.Add(Context.Execute(DeclarationQuery, SAstNodeRef{Snippet, Ast._Ids[NodeIndex]}, Parent));
		}
	}

	OutHandle.Finalize(MoveTemp(Result));
}

static FModuleMember& FindOrAddMember(TArray<FModuleMember>& Members, const uLang::CUTF8String& Name)
{
	// Algo::LowerBound is ambiguous on uLang types
	int32 Index = 0;
	for (int32 End = Members.Num(); Index < End;)
	{
		const int32 Middle = (Index + End) / 2;
		if (Members[Middle].Name < Name)
		{
			Index = Middle + 1;
		}
		else
		{
			End = Middle;
		}
	}
	if (!Members.IsValidIndex(Index) || Members[Index].Name != Name)
	{
		Members.InsertDefaulted(Index);
		Members[Index].Name = Name;
	}
	return Members[Index];
}

void ModuleMembersQuery(IQueryContext& Context, TOutputHandle<FModuleMembers> OutHandle, TQueryHandle<FModuleParts> Module)
{
	const FModuleParts* Parts = Module.Get();

	FModuleMembers Result;
	for (const FModulePart& Part : Parts->Parts)
	{
		if (Part.Module.Identity.IsZero())
		{
			continue;
		}

		for (const TQueryHandle<FDesugaredSnippet>& Snippet : Part.Module.Get()->Snippets)
		{
			const TQueryHandle<FSnippetDeclarations> Declarations = Context.Execute(SnippetDeclarationsQuery, Snippet, TLazyQueryHandle<FModuleParts>(Module));
			for (const TQueryHandle<FDeclaration>& Declaration : Declarations.Get()->Declarations)
			{
				const uLang::CUTF8String& Name = Declaration.Get()->Name;
				if (Name.IsFilled())
				{
					FindOrAddMember(Result.Members, Name).Declarations.Add(Declaration);
				}
			}
		}
	}

	for (const uLang::CUTF8String& Submodule : Parts->Submodules)
	{
		FindOrAddMember(Result.Members, Submodule).bSubmodule = true;
	}

	OutHandle.Finalize(MoveTemp(Result));
}
