// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/TypeDeclarationQueries.h"

#include "Compiler/Ast/Expression.h"
#include "Compiler/DefinitionTypeQueries.h"
#include "Compiler/Legacy/Parser/ReservedSymbols.h"
#include "Compiler/LookupQueries.h"
#include "Compiler/ModuleQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8String.h"

// 1 - initial version
// 2 - a definition whose name has a context, as `X.c := class{}`, is not handled
// 3 - a type alias asks for what it names with no walk of the source first: a ring is cut where a name is used (TypeDependenciesQuery)
// 4 - a class or enum macro whose clauses ValidateMacroForm rejects is not handled
static constexpr uint32 GDeclaredTypeQueryVersion = 4;

// 1 - initial version
static constexpr uint32 GTypeDependenciesQueryVersion = 1;

// What ProjectTypeDependenciesQuery makes a handle for
struct FTypeDependenciesKey
{
	TQueryHandle<FDeclaration> Definition;
};
NESS_REFLECT_STRUCT(, FTypeDependenciesKey, void, Definition);

// The macros that define a type
struct FTypeDeclarationWords
{
	// `class`, `struct`, `interface`
	TArray<uLang::CUTF8String> ClassMacros;

	// `enum`
	uLang::CUTF8String EnumMacro;

	// `type`
	uLang::CUTF8String TypeMacro;
};
NESS_REFLECT_STRUCT(, FTypeDeclarationWords, void, ClassMacros, EnumMacro, TypeMacro);

// From the reserved symbols of the legacy compiler
static FTypeDeclarationWords MakeTypeDeclarationWords()
{
	using namespace VerseLegacy;

	FTypeDeclarationWords Words;
	for (const EReservedSymbol Symbol : {EReservedSymbol::Class, EReservedSymbol::Struct, EReservedSymbol::Interface})
	{
		Words.ClassMacros.Add(uLang::CUTF8String(GetReservedSymbol(Symbol)));
	}
	Words.EnumMacro = uLang::CUTF8String(GetReservedSymbol(EReservedSymbol::Enum));
	Words.TypeMacro = uLang::CUTF8String(GetReservedSymbol(EReservedSymbol::Type));

	return Words;
}

static void RegisterTypeDeclarationQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&DeclaredTypeQuery, "DeclaredTypeQuery")
		.AddVersion(GDeclaredTypeQueryVersion)
		.AddData(MakeTypeDeclarationWords());
	Session.RegisterQuery(&ProjectTypeDependenciesQuery, "ProjectTypeDependenciesQuery")
		.AddVersion(GTypeDependenciesQueryVersion)
		.AddData(MakeTypeDeclarationWords());
	Session.RegisterQuery(&TypeDependenciesQuery, "TypeDependenciesQuery")
		.AddVersion(GTypeDependenciesQueryVersion);
}
static const FQueryRegistrar GTypeDeclarationQueriesRegistrar(&RegisterTypeDeclarationQueries);

// The value of a declaration that defines a type, null if it defines none or is not handled
static const VerseInc::CExpressionBase* GetTypeDefinitionValue(const FDeclaration& Declaration)
{
	if (Declaration.Kind != EDeclarationKind::TypeDefinition && Declaration.Kind != EDeclarationKind::TypeAlias)
	{
		// TODO: a `castable_subtype` family or `generator` call with no value domain is a type alias too
		// (TypeUnlessDefined, TypeIfGenerators: the IsBuiltIn and EnableGenerators tests of AnalyzeDefinition)
		// TODO: a parametric type `c(t:type) := class{}` is a function (AnalyzeFunctionDefinition)
		// Data, a function and an import define no type.
		return nullptr;
	}

	const VerseInc::CExpressionBase* Node = Declaration.Node.Get();
	check(Node != nullptr && Node->GetNodeType() == VerseInc::EAstNodeType::Definition);
	const VerseInc::CExprDefinition& DefinitionNode = static_cast<const VerseInc::CExprDefinition&>(*Node);

	// With no `var`, `live` or parameters, the element is the identifier
	const VerseInc::CExpressionBase& Element = *DefinitionNode.Element();
	const bool bHasContext = Element.GetNodeType() == VerseInc::EAstNodeType::Identifier_Unresolved
		&& static_cast<const VerseInc::CExprIdentifierUnresolved&>(Element).Context();
	if (Declaration.bVar || Declaration.bLive || bHasContext || DefinitionNode.ValueDomain())
	{
		// TODO: ErrSemantic_LhsNotDefineable for `var`, `(Lhs).Name` and a value domain (AnalyzeTypeDefinition).
		// AnalyzeTypeAlias, which a TypeAlias declaration goes to, has no such test: what it does with these is not handled either.
		return nullptr;
	}
	return DefinitionNode.Value().Get();
}

