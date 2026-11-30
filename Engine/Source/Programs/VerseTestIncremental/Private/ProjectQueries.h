// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompileContext.h"
#include "GlitchRecord.h"
#include "NessCoreBindings.h"
#include "NessCtti.h"
#include "ULangNessBindings.h"

#include "Containers/Array.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/SourceProject/SourceProjectWriter.h"

// One package of a project: what it is made of, without its source text.
struct FPackageLayout
{
	// _DirPath is absolute, and _FilePaths is set: the files a package can be made of.
	uLang::SPackageDesc Desc;

	bool bReadOnly = false;
};
NESS_REFLECT_STRUCT(, FPackageLayout, void, Desc, bReadOnly);

struct FProjectLayout
{
	// The packages to build, in the order of the project file. One is empty if its directory does not exist.
	TArray<TCompileHandle<FPackageLayout>> Packages;

	// What reading the project file reported
	TArray<FGlitchRecord> Glitches;
};
NESS_REFLECT_STRUCT(, FProjectLayout, void, Packages, Glitches);

// The packages of the project file at ProjectPath, each from PackageLayoutQuery.
void ProjectLayoutQuery(ICompileContext& Context, TOutputHandle<FProjectLayout> OutHandle, uLang::CUTF8String ProjectPath);

// Desc with its file paths filled in from its directory, unless it has them already. Desc._DirPath is absolute.
// The output is empty if the directory cannot be enumerated.
void PackageLayoutQuery(ICompileContext& Context, TOutputHandle<FPackageLayout> OutHandle, uLang::SPackageDesc Desc, bool bReadOnly);
