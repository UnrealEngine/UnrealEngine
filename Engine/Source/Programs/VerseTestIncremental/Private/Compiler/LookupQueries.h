// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/DeclarationQueries.h"
#include "Compiler/DesugarQueries.h"
#include "Compiler/ModuleQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"

#include "uLang/Common/Text/UTF8String.h"

// The modules the root scope of every project uses, so that each scope sees their members
struct FRootUsing
{
	// Verse paths
	TArray<uLang::CUTF8String> ModulePaths;
};
NESS_REFLECT_STRUCT(, FRootUsing, void, ModulePaths);

struct FNameLookup
{
	// What each scope that has the name has of it, as ModuleMemberQuery outputs it:
	// from the scope outwards, then the modules the root scope uses.
	TArray<TQueryHandle<FModuleMember>> Candidates;
};
NESS_REFLECT_STRUCT(, FNameLookup, void, Candidates);

// Everything Name, with no qualifier, can mean in Scope, a module of Project. Nothing is chosen among the candidates.
// As CScope::ResolveDefinition of the legacy compiler: the search does not stop at the first scope that has the name.
void LookupNameQuery(IQueryContext& Context, TOutputHandle<FNameLookup> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, uLang::CUTF8String Name);