// The name of the macro that is the value of a type definition, null if the value is no macro.
// DeclarationQuery has checked that it is a macro that defines a type.
static const VerseInc::CExpressionBase* GetTypeMacroName(const FDeclaration& Declaration)
{
	const VerseInc::CExprMacroCall* MacroCall = GetTypeMacroCall(Declaration);
	return MacroCall != nullptr ? MacroCall->Name().Get() : nullptr;
}

// The expression a type alias names, null if Declaration is not a type alias.
// As AnalyzeTypeDefinition: a type definition is one if its value is `type{}` or no macro.
static const VerseInc::CExpressionBase* GetAliasedExpression(const FDeclaration& Declaration, const FTypeDeclarationWords& Words)
{
	const VerseInc::CExpressionBase* Value = GetTypeDefinitionValue(Declaration);
	if (Value == nullptr)
	{
		return nullptr;
	}
	const VerseInc::CExpressionBase* MacroName = GetTypeMacroName(Declaration);
	return MacroName == nullptr || VerseInc::IsPlainIdentifier(*MacroName, Words.TypeMacro) ? Value : nullptr;
}

// As what AnalyzeDefinition and AnalyzeTypeDefinition of the legacy compiler choose for a definition at module scope,
// and the type type of the definition each choice makes
void DeclaredTypeQuery(IQueryContext& Context, TOutputHandle<FDeclaredType> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FDeclaration> Definition)
{
	const FDeclaration& Declaration = *Definition.Get();
	const FTypeDeclarationWords& Words = *Context.GetQueryData<FTypeDeclarationWords>();

	FDeclaredType Result;
	const VerseInc::CExpressionBase* Value = GetTypeDefinitionValue(Declaration);
	if (Value == nullptr)
	{
		OutHandle.Finalize(MoveTemp(Result));
		return;
	}

	FTypeDefinition TypeDefinition;
	TypeDefinition.Declaration = Definition;

	const VerseInc::CExprMacroCall* MacroCall = GetTypeMacroCall(Declaration);
	const VerseInc::CExpressionBase* MacroName = MacroCall != nullptr ? MacroCall->Name().Get() : nullptr;
	bool bClass = false;
	for (const uLang::CUTF8String& ClassMacro : Words.ClassMacros)
	{
		bClass |= MacroName != nullptr && VerseInc::IsPlainIdentifier(*MacroName, ClassMacro);
	}

	if (bClass)
	{
		if (!VerseInc::ValidateMacroForm(*MacroCall, VerseInc::ESimpleMacroForm::m1m2))
		{
			// AnalyzeMacroCall_Class makes no class
			OutHandle.Finalize(MoveTemp(Result));
			return;
		}
		// As CScope::CreateClass in AnalyzeMacroCall_Class, which makes the class and its negative class, and CClass::GetTypeType
		Result.Kind = ETypeExpressionKind::IsType;
		Result.NegativeType = Context.Execute(ClassTypeQuery, TypeDefinition, true, FTypeVariableSubstitutionList());
		Result.PositiveType = Context.Execute(ClassTypeQuery, TypeDefinition, false, FTypeVariableSubstitutionList());
	}
	else if (MacroName != nullptr && VerseInc::IsPlainIdentifier(*MacroName, Words.EnumMacro))
	{
		if (!VerseInc::ValidateMacroForm(*MacroCall, VerseInc::ESimpleMacroForm::m1))
		{
			// AnalyzeMacroCall_Enum makes no enumeration
			OutHandle.Finalize(MoveTemp(Result));
			return;
		}
		// As CScope::CreateEnumeration in AnalyzeMacroCall_Enum, and the Enumeration case of AnalyzeIdentifier
		Result.Kind = ETypeExpressionKind::IsType;
		Result.PositiveType = Context.Execute(DefinitionTypeQuery, ETypeKind::Enumeration, TypeDefinition);
		Result.NegativeType = Result.PositiveType;
	}
	else if (const VerseInc::CExpressionBase* Aliased = GetAliasedExpression(Declaration, Words))
	{
		// A type alias: as the Deferred_Type task of AnalyzeTypeAlias
		const FTypeExpression& AliasedType = *Context.Execute(TypeExpressionQuery, Project, Declaration.Parent, MakeAstNodeRef(Declaration.Node, *Aliased)).Get();
		if (AliasedType.Kind == ETypeExpressionKind::IsType)
		{
			// As CTypeAlias::InitType: one alias type if the two types are one, as the same arguments give the same handle
			Result.Kind = ETypeExpressionKind::IsType;
			Result.NegativeType = Context.Execute(AliasTypeQuery, TypeDefinition, AliasedType.NegativeType);
			Result.PositiveType = Context.Execute(AliasTypeQuery, TypeDefinition, AliasedType.PositiveType);
		}
		// TODO: else it is not handled, or not a type: the alias is of the unknown type (GetTypeTypes)
	}
	else
	{
		// TODO: `union`, only with verse.EnableUnions (AnalyzeMacroCall_Union); `scoped`, a class (CreateNewScopedAttributeClass);
		// `module`, which is no type where one is expected: "Unexpected module." (AnalyzeIdentifier)
	}

	OutHandle.Finalize(MoveTemp(Result));
}

