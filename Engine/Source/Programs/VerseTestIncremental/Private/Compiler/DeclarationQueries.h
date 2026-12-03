// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/DesugarQueries.h"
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

	EDeclarationKind Kind = EDeclarationKind::NotADefinition;

	// Empty if nothing is defined. An extension method `(Lhs).Name(Rhs)` is named `operator'.Name'`.
	uLang::CUTF8String Name;

	bool bVar = false;
	bool bLive = false;
};
NESS_REFLECT_STRUCT(, FDeclaration, void, Node, Kind, Name, bVar, bLive);

// What Member, a top-level member of a snippet, declares. Reads the snippet's Ast alone: no name is resolved and nothing is reported.
void DeclarationQuery(IQueryContext& Context, TOutputHandle<FDeclaration> OutHandle, SAstNodeRef Member);

struct FSnippetDeclarations
{
	// DeclarationQuery's output for each top-level member, in source order.
	// A change to what one member declares is not a change to this.
	TArray<TQueryHandle<FDeclaration>> Declarations;
};
NESS_REFLECT_STRUCT(, FSnippetDeclarations, void, Declarations);

// The declarations of the top-level members of Snippet
void SnippetDeclarationsQuery(IQueryContext& Context, TOutputHandle<FSnippetDeclarations> OutHandle, TQueryHandle<FDesugaredSnippet> Snippet);
