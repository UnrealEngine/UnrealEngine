// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diagnostics/ScriptDiagnosticMessage.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ScriptDiagnosticMessage)

FScriptDiagnosticMessageDelegate FScriptDiagnosticMessage::MessageDelegate;
FOnVerseRuntimeMessageDelegate FOnVerseRuntimeErrorMessage::MessageDelegate;
FOnUnrecoverableErrorMessageDelegate FOnUnrecoverableErrorMessage::MessageDelegate;
FScriptScreenLogMessageDelegate FScriptScreenLogMessage::MessageDelegate;
FScriptScreenLogMessageWithLocalizationDelegate FScriptScreenLogMessageWithLocalization::MessageDelegate;

FString FScriptDiagnosticSourceLocation::ToString() const
{
	return FString::Printf(TEXT("%s(%d,%d)"),
		*FilePath,
		RowSpan.GetMin(),
		ColSpan.GetMin()
	);
}