bool HasTypeDependencies(EDeclarationKind Kind)
{
	return Kind == EDeclarationKind::Function || Kind == EDeclarationKind::TypeDefinition || Kind == EDeclarationKind::TypeAlias;
}

static void AddTypeNames(const VerseInc::CAstNode& Node, TArray<uLang::CUTF8String>& Names);

// Of a definition, a function's or a parameter's: the name it defines is no use of a name, and its value is not read to know a type
static void AddDefinitionTypeNames(const VerseInc::CExprDefinition& Definition, TArray<uLang::CUTF8String>& Names)
{
	const VerseInc::CExpressionBase* Defined = Definition.Element().Get();
	if (Defined != nullptr && Defined->GetNodeType() == VerseInc::EAstNodeType::Invoke_Invocation)
	{
		const VerseInc::CExprInvocation& Invocation = static_cast<const VerseInc::CExprInvocation&>(*Defined);
		if (Invocation.GetArgument())
		{
			AddTypeNames(*Invocation.GetArgument(), Names);
		}
		Defined = Invocation.GetCallee().Get();
	}
	if (Defined != nullptr && Defined->GetNodeType() == VerseInc::EAstNodeType::Identifier_Unresolved)
	{
		// The context of `(X:t).F()`
		Defined->VisitChildrenLambda([&Names](const VerseInc::SAstVisitor&, const VerseInc::CAstNode& Child)
		{
			AddTypeNames(Child, Names);
		});
	}
	else if (Defined != nullptr)
	{
		AddTypeNames(*Defined, Names);
	}
	if (Definition.ValueDomain())
	{
		AddTypeNames(*Definition.ValueDomain(), Names);
	}
}

