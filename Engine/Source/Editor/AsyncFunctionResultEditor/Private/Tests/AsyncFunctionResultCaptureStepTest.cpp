// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "AsyncFunctionResult/AsyncFunctionResultContext.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AsyncFunctionResult::Tests
{
	// A capture buffer standing in for the one a host hands down on the context. Initialized
	// like the editor's own so installing it is representative.
	TStrongObjectPtr<UTransBuffer> MakeCaptureBuffer()
	{
		TStrongObjectPtr<UTransBuffer> Buffer(NewObject<UTransBuffer>(GetTransientPackage()));
		Buffer->Initialize(1 * 1024 * 1024);
		return Buffer;
	}

	UE::AsyncFunctionResult::FAsyncFunctionResultContext ContextWithCaptureBuffer(UTransactor* Buffer)
	{
		UE::AsyncFunctionResult::FAsyncFunctionResultContext Context;
		Context.CaptureBuffer = Buffer;
		return Context;
	}
}

BEGIN_DEFINE_SPEC(
	FAsyncFunctionResultTestCaptureStep,
	"System.AsyncFunctionResult.AsyncFunctionResult.CaptureStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FAsyncFunctionResultTestCaptureStep)

AUTORTFM_DISABLE
void FAsyncFunctionResultTestCaptureStep::Define()
{
	using namespace UE::AsyncFunctionResult::Tests;

	It(TEXT("installs the call's capture buffer for a step and restores the editor's after"),
		[this]
	{
		// The whole mechanism an async tool needs: its edits land in its own call's buffer, and
		// only while it is actually running a step. The carrier is what a stepped driver can
		// hold across the gaps, so it is what opens and closes the step.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
		TStrongObjectPtr<UAsyncFunctionResult> Result(NewObject<UAsyncFunctionResult>());
		Result->SetToolCallContext(ContextWithCaptureBuffer(Buffer.Get()));

		UTransactor* const EditorsOwnBuffer = GEditor->Trans;

		TestTrue(TEXT("the step opens"), Result->BeginCaptureStep());
		TestTrue(TEXT("the call's buffer is installed during the step"),
			GEditor->Trans == static_cast<UTransactor*>(Buffer.Get()));

		Result->EndCaptureStep();
		TestTrue(TEXT("the editor's own buffer is back after the step"),
			GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("refuses a step when no context has been installed"), [this]
	{
		// A tool dispatched by a host that tracks nothing has nothing to capture into. It still
		// runs; it is just not attributed.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UAsyncFunctionResult> Result(NewObject<UAsyncFunctionResult>());
		UTransactor* const EditorsOwnBuffer = GEditor->Trans;

		AddExpectedMessage(
			TEXT("'.*' was asked for a capture step before a tool call context was installed"),
			ELogVerbosity::Type::Warning, EAutomationExpectedMessageFlags::Contains, 1, true);
		TestFalse(TEXT("no step to open"), Result->BeginCaptureStep());
		TestTrue(TEXT("the editor's buffer is untouched"), GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("refuses a step when the installed context carries no capture buffer"), [this]
	{
		// A host that identifies its calls but is not capturing their edits, so the context is
		// present and the buffer is not.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UAsyncFunctionResult> Result(NewObject<UAsyncFunctionResult>());
		Result->SetToolCallContext(UE::AsyncFunctionResult::FAsyncFunctionResultContext{});
		UTransactor* const EditorsOwnBuffer = GEditor->Trans;

		TestFalse(TEXT("no step to open"), Result->BeginCaptureStep());
		TestTrue(TEXT("the editor's buffer is untouched"), GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("reports no step to open when one is already open, leaving it installed"), [this]
	{
		// A caller that asks twice is told it acquired nothing, so its pairing logic will not
		// close a step it did not open. The buffer is already installed, so the inner work is
		// attributed to the same call either way.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
		TStrongObjectPtr<UAsyncFunctionResult> Result(NewObject<UAsyncFunctionResult>());
		Result->SetToolCallContext(ContextWithCaptureBuffer(Buffer.Get()));

		UTransactor* const EditorsOwnBuffer = GEditor->Trans;
		TestTrue(TEXT("the first step opens"), Result->BeginCaptureStep());

		TestFalse(TEXT("the second acquires nothing"), Result->BeginCaptureStep());
		TestTrue(TEXT("and the first step's buffer is still installed"),
			GEditor->Trans == static_cast<UTransactor*>(Buffer.Get()));

		Result->EndCaptureStep();
		TestTrue(TEXT("one end closes the one step"), GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("ignores an end with no step open"), [this]
	{
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
		TStrongObjectPtr<UAsyncFunctionResult> Result(NewObject<UAsyncFunctionResult>());
		Result->SetToolCallContext(ContextWithCaptureBuffer(Buffer.Get()));

		UTransactor* const EditorsOwnBuffer = GEditor->Trans;
		Result->EndCaptureStep();
		Result->EndCaptureStep();
		TestTrue(TEXT("the editor's buffer is untouched"), GEditor->Trans == EditorsOwnBuffer);
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
