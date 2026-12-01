// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/GlitchRecord.h"
#include "Compiler/ULangNessBindings.h"
#include "NessCtti.h"
#include "QueryEngine/NessCoreBindings.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"

#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Legacy/SourceProject/SourceProjectWriter.h"

// One package of a project: what it is made of, without its source text.
struct FPackageLayout
{
	// _DirPath is absolute, and _FilePaths is set: the files a package can be made of.
	VerseLegacy::SPackageDesc Desc;

	bool bReadOnly = false;
};
NESS_REFLECT_STRUCT(, FPackageLayout, void, Desc, bReadOnly);

struct FProjectLayout
{
	// The packages to build, in the order of the project file. One is empty if its directory does not exist.
	TArray<TQueryHandle<FPackageLayout>> Packages;

	// What reading the project file reported
	TArray<FGlitchRecord> Glitches;
};
NESS_REFLECT_STRUCT(, FProjectLayout, void, Packages, Glitches);

// The packages of the project file at ProjectPath, each from PackageLayoutQuery.
void ProjectLayoutQuery(IQueryContext& Context, TOutputHandle<FProjectLayout> OutHandle, uLang::CUTF8String ProjectPath);

// Desc with its file paths filled in from its directory, unless it has them already. Desc._DirPath is absolute.
// The output is empty if the directory cannot be enumerated.
void PackageLayoutQuery(IQueryContext& Context, TOutputHandle<FPackageLayout> OutHandle, VerseLegacy::SPackageDesc Desc, bool bReadOnly);
