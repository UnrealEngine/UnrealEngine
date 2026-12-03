// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/GlitchRecord.h"
#include "Compiler/ULangNessBindings.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Inc/CompilerPasses/VerseDialect.h"
#include "Compiler/Inc/Diagnostics/Diagnostics.h"
#include "Compiler/Inc/SourceProject/IFileSystem.h"
#include "Compiler/Inc/SourceProject/SourceFileProject.h"
#include "Compiler/Inc/SourceProject/UploadedAtFNVersion.h"
#include "Compiler/Inc/Toolchain/ProgramBuildManager.h"

struct FBuildRecord
{
	bool bSucceeded = false;
	int32 NumErrors = 0;
	int32 NumWarnings = 0;
	int32 NumPackages = 0;
	int32 NumSnippets = 0;

	// Everything the build reported, in the order it was reported
	TArray<FGlitchRecord> Glitches;
};
NESS_REFLECT_STRUCT(, FBuildRecord, void, bSucceeded, NumErrors, NumWarnings, NumPackages, NumSnippets, Glitches);

// The build-wide inputs of a build. Per-package settings are read from the project.
struct FBuildSettings
{
	bool bTargetVerseVM = true;
	bool bUObjectLeniency = false;
	bool bQualifyIdentifiers = false;
	uint32 UploadedAtFNVersion = VerseInc::VerseFN::UploadedAtFNVersion::Latest;
	VerseInc::EVerseDialect Dialect = VerseInc::EVerseDialect::Standard;
};
NESS_REFLECT_STRUCT(, FBuildSettings, void, bTargetVerseVM, bUObjectLeniency, bQualifyIdentifiers, UploadedAtFNVersion, Dialect);

// What BuildQuery uses that is not a query input.
struct FBuildHost
{
	// What the toolchain reads files through
	uLang::TSRef<VerseInc::IFileSystem> FileSystem;

	uLang::TSRef<VerseInc::CProgramBuildManager> BuildManager;

	// The source project of the last build, null if it had none
	uLang::TSPtr<VerseInc::CSourceFileProject> LastProject;
};

// Reached through a global, as a pointer cannot be part of a query's identity.
extern FBuildHost* GCurrentBuildHost;

// Compiles the project at ProjectPath, front end only. Needs GCurrentBuildHost.
void BuildQuery(IQueryContext& Context, TOutputHandle<FBuildRecord> OutHandle, uLang::CUTF8String ProjectPath, FBuildSettings Settings);

/** The source project of the project layout query's packages, or null if the project file could not be used */
uLang::TSPtr<VerseInc::CSourceFileProject> MakeProject(IQueryContext& Context, const uLang::CUTF8String& ProjectPath, VerseInc::CDiagnostics& Diagnostics);