// Adds the names under Node that AnalyzeTypeExpression and AnalyzeFunctionSignature may resolve in the module: every plain
// identifier that is not the name of a definition or in its value. No fewer than they resolve: a name that a function around
// it defines is taken too.
// TODO: `(Qualifier:)Name` and `Context.Name`, once type expressions resolve them
static void AddTypeNames(const VerseInc::CAstNode& Node, TArray<uLang::CUTF8String>& Names)
{
	if (Node.GetNodeType() == VerseInc::EAstNodeType::Definition)
	{
		AddDefinitionTypeNames(static_cast<const VerseInc::CExprDefinition&>(Node), Names);
		return;
	}
	if (Node.GetNodeType() == VerseInc::EAstNodeType::Identifier_Unresolved)
	{
		const VerseInc::CExprIdentifierUnresolved& Identifier = static_cast<const VerseInc::CExprIdentifierUnresolved&>(Node);
		if (!Identifier.Context() && !Identifier.Qualifier())
		{
			Names.AddUnique(uLang::CUTF8String(Identifier._Symbol.GetText()));
		}
	}
	Node.VisitChildrenLambda([&Names](const VerseInc::SAstVisitor&, const VerseInc::CAstNode& Child)
	{
		AddTypeNames(Child, Names);
	});
}

namespace
{
// The strongly connected components of what definitions name, by Tarjan's algorithm
struct FRingSearch
{
	// Per definition, the indices of those it names
	const TArray<TArray<int32>>& References;

	// Per definition: the order it was reached in, INDEX_NONE if it was not yet, and the lowest of those reached from it
	TArray<int32> Numbers;
	TArray<int32> LowLinks;
	int32 NextNumber = 0;

	// The definitions reached whose component is not complete
	TArray<int32> Stack;
	TArray<bool> OnStack;

	// Per definition, the index in Components of its component
	TArray<int32> ComponentIndices;
	TArray<TArray<int32>> Components;

	explicit FRingSearch(const TArray<TArray<int32>>& InReferences)
		: References(InReferences)
	{
		Numbers.Init(INDEX_NONE, References.Num());
		LowLinks.Init(INDEX_NONE, References.Num());
		OnStack.Init(false, References.Num());
		ComponentIndices.Init(INDEX_NONE, References.Num());
		for (int32 Definition = 0; Definition < References.Num(); ++Definition)
		{
			if (Numbers[Definition] == INDEX_NONE)
			{
				StrongConnect(Definition);
			}
		}
	}

	void StrongConnect(int32 Definition)
	{
		Numbers[Definition] = LowLinks[Definition] = NextNumber++;
		Stack.Add(Definition);
		OnStack[Definition] = true;

		for (const int32 Reference : References[Definition])
		{
			if (Numbers[Reference] == INDEX_NONE)
			{
				StrongConnect(Reference);
				LowLinks[Definition] = FMath::Min(LowLinks[Definition], LowLinks[Reference]);
			}
			else if (OnStack[Reference])
			{
				LowLinks[Definition] = FMath::Min(LowLinks[Definition], Numbers[Reference]);
			}
		}

		if (LowLinks[Definition] == Numbers[Definition])
		{
			const int32 ComponentIndex = Components.AddDefaulted();
			int32 Member = INDEX_NONE;
			do
			{
				Member = Stack.Pop();
				OnStack[Member] = false;
				ComponentIndices[Member] = ComponentIndex;
				Components[ComponentIndex].Add(Member);
			} while (Member != Definition);
			Components[ComponentIndex].Sort();
		}
	}
};
} // namespace

