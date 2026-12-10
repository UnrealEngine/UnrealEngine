// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
// 3 - reads the words that decide a kind from its data
static constexpr uint32 GDeclarationQueryVersion = 3;

// 1 - initial version
// 2 - takes the module the snippet is in
// 3 - a declaration's node is in the handle of its top-level member
static constexpr uint32 GSnippetDeclarationsQueryVersion = 3;

// 1 - initial version
// 2 - lists the built-in definitions
// 3 - reads the module of the built-in definitions from its data
// 4 - lists the built-in definitions of /Verse.org/Native too, each asked for by its module and name
// 5 - takes the handle of each built-in definition from the table
static constexpr uint32 GModuleMembersQueryVersion = 5;

// 1 - initial version
static constexpr uint32 GModuleMemberQueryVersion = 1;

// The words of the language that decide what a member declares
struct FDeclarationWords
{
	// A call of one of these is a type: `subtype`, `tuple`
	TArray<uLang::CUTF8String> TypeCalls;

	// A call of one of these is a type unless a definition of that name is in scope: the `castable_subtype` family
	TArray<uLang::CUTF8String> TypeUnlessDefinedCalls;

	// `generator`
	uLang::CUTF8String GeneratorCall;

	// `import`
	uLang::CUTF8String ImportCall;

	// A macro of one of these is a type: `class`, `struct` and the like
	TArray<uLang::CUTF8String> TypeMacros;

	// `using`
	uLang::CUTF8String UsingMacro;

	// `block`
	uLang::CUTF8String BlockMacro;

	// `assert keep`
	uLang::CUTF8String AssertKeepMacro;
};
NESS_REFLECT_STRUCT(, FDeclarationWords, void, TypeCalls, TypeUnlessDefinedCalls, GeneratorCall, ImportCall, TypeMacros, UsingMacro, BlockMacro, AssertKeepMacro);

// From the reserved symbols of the legacy compiler
static FDeclarationWords MakeDeclarationWords()
{
	using namespace VerseInc;

	FDeclarationWords Words;
	for (const EReservedSymbol Symbol : {EReservedSymbol::Subtype, EReservedSymbol::Tuple})
	{
		Words.TypeCalls.Add(GetReservedSymbol(Symbol));
	}
	for (const EReservedSymbol Symbol : {EReservedSymbol::CastableSubtype, EReservedSymbol::ConcreteSubtype, EReservedSymbol::CastableConcreteSubtype})
	{
		Words.TypeUnlessDefinedCalls.Add(GetReservedSymbol(Symbol));
	}
	Words.GeneratorCall = GetReservedSymbol(EReservedSymbol::Generator);
	Words.ImportCall = GetReservedSymbol(EReservedSymbol::Import);
	for (const EReservedSymbol Symbol : {EReservedSymbol::Enum, EReservedSymbol::Interface, EReservedSymbol::Class, EReservedSymbol::Module,
			 EReservedSymbol::Struct, EReservedSymbol::Type, EReservedSymbol::Union, EReservedSymbol::Scoped})
	{
		Words.TypeMacros.Add(GetReservedSymbol(Symbol));
	}
	Words.UsingMacro = GetReservedSymbol(EReservedSymbol::Using);
	Words.BlockMacro = GetReservedSymbol(EReservedSymbol::Block);
	Words.AssertKeepMacro = "assert keep";
	return Words;
}

static void RegisterDeclarationQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&DeclarationQuery, "DeclarationQuery")
		.AddVersion(GDeclarationQueryVersion)
		.AddData(MakeDeclarationWords());

	Session.RegisterQuery(&SnippetDeclarationsQuery, "SnippetDeclarationsQuery")
		.AddVersion(GSnippetDeclarationsQueryVersion);

	Session.RegisterQuery(&ModuleMembersQuery, "ModuleMembersQuery")
		.AddVersion(GModuleMembersQueryVersion)
		.AddData(MakeBuiltInModule());

	Session.RegisterQuery(&ModuleMemberQuery, "ModuleMemberQuery")
		.AddVersion(GModuleMemberQueryVersion);
}
static const FQueryRegistrar GDeclarationQueriesRegistrar(&RegisterDeclarationQueries);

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
static const CExprIdentifierUnresolved* AsUnresolvedIdentifier(const CExpressionBase& Expression)
{
	return Expression.GetNodeType() == EAstNodeType::Identifier_Unresolved ? static_cast<const CExprIdentifierUnresolved*>(&Expression) : nullptr;
}

// As IsIdentifierSymbol of the legacy analyzer
bool IsPlainIdentifier(const CExpressionBase& Expression, const uLang::CUTF8String& Word)
{
	const CExprIdentifierUnresolved* Identifier = AsUnresolvedIdentifier(Expression);
	return Identifier != nullptr
		&& !Identifier->Context()
		&& !Identifier->Qualifier()
		&& Identifier->_Symbol.GetText() == Word.ToStringView();
}

