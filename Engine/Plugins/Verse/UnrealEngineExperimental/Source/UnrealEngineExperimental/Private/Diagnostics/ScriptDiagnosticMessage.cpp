// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diagnostics/ScriptDiagnosticMessage.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ScriptDiagnosticMessage)

FScriptDiagnosticMessageDelegate FScriptDiagnosticMessage::MessageDelegate;
FOnVerseRuntimeMessageDelegate FOnVerseRuntimeErrorMessage::MessageDelegate;
FOnVerseRuntimeMessageDelegate FOnVerseRuntimeWarningMessage::MessageDelegate;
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

TSharedRef<FTokenizedMessage> FScriptDiagnosticMessage::ToTokenizedMessage()
{
	EMessageSeverity::Type Severity;

	switch(MessageType)
	{
		case EScriptDiagnosticMessageType::Type::Warning:
			Severity = EMessageSeverity::Warning;
			break;
		case EScriptDiagnosticMessageType::Type::Error:
			Severity = EMessageSeverity::Error;
			break;
		// EMessageSeverity::CriticalError is deprecated
		// EMessageSeverity::PerformanceWarning is not currently used
		default:
			Severity = EMessageSeverity::Type::Info; 
	}
	return FTokenizedMessage::Create(Severity, MessageStr);
};
