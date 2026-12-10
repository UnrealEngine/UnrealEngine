// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVM/VVMRuntimeError.h"
#include "AutoRTFM.h"
#include "Blueprint/BlueprintExceptionInfo.h"
#include "HAL/Platform.h"
#include "Misc/StringBuilder.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMDiagnostic.h"
#include "VerseVM/VVMFailureContext.h"

DEFINE_LOG_CATEGORY(LogVerseRuntime);

namespace Verse
{
constexpr SRuntimeDiagnosticInfo DiagnosticInfos[] = {
#define VISIT_DIAGNOSTIC(_Severity, _EnumName, _Description) {.Name = #_EnumName, .Description = _Description, .Severity = ERuntimeDiagnosticSeverity::_Severity},
	VERSE_RUNTIME_GLITCH_ENUM_DIAGNOSTICS(VISIT_DIAGNOSTIC)
#undef VISIT_DIAGNOSTIC
};

const SRuntimeDiagnosticInfo& GetRuntimeDiagnosticInfo(const ERuntimeDiagnostic Diagnostic)
{
	if (ensureMsgf(size_t(Diagnostic) < UE_ARRAY_COUNT(DiagnosticInfos), TEXT("Invalid runtime diagnostic enum: %zu"), static_cast<size_t>(Diagnostic)))
	{
		return DiagnosticInfos[size_t(Diagnostic)];
	}
	// Just return that an unknown internal error occurred if the code can't be found
	return DiagnosticInfos[size_t(ERuntimeDiagnostic::ErrRuntime_Internal)];
}

FString AsFormattedString(const ERuntimeDiagnostic& Diagnostic, const FText& MessageText)
{
	const SRuntimeDiagnosticInfo& Info = GetRuntimeDiagnosticInfo(Diagnostic);
	TStringBuilder<128> Result;
	Result.Appendf(TEXT("%hs: %hs"), Info.Name, Info.Description);
	if (!MessageText.IsEmpty())
	{
		Result.Appendf(TEXT(" (%s)"), *MessageText.ToString());
	}
	return FString(Result);
}

#if WITH_VERSE_VM || WITH_VERSE_BPVM || defined(__INTELLISENSE__)
static void ReportRuntimeError(ERuntimeDiagnostic Diagnostic, const FText& MessageText, const FString& RuntimeErrorText)
{
	if (FVerseRuntimeErrorDelegates::bLogErrors)
	{
		UE_LOGF(LogVerseRuntime, Error, "%ls", *RuntimeErrorText);
	}
	FVerseRuntimeErrorDelegates::OnVerseRuntimeError.Broadcast(Diagnostic, MessageText, RuntimeErrorText);
	if (verse::FContentScopeGuard::IsActive())
	{
		verse::FContentScopeGuard::GetActiveScope()->Terminate();
	}
}

static FString FormatRuntimeError(ERuntimeDiagnostic Diagnostic, const FText& MessageText)
{
	TStringBuilder<256> MessageBuilder;
	MessageBuilder.Appendf(TEXT("%s\n\n"), *AsFormattedString(Diagnostic, MessageText));
	FormatCallstack(MessageBuilder, ECallstackOptions::TruncateStack | ECallstackOptions::UseRelativeSourcePaths);
	return FString(MessageBuilder);
}
#endif

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void FContext::RaiseVerseRuntimeError(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText)
{
	if (Verse::CVarBreakOnVerseRuntimeError->GetBool() == true && FPlatformMisc::IsDebuggerPresent())
	{
		PLATFORM_BREAK();
	}

	// Capture the callstack before the cascading abort unwinds it.
	FString RuntimeErrorText = FormatRuntimeError(Diagnostic, MessageText);
	if (AutoRTFM::IsTransactional())
	{
		AutoRTFM::OnComplete<AutoRTFM::EOpenBehavior::SameAsClosed>([Diagnostic, MessageText, RuntimeErrorText] {
			ReportRuntimeError(Diagnostic, MessageText, RuntimeErrorText);
		});

		// Abort all the transactions.
		// This will pop *all* the AutoRTFM transactions from the AutoRTFM transaction stack.
		AutoRTFM::CascadingAbortTransaction();

		// Abort all the transactions owned by the VM.
		FRunningContext RunningContext = FRunningContextPromise{};
		if (FNativeFrame* NativeFrame = RunningContext.NativeFrame())
		{
			VFailureContext* Failure = NativeFrame->RootFailureContext();
			Failure->CascadingFail<FTransaction::EAbortMode::AutoRTFMTransactionAlreadyAborted>(RunningContext);
		}
	}
	else
	{
		FRunningContext RunningContext = FRunningContextPromise{};
		if (FNativeFrame* NativeFrame = RunningContext.NativeFrame())
		{
			VFailureContext* Failure = NativeFrame->RootFailureContext();
			Failure->CascadingFail<FTransaction::EAbortMode::Default>(RunningContext);
		}

		ReportRuntimeError(Diagnostic, MessageText, RuntimeErrorText);
	}
}

void RaiseVerseRuntimeError(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText)
{
	AutoRTFM::Open([Diagnostic, Str = MessageText.BuildSourceString()] {
		FText MessageTextCopy = FText::FromString(Str);

		FRunningContext RunningContext = FRunningContextPromise{};
		RunningContext.RaiseVerseRuntimeError(Diagnostic, MessageTextCopy);
	});
}
#endif
#if WITH_VERSE_BPVM
AUTORTFM_DISABLE static void DoRaiseVerseRuntimeErrorInOpen(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText, const FString& RuntimeErrorText)
{
	FVerseRuntimeErrorDelegates::OnUnwindRuntimeError.Broadcast();
	ReportRuntimeError(Diagnostic, MessageText, RuntimeErrorText);
	if (FFrame* Frame = FFrame::GetThreadLocalTopStackFrame())
	{
		FBlueprintExceptionInfo ExceptionInfo(EBlueprintExceptionType::AbortExecution, MessageText);
		FBlueprintCoreDelegates::ThrowScriptException(Frame->Object, *Frame, ExceptionInfo);
	}
}

void RaiseVerseRuntimeError(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText)
{
	if (Verse::CVarBreakOnVerseRuntimeError->GetBool() == true && FPlatformMisc::IsDebuggerPresent())
	{
		PLATFORM_BREAK();
	}

	// Capture the callstack before the cascading abort unwinds it.
	FString RuntimeErrorText = FormatRuntimeError(Diagnostic, MessageText);
	if (AutoRTFM::IsTransactional())
	{
		// We use a cascading abort here because when a runtime error occurs, script execution is entirely halted.
		// Runtime errors are unrecoverable.
		AutoRTFM::OnComplete<AutoRTFM::EOpenBehavior::SameAsClosed>([Diagnostic, Str = MessageText.BuildSourceString(), RuntimeErrorText = MoveTemp(RuntimeErrorText)] {
			FText MessageTextCopy = FText::FromString(Str);
			DoRaiseVerseRuntimeErrorInOpen(Diagnostic, MessageTextCopy, RuntimeErrorText);
		});
		AutoRTFM::CascadingAbortTransaction();
	}
	else
	{
		DoRaiseVerseRuntimeErrorInOpen(Diagnostic, MessageText, RuntimeErrorText);
	}
}
#endif

} // namespace Verse

#if WITH_VERSE_BPVM
FVerseUnwindRuntimeErrorHandler FVerseRuntimeErrorDelegates::OnUnwindRuntimeError;
#endif

bool FVerseRuntimeErrorDelegates::bLogErrors = true;
FVerseRuntimeReportHandler FVerseRuntimeErrorDelegates::OnVerseRuntimeError;