static bool IsFormAllowed(ESimpleMacroForm A, ESimpleMacroForm B)
{
	return (static_cast<uint8>(A) & static_cast<uint8>(B)) != 0;
}

bool ValidateMacroForm(const CExprMacroCall& MacroCall, ESimpleMacroForm AllowedForms)
{
	return ValidateMacroForm(MacroCall, AllowedForms, EMacroClauseTag::None);
}

// TODO: the glitches: ErrSemantic_TooManyMacroClauses, ErrSemantic_NotEnoughMacroClauses and ErrSyntax_UnexpectedClauseTag
bool ValidateMacroForm(const CExprMacroCall& MacroCall, ESimpleMacroForm AllowedForms, EMacroClauseTag AllowedTags)
{
	const int32 ClauseNum = MacroCall.Clauses().Num();

	// Check that the right number of clauses is present
	if (AllowedForms == ESimpleMacroForm::m0)
	{
		// The parser produces a single empty clause for these
		if (ClauseNum != 1 || MacroCall.Clauses()[0].Tag() != EMacroClauseTag::None || MacroCall.Clauses()[0].Exprs().Num())
		{
			return false;
		}
	}
	else if (ClauseNum > 2)
	{
		return false;
	}
	else if (ClauseNum == 2 && !IsFormAllowed(AllowedForms, ESimpleMacroForm::m2))
	{
		return false;
	}
	else if (ClauseNum == 1 && !IsFormAllowed(AllowedForms, ESimpleMacroForm::m1))
	{
		return false;
	}

	// Check that clause tags are valid for simple forms (of, none)
	if (ClauseNum == 0)
	{
		return true;
	}

	const EMacroClauseTag Tag0 = MacroCall.Clauses()[0].Tag();
	if (ClauseNum == 1 && HasAnyTags(Tag0, AllowedTags))
	{
		return true;
	}
	if (ClauseNum == 2
		&& (Tag0 == EMacroClauseTag::None || Tag0 == EMacroClauseTag::Of)
		&& HasAnyTags(MacroCall.Clauses()[1].Tag(), AllowedTags))
	{
		return true;
	}
	return false;
}

} // namespace VerseInc

const VerseInc::CExprMacroCall* GetTypeMacroCall(const FDeclaration& Declaration)
{
	if (Declaration.Kind != EDeclarationKind::TypeDefinition)
	{
		return nullptr;
	}

	const VerseInc::CExpressionBase* Node = Declaration.Node.Get();
	check(Node != nullptr && Node->GetNodeType() == VerseInc::EAstNodeType::Definition);
	const VerseInc::CExpressionBase& Value = *static_cast<const VerseInc::CExprDefinition&>(*Node).Value();
	return Value.GetNodeType() == VerseInc::EAstNodeType::MacroCall ? static_cast<const VerseInc::CExprMacroCall*>(&Value) : nullptr;
}

namespace VerseInc
{
static bool IsPlainIdentifier(const CExpressionBase& Expression, const ::TArray<uLang::CUTF8String>& Words)
{
	for (const uLang::CUTF8String& Word : Words)
	{
		if (IsPlainIdentifier(Expression, Word))
		{
			return true;
		}
	}
	return false;
}

namespace
{

// The kind the value of a definition gives it, or Data if it gives none
EDeclarationKind GetValueKind(const CExpressionBase& Value, const FDeclarationWords& Words)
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
		if (IsPlainIdentifier(Callee, Words.TypeCalls))
		{
			return EDeclarationKind::TypeDefinition;
		}
		if (IsPlainIdentifier(Callee, Words.TypeUnlessDefinedCalls))
		{
			return EDeclarationKind::TypeUnlessDefined;
		}
		if (IsPlainIdentifier(Callee, Words.GeneratorCall))
		{
			return EDeclarationKind::TypeIfGenerators;
		}
		if (IsPlainIdentifier(Callee, Words.ImportCall))
		{
			return EDeclarationKind::Import;
		}
		return EDeclarationKind::Data;
	}

	if (NodeType == EAstNodeType::MacroCall)
	{
		if (IsPlainIdentifier(*static_cast<const CExprMacroCall&>(Value).Name(), Words.TypeMacros))
		{
			return EDeclarationKind::TypeDefinition;
		}
	}

	return EDeclarationKind::Data;
}

