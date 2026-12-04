// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/BuildQueries.h"

#include "Containers/Array.h"
#include "Templates/UniquePtr.h"

#include "uLang/Common/Text/UTF8String.h"

// The Legacy compiler copy on a whole project, front end only: what the queries are compared with.
// It reads the project from disk itself. No query runs, and the host's overlay is not seen.
class FLegacyBuild
{
public:
	FLegacyBuild();
	~FLegacyBuild();

	// Semantic analysis of the project at ProjectPath. The analyzed program is kept until the next call.
	FBuildRecord Build(const uLang::CUTF8String& ProjectPath, const FBuildSettings& Settings);

	// Drops the last build
	void Reset();

	// Whether a build left an analyzed program
	bool HasProgram() const;

	// The packages of the last build
	TArray<uLang::CUTF8String> GetPackageNames() const;

	// The Ast the analyzer left of one package of the last build. False if it has no such package.
	bool PrintAst(const uLang::CUTF8String& PackageName, uLang::CUTF8String& OutText) const;

private:
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
