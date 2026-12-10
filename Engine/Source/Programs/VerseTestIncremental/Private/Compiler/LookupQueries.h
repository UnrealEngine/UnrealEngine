// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/BuiltInQueries.h"
#include "Compiler/DeclarationQueries.h"
#include "Compiler/DesugarQueries.h"
#include "Compiler/ModuleQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

// The modules the root scope of every project uses, so that each scope sees their members
struct FRootUsing
{
	// Verse paths
	TArray<uLang::CUTF8String> ModulePaths;
};
NESS_REFLECT_STRUCT(, FRootUsing, void, ModulePaths);

// What one scope has of a name
struct FNameCandidate
{
	// As ModuleMemberQuery outputs it
	TQueryHandle<FModuleMember> Member;

	// Verse path of the module it is from
	uLang::CUTF8String ModulePath;
};
NESS_REFLECT_STRUCT(, FNameCandidate, void, Member, ModulePath);

struct FNameLookup
{
	// One per scope that has the name: from the scope outwards, then the modules the root scope uses
	TArray<FNameCandidate> Candidates;
};
NESS_REFLECT_STRUCT(, FNameLookup, void, Candidates);

// Everything Name, with no qualifier, can mean in Scope, a module of Project. Nothing is chosen among the candidates.
// As CScope::ResolveDefinition of the legacy compiler: the search does not stop at the first scope that has the name.
void LookupNameQuery(IQueryContext& Context, TOutputHandle<FNameLookup> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, uLang::CUTF8String Name);

enum class EResolvedKind : uint8
{
	// No scope has the name
	Nothing,

	// More than one definition has the name, and nothing is chosen among them
	MoreThanOne,

	Declaration,
	BuiltIn,
	Submodule,
};
NESS_REFLECT_ENUM(, EResolvedKind, Nothing, MoreThanOne, Declaration, BuiltIn, Submodule);

const char* ToString(EResolvedKind Kind);

// The one definition a name means. Only the handle of its kind is set.
struct FResolvedIdentifier
{
	EResolvedKind Kind = EResolvedKind::Nothing;

	TQueryHandle<FDeclaration> Declaration;
	TQueryHandle<FBuiltInDefinition> BuiltIn;

	// The directory submodule
	TQueryHandle<FModuleParts> Submodule;
};
NESS_REFLECT_STRUCT(, FResolvedIdentifier, void, Kind, Declaration, BuiltIn, Submodule);

// The definition Name, with no qualifier, means in Scope, a module of Project: the only candidate of LookupNameQuery, if there is only one.
// Keyed by the name and not by the identifier's node, so that every use of a name in a scope shares one result.
void ResolveIdentifierQuery(IQueryContext& Context, TOutputHandle<FResolvedIdentifier> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, uLang::CUTF8String Name);