// As TryAnalyzeDefinitionLhs and the choice AnalyzeDefinition makes in the legacy analyzer, for a definition at module scope
void DeclareDefinition(const CExprDefinition& Definition, const FDeclarationWords& Words, FDeclaration& Declaration)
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

	Declaration.Kind = Definition.Value() ? GetValueKind(*Definition.Value(), Words) : EDeclarationKind::Data;
	if (Declaration.Kind == EDeclarationKind::Data && !Definition.ValueDomain())
	{
		Declaration.Kind = EDeclarationKind::TypeAlias;
	}
}

// As AnalyzeDefinitionExpression of the legacy analyzer
EDeclarationKind GetMacroKind(const CExprMacroCall& MacroCall, const FDeclarationWords& Words)
{
	const CExprIdentifierUnresolved* Name = AsUnresolvedIdentifier(*MacroCall.Name());
	if (Name == nullptr)
	{
		return EDeclarationKind::NotADefinition;
	}

	const uLang::CUTF8StringView Text = Name->_Symbol.GetText();
	if (Text == Words.UsingMacro.ToStringView())
	{
		return EDeclarationKind::Using;
	}
	if (Text == Words.BlockMacro.ToStringView())
	{
		return EDeclarationKind::Block;
	}
	if (Text == Words.AssertKeepMacro.ToStringView())
	{
		return EDeclarationKind::AssertKeep;
	}
	return EDeclarationKind::NotADefinition;
}
} // namespace

// What the member of a snippet's Ast declares
static void DeclareMember(const CExpressionBase& Member, const FDeclarationWords& Words, FDeclaration& Declaration)
{
	if (Member.GetNodeType() == EAstNodeType::Definition)
	{
		DeclareDefinition(static_cast<const CExprDefinition&>(Member), Words, Declaration);
	}
	else if (Member.GetNodeType() == EAstNodeType::MacroCall)
	{
		Declaration.Kind = GetMacroKind(static_cast<const CExprMacroCall&>(Member), Words);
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
	VerseInc::DeclareMember(*Node, *Context.GetQueryData<FDeclarationWords>(), Declaration);
	OutHandle.Finalize(MoveTemp(Declaration));
}

uLang::CUTF8String GetQualifiedName(const FDeclaration& Declaration)
{
	return uLang::CUTF8String("(%s:)%s", Declaration.Parent.Get()->Path.AsCString(), Declaration.Name.AsCString());
}

void SnippetDeclarationsQuery(IQueryContext& Context, TOutputHandle<FSnippetDeclarations> OutHandle, TQueryHandle<FDesugaredSnippet> Snippet, TLazyQueryHandle<FModuleParts> Parent)
{
	FSnippetDeclarations Result;

	// None if the snippet has errors. A member is not opened here, so this does not run again when one changes.
	for (const TQueryHandle<FDesugaredMember>& Member : Snippet.Get()->Members)
	{
		Result.Declarations.Add(Context.Execute(DeclarationQuery, SAstNodeRef{Member, VerseInc::SAstNodeId{}}, Parent));
	}

	OutHandle.Finalize(MoveTemp(Result));
}

// Index of the first member whose name is not less than Name. Algo::LowerBound is ambiguous on uLang types.
static int32 FindMemberIndex(const TArray<FModuleMember>& Members, const uLang::CUTF8String& Name)
{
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
	return Index;
}

static FModuleMember& FindOrAddMember(TArray<FModuleMember>& Members, const uLang::CUTF8String& Name)
{
	const int32 Index = FindMemberIndex(Members, Name);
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
		if (Part.Module.IsNullOrEmpty())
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

	const FBuiltInModule& BuiltInModule = *Context.GetQueryData<FBuiltInModule>();
	if (Parts->Path == BuiltInModule.Path || Parts->Path == BuiltInModule.NativePath)
	{
		for (const FBuiltInEntry& Entry : Context.Execute(BuiltInTableQuery).Get()->Entries)
		{
			if (Entry.ModulePath == Parts->Path)
			{
				FindOrAddMember(Result.Members, Entry.Name).BuiltIn = Entry.Definition;
			}
		}
	}

	OutHandle.Finalize(MoveTemp(Result));
}

const FModuleMember* FindMember(const FModuleMembers& Members, const uLang::CUTF8String& Name)
{
	const int32 Index = FindMemberIndex(Members.Members, Name);
	return Members.Members.IsValidIndex(Index) && Members.Members[Index].Name == Name ? &Members.Members[Index] : nullptr;
}

void ModuleMemberQuery(IQueryContext& Context, TOutputHandle<FModuleMember> OutHandle, TQueryHandle<FModuleParts> Module, uLang::CUTF8String Name)
{
	FModuleMember Result;
	if (const FModuleMember* Member = FindMember(*Context.Execute(ModuleMembersQuery, Module).Get(), Name))
	{
		Result = *Member;
	}
	else
	{
		Result.Name = Name;
	}
	OutHandle.Finalize(MoveTemp(Result));
}