void ProjectTypeDependenciesQuery(IQueryContext& Context, TOutputHandle<FProjectTypeDependencies> OutHandle, TQueryHandle<FDesugaredProject> Project)
{
	const FTypeDeclarationWords& Words = *Context.GetQueryData<FTypeDeclarationWords>();

	TArray<TQueryHandle<FDeclaration>> Definitions;
	for (const FModuleParts& Module : Context.Execute(ProjectModulesQuery, Project).Get()->Modules)
	{
		const TQueryHandle<FModuleMembers> Members = Context.Execute(ModuleMembersQuery, Context.Execute(ModulePartsQuery, Project, Module.Path));
		for (const FModuleMember& Member : Members.Get()->Members)
		{
			for (const TQueryHandle<FDeclaration>& Definition : Member.Declarations)
			{
				if (HasTypeDependencies(Definition.Get()->Kind))
				{
					Definitions.Add(Definition);
				}
			}
		}
	}
	Algo::Sort(Definitions);

	// What the type expressions of each name, resolved as AnalyzeTypeExpression resolves a name
	TArray<TArray<int32>> References;
	References.SetNum(Definitions.Num());
	for (int32 DefinitionIndex = 0; DefinitionIndex < Definitions.Num(); ++DefinitionIndex)
	{
		const FDeclaration& Declaration = *Definitions[DefinitionIndex].Get();

		TArray<uLang::CUTF8String> Names;
		if (Declaration.Kind == EDeclarationKind::Function)
		{
			// The signature, which FunctionSignatureQuery analyzes
			const VerseInc::CExpressionBase* Node = Declaration.Node.Get();
			check(Node != nullptr && Node->GetNodeType() == VerseInc::EAstNodeType::Definition);
			AddDefinitionTypeNames(static_cast<const VerseInc::CExprDefinition&>(*Node), Names);
		}
		else if (const VerseInc::CExpressionBase* Aliased = GetAliasedExpression(Declaration, Words))
		{
			// What DeclaredTypeQuery asks the type of. Of a class or enum it reads nothing.
			AddTypeNames(*Aliased, Names);
		}

		for (const uLang::CUTF8String& Name : Names)
		{
			const FResolvedIdentifier& Resolved = *Context.Execute(ResolveIdentifierQuery, Project, Declaration.Parent, Name).Get();
			if (Resolved.Kind == EResolvedKind::Declaration)
			{
				const int32 ReferenceIndex = Algo::BinarySearch(Definitions, Resolved.Declaration);
				if (ReferenceIndex != INDEX_NONE)
				{
					References[DefinitionIndex].AddUnique(ReferenceIndex);
				}
			}
		}
		References[DefinitionIndex].Sort();
	}

	const FRingSearch Rings(References);

	FProjectTypeDependencies Result;
	for (int32 DefinitionIndex = 0; DefinitionIndex < Definitions.Num(); ++DefinitionIndex)
	{
		if (References[DefinitionIndex].IsEmpty())
		{
			continue;
		}

		FTypeDependencies Dependencies;
		for (const int32 ReferenceIndex : References[DefinitionIndex])
		{
			Dependencies.References.Add(Definitions[ReferenceIndex]);
		}

		// A component of one is a ring only if the definition names itself
		const TArray<int32>& Component = Rings.Components[Rings.ComponentIndices[DefinitionIndex]];
		if (Component.Num() > 1 || References[DefinitionIndex].Contains(DefinitionIndex))
		{
			for (const int32 MemberIndex : Component)
			{
				Dependencies.Ring.Add(Definitions[MemberIndex]);
			}
		}

		const TOutputHandle<FTypeDependencies> Handle = Context.CreateHandle<FTypeDependencies>(FTypeDependenciesKey{Definitions[DefinitionIndex]});
		Handle.Finalize(MoveTemp(Dependencies));
		Result.Definitions.Add(FDefinitionTypeDependencies{Definitions[DefinitionIndex], Handle});
	}

	OutHandle.Finalize(MoveTemp(Result));
}

void TypeDependenciesQuery(IQueryContext& Context, TOutputHandle<FTypeDependencies> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FDeclaration> Definition)
{
	const FProjectTypeDependencies& All = *Context.Execute(ProjectTypeDependenciesQuery, Project).Get();
	const int32 Index = Algo::BinarySearchBy(All.Definitions, Definition, &FDefinitionTypeDependencies::Definition);
	if (Index == INDEX_NONE)
	{
		OutHandle.Finalize(FTypeDependencies());
	}
	else
	{
		OutHandle.FinalizeForward(All.Definitions[Index].Dependencies);
	}
}
