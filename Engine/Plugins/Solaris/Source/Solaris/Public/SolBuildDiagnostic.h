// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Logging/LogVerbosity.h"
#include "VVMBuildDiagnostic.h"

enum class EPrintDisassemblyBehaviour : int32
{
	NoDisassembly = 0,
	TestOnly,
	DebugPrintOnly,
	Stdout
};

using FSolDiagnosticInfo = Verse::FDiagnosticInfo;
using FSolDiagnosticLocus = Verse::FDiagnosticLocus;
using FSolDiagnostic = Verse::FDiagnostic;
using FSolBuildStatistics = Verse::FBuildStatistics;

/**
 * One frame of a Solaris-script callstack: the method name plus the source location
 * of the active tracepoint inside it.
 */
struct FSolMethodDiagnosticLocus
{
	FString FunctionName;
	FSolDiagnosticLocus Location;  // 1-based, per FDiagnosticLocus
};

#if WITH_VERSE_COMPILER
struct ISolarisIdeDiagnostics;

SOLARIS_API const TSharedRef<ISolarisIdeDiagnostics> MakeNoLoggingIdeDiagnostics();
SOLARIS_API const TSharedRef<ISolarisIdeDiagnostics> MakeDefaultLoggingIdeDiagnostics();
SOLARIS_API void LogDefaultDiagnosticMessage(const FSolDiagnostic& BuildDiagnostic);
SOLARIS_API void LogDiagnosticMessageAsSuccess(const FSolDiagnostic& BuildDiagnostic);
SOLARIS_API void LogWarningDiagnosticMessage(const FSolDiagnostic& BuildDiagnostic);
SOLARIS_API void LogDisplayDiagnosticMessage(const FSolDiagnostic& BuildDiagnostic);
#endif
