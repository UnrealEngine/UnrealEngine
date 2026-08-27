// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "VerseVM/VVMFailureContext.h"

#if WITH_VERSE_VM
#include "VerseVM/Inline/VVMContextImplInline.h"
#include "VerseVM/VVMFrame.h"
#endif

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

// Captures the fully-formatted Verse runtime error text (diagnostic + message + callstack).
static FString CaptureRuntimeErrorText(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText, const FString& Callstack)
{
	return FVerseRuntimeErrorDelegates::RuntimeErrorTextProvider.IsBound()
			 ? FVerseRuntimeErrorDelegates::RuntimeErrorTextProvider.Execute(Diagnostic, MessageText, Callstack)
			 : FString();
}

#if WITH_VERSE_VM
// Renders the Verse callstack, one frame per line.
AUTORTFM_DISABLE static FString RenderCallstack(const FNativeFrame& TopNativeFrame, const FCallstackData& Callstack)
{
	TStringBuilder<2048> Builder;
	int32 Depth = 0;
	const int32 MaxDepth = CVarTruncatedCallstackMaxDepth.GetValueOnAnyThread();

	auto CountFrame = [&Builder, &Depth, MaxDepth](int32 PreviousLength) {
		if (Builder.Len() > PreviousLength)
		{
			++Depth;
		}
		return Depth >= MaxDepth;
	};

	TopNativeFrame.WalkCallstackFrames(
		Callstack.PC,
		Callstack.Frame,
		Callstack.Task,
		[&Builder, &CountFrame](const FOp* CurrentOp, VFrame* Frame) {
			const int32 PreviousLength = Builder.Len();
			Frame->GetStackDescription(Builder, CurrentOp);
			return CountFrame(PreviousLength);
		},
		[&Builder, &CountFrame](const FNativeFrame* NativeFrame) {
			const int32 PreviousLength = Builder.Len();
			NativeFrame->GetStackDescription(Builder);
			return CountFrame(PreviousLength);
		});

	return FString(Builder);
}

void FContext::RaiseVerseRuntimeError(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText, const FCallstackData& Callstack)
{
	AutoRTFM::UnreachableIfClosed("#jira SOL-8415");

	if (Verse::CVarBreakOnVerseRuntimeError->GetBool() == true && FPlatformMisc::IsDebuggerPresent())
	{
		PLATFORM_BREAK();
	}

	// Render the callstack and capture the formatted runtime error text now, while the Verse stack is still intact.
	// The abort below unwinds it, so by the time we broadcast neither can be re-acquired by subscribers.
	FString CallstackText;
	if (const FNativeFrame* TopNativeFrame = NativeFrame())
	{
		CallstackText = RenderCallstack(*TopNativeFrame, Callstack);
	}
	const FString RuntimeErrorText = CaptureRuntimeErrorText(Diagnostic, MessageText, CallstackText);

	FRunningContext RunningContext(FRunningContextPromise{});
	if (Verse::FNativeFrame* NativeFrame = RunningContext.NativeFrame())
	{
		VFailureContext* Failure = NativeFrame->RootFailureContext();

		// Abort all the transactions.
		// This will pop *all* the AutoRTFM transactions from the AutoRTFM transaction stack.
		AutoRTFM::CascadingAbortTransaction();

		// Abort all the transactions owned by the VVM.
		Failure->Fail<FTransaction::EAbortMode::AutoRTFMTransactionAlreadyAborted>(RunningContext);
	}

	// After the rollback, report the runtime error and terminate the active content scope.
	if (verse::FContentScopeGuard::IsActive())
	{
		// TODO: (yiliang.siew) Eventually, this needs to _not_ be gated by whether a content scope is
		// active. However, previously (`30.40`) we didn't broadcast this unless there was an execution scope active,
		// and by doing that now, we'd end up generating runtime errors when `block`s in `creative_object` subtypes
		// run during level load, thus failing things like cooks, or even opening the project.
		FVerseRuntimeErrorDelegates::OnVerseRuntimeError.Broadcast(Diagnostic, MessageText, RuntimeErrorText);
		verse::FContentScopeGuard::GetActiveScope()->Terminate();
	}
}

void RaiseVerseRuntimeError(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText)
{
	AutoRTFM::Open([Diagnostic, Str = MessageText.BuildSourceString()] {
		FText MessageTextCopy = FText::FromString(Str);

		FRunningContext RunningContext{FRunningContextPromise{}};
		RunningContext.RaiseVerseRuntimeError(Diagnostic, MessageTextCopy);
	});
}
#else
static void DoRaiseVerseRuntimeErrorInOpen(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText, const FString& RuntimeErrorText)
{
	// This method is only to be called in the open, so let's make sure that is the case!
	AutoRTFM::UnreachableIfClosed("#jira SOL-8415");

	FVerseRuntimeErrorDelegates::OnUnwindRuntimeError.Broadcast(Diagnostic, MessageText);

	if (verse::FContentScopeGuard::IsActive())
	{
		// TODO: (yiliang.siew) Eventually, this needs to _not_ be gated by whether a content scope is
		// active. However, previously (`30.40`) we didn't broadcast this unless there was an execution scope active,
		// and by doing that now, we'd end up generating runtime errors when `block`s in `creative_object` subtypes
		// run during level load, thus failing things like cooks, or even opening the project.
		FVerseRuntimeErrorDelegates::OnVerseRuntimeError.Broadcast(Diagnostic, MessageText, RuntimeErrorText);
		verse::FContentScopeGuard::GetActiveScope()->Terminate();
	}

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

	if (AutoRTFM::IsTransactional())
	{
		// Capture the runtime error text before the cascading abort unwinds the stack.
		FString RuntimeErrorText = CaptureRuntimeErrorText(Diagnostic, MessageText, {});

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
		const FString RuntimeErrorText = CaptureRuntimeErrorText(Diagnostic, MessageText, {});
		DoRaiseVerseRuntimeErrorInOpen(Diagnostic, MessageText, RuntimeErrorText);
	}
}
#endif

void RaiseVerseRuntimeWarning(const Verse::ERuntimeDiagnostic Diagnostic, const FText& MessageText)
{
	// The warning does not stop execution, so no transactional code is needed. Warnings only ever originate in
	// native code, so the reporting side can source their callstack itself.
	const FString RuntimeErrorText = CaptureRuntimeErrorText(Diagnostic, MessageText, {});
	FVerseRuntimeWarningDelegates::OnVerseRuntimeWarning.Broadcast(Diagnostic, MessageText, RuntimeErrorText);
}

} // namespace Verse

#if !WITH_VERSE_VM
FVerseUnwindRuntimeErrorHandler FVerseRuntimeErrorDelegates::OnUnwindRuntimeError;
#endif

FVerseRuntimeReportHandler FVerseRuntimeErrorDelegates::OnVerseRuntimeError;
FVerseRuntimeReportHandler FVerseRuntimeWarningDelegates::OnVerseRuntimeWarning;
FVerseRuntimeErrorTextProvider FVerseRuntimeErrorDelegates::RuntimeErrorTextProvider;
