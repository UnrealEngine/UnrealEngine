// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/BuiltInQueries.h"
#include "Compiler/DesugarQueries.h"
#include "Compiler/ModuleQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

// What a top-level member of a snippet declares, as far as its own syntax says
enum class EDeclarationKind : uint8
{
	// Not a definition, `using`, `block` or `assert keep`
	NotADefinition,

	// A definition whose left side cannot be defined
	NotDefinable,

	Using,
	Block,
	AssertKeep,

	Function,

	// The value is a type former, a `subtype` or `tuple` call, or a class, struct, interface, enum, union, module, type or scoped macro
	TypeDefinition,

	// The value is a `castable_subtype`, `concrete_subtype` or `castable_concrete_subtype` call:
	// a type unless a definition of that name is in scope, and otherwise as if it were any other call
	TypeUnlessDefined,

	// The value is a `generator` call: a type if the package's upload version has generators, and otherwise as if it were any other call
	TypeIfGenerators,

	Import,

	// No value domain
	TypeAlias,

	Data,
};
NESS_REFLECT_ENUM(, EDeclarationKind, NotADefinition, NotDefinable, Using, Block, AssertKeep, Function, TypeDefinition, TypeUnlessDefined, TypeIfGenerators, Import, TypeAlias, Data);

const char* ToString(EDeclarationKind Kind);

struct FDeclaration
{
	// The member
	SAstNodeRef Node;

	// The module it is in
	TQueryHandle<FModuleParts> Parent;

	EDeclarationKind Kind = EDeclarationKind::NotADefinition;

	// Empty if nothing is defined. An extension method `(Lhs).Name(Rhs)` is named `operator'.Name'`.
	uLang::CUTF8String Name;

	bool bVar = false;
	bool bLive = false;
};
NESS_REFLECT_STRUCT(, FDeclaration, void, Node, Parent, Kind, Name, bVar, bLive);

// What Member, a top-level member of a snippet of the module Parent, declares.
// Reads the snippet's Ast alone: no name is resolved, nothing is reported, and Parent is not read.
void DeclarationQuery(IQueryContext& Context, TOutputHandle<FDeclaration> OutHandle, SAstNodeRef Member, TLazyQueryHandle<FModuleParts> Parent);

// As "(/Verse.org/Verse:)int". Reads the declaration's parent.
uLang::CUTF8String GetQualifiedName(const FDeclaration& Declaration);

struct FSnippetDeclarations
{
	// DeclarationQuery's output for each top-level member, in source order.
	// A change to what one member declares is not a change to this.
	TArray<TQueryHandle<FDeclaration>> Declarations;
};
NESS_REFLECT_STRUCT(, FSnippetDeclarations, void, Declarations);

// The declarations of the top-level members of Snippet, a snippet of the module Parent, which is not read
void SnippetDeclarationsQuery(IQueryContext& Context, TOutputHandle<FSnippetDeclarations> OutHandle, TQueryHandle<FDesugaredSnippet> Snippet, TLazyQueryHandle<FModuleParts> Parent);

// What a module has of one name
struct FModuleMember
{
	uLang::CUTF8String Name;

	// Every declaration of the name, in the order of the module's parts, then of their snippets, then of the source
	TArray<TQueryHandle<FDeclaration>> Declarations;

	// A directory submodule has the name
	bool bSubmodule = false;

	// The built-in definition of the name, null if there is none
	TQueryHandle<FBuiltInDefinition> BuiltIn;
};
NESS_REFLECT_STRUCT(, FModuleMember, void, Name, Declarations, bSubmodule, BuiltIn);

struct FModuleMembers
{
	// Sorted by name
	TArray<FModuleMember> Members;
};
NESS_REFLECT_STRUCT(, FModuleMembers, void, Members);

// The named top-level members of the snippets of Module, its directory submodules, and the built-in definitions if it is their module.
// Not the members of a part that is compiled from a digest.
void ModuleMembersQuery(IQueryContext& Context, TOutputHandle<FModuleMembers> OutHandle, TQueryHandle<FModuleParts> Module);

// The entry of Name in Members, null if there is none
const FModuleMember* FindMember(const FModuleMembers& Members, const uLang::CUTF8String& Name);

// What Module has of Name: its entry in ModuleMembersQuery's output, or one with only the name if there is none.
// Its content changes only when what the module has of that name does, not when another name is added or removed.
void ModuleMemberQuery(IQueryContext& Context, TOutputHandle<FModuleMember> OutHandle, TQueryHandle<FModuleParts> Module, uLang::CUTF8String Name);

namespace VerseInc
{
class CExpressionBase;
class CExprMacroCall;
enum class EMacroClauseTag : uint32_t;

// As IsIdentifierSymbol of the legacy analyzer: Expression is an identifier whose text is Word, with no context or qualifier
bool IsPlainIdentifier(const CExpressionBase& Expression, const uLang::CUTF8String& Word);

// The clause counts a macro allows, as ESimpleMacroForm of the legacy analyzer
enum class ESimpleMacroForm : uint8
{
	// No clauses: `break`, `return`
	m0 = 0x1 << 0,
	// `MacroName{}`
	m1 = 0x1 << 1,
	// `MacroName(){}`
	m2 = 0x1 << 2,
	m1m2 = m1 | m2
};

// As ValidateMacroForm of the legacy analyzer: false where it reports a glitch
bool ValidateMacroForm(const CExprMacroCall& MacroCall, ESimpleMacroForm AllowedForms);
bool ValidateMacroForm(const CExprMacroCall& MacroCall, ESimpleMacroForm AllowedForms, EMacroClauseTag AllowedTags);
} // namespace VerseInc

// The macro call that is the value of a TypeDefinition declaration, null if it is of another kind or its value is no macro call
const VerseInc::CExprMacroCall* GetTypeMacroCall(const FDeclaration& Declaration);
