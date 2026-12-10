// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/DesugarQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"

#include "uLang/Common/Text/UTF8String.h"

// What one package gives a module
struct FModulePart
{
	TQueryHandle<FDesugaredPackage> Package;

	// Null for the root module of a package that is compiled from its digest
	TQueryHandle<FDesugaredModule> Module;
};
NESS_REFLECT_STRUCT(, FModulePart, void, Package, Module);

// A module of the project: every package directory with its Verse path
struct FModuleParts
{
	// Verse path, as "/Verse.org/Verse"
	uLang::CUTF8String Path;

	// In the order of the project's compilation units
	TArray<FModulePart> Parts;

	// Names of the directory submodules of its parts, sorted
	TArray<uLang::CUTF8String> Submodules;
};
NESS_REFLECT_STRUCT(, FModuleParts, void, Path, Parts, Submodules);

struct FProjectModules
{
	// Sorted by path
	TArray<FModuleParts> Modules;
};
NESS_REFLECT_STRUCT(, FProjectModules, void, Modules);

// Every module of Project. Reads package settings and module trees, and no snippet.
void ProjectModulesQuery(IQueryContext& Context, TOutputHandle<FProjectModules> OutHandle, TQueryHandle<FDesugaredProject> Project);

// The module of Project at Path, with no parts if there is none.
// Its handle is the module's identity: it changes only when what makes up that one module does.
void ModulePartsQuery(IQueryContext& Context, TOutputHandle<FModuleParts> OutHandle, TQueryHandle<FDesugaredProject> Project, uLang::CUTF8String Path);
