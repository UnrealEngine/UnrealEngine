// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Templates/Function.h"

struct FFrame;

namespace Verse
{
/// The position of a diagnostic, to be shown to an end user.
/// Row and column values are one-indexed.
struct AUTORTFM_ENABLE FDiagnosticLocus
{
	FString FilePath;
	FIntPoint RowSpan = FIntPoint::ZeroValue;
	FIntPoint ColSpan = FIntPoint::ZeroValue;
	FString OptionalAssetLocus;

	bool operator==(const FDiagnosticLocus& Other) const { return FilePath == Other.FilePath && RowSpan == Other.RowSpan && ColSpan == Other.ColSpan; }
	bool operator!=(const FDiagnosticLocus& Other) const { return !(*this == Other); }

	COREUOBJECT_API FString ToString() const;
};

/// One frame of a callstack.
struct FMethodDiagnosticLocus
{
	FString FunctionName;
	FDiagnosticLocus Location;
};

enum class ECallstackOptions
{
	Default = 0,
	TruncateStack = 1 << 0,
	UseRelativeSourcePaths = 1 << 1
};
ENUM_CLASS_FLAGS(ECallstackOptions)

enum class EAddDiagnosticResult
{
	// Diagnostic entry was skipped and should not count against the depth
	Skipped,

	// Diagnostic entry was accepted and processing should continue
	Continue,

	// Diagnostic gathering should terminate regardless of the Diagnostic entry being accepted or skipped
	Terminate,
};

using FAddDiagnosticEntry = TFunction<EAddDiagnosticResult(FMethodDiagnosticLocus&& Entry)>;

// An explicit StackFrame is supported by BPVM; otherwise walk the current Verse stack.
AUTORTFM_ENABLE COREUOBJECT_API bool GetCallstack(TArray<FMethodDiagnosticLocus>& OutDiagnostics, ECallstackOptions Options, const FFrame* StackFrame = nullptr);
AUTORTFM_ENABLE COREUOBJECT_API bool GetCallstack(FAddDiagnosticEntry&& AddDiagnosticEntry, ECallstackOptions Options, const FFrame* StackFrame = nullptr);

// Retrieves the Verse callstack and generates a report suitable for end-users.
AUTORTFM_ENABLE COREUOBJECT_API bool FormatCallstack(FStringBuilderBase& MessageBuilder, ECallstackOptions Options, FStringView LinePrefix = {}, const FFrame* StackFrame = nullptr);

#if WITH_VERSE_BPVM
using FCallstackProvider = TDelegate<bool(FAddDiagnosticEntry&&, ECallstackOptions, const FFrame*), FTransactionallySafeDelegateUserPolicy>;

struct FDiagnosticDelegates
{
	static COREUOBJECT_API FCallstackProvider CallstackProvider;
};
#endif
} // namespace Verse
