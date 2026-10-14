// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectFunctionToolCallTest.h"

#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
#endif

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "AsyncFunctionResult/AsyncFunctionResultContext.h"
#include "ToolsetRegistry/TransactionBufferOverride.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::ToolsetRegistry::TransactionBufferOverrideTest
{
	// Initialized like the editor's own, so installing it is representative.
	inline TStrongObjectPtr<UTransBuffer> MakeCaptureBuffer()
	{
		TStrongObjectPtr<UTransBuffer> Buffer(NewObject<UTransBuffer>(GetTransientPackage()));
		Buffer->Initialize(1 * 1024 * 1024);
		return Buffer;
	}

	// RF_Transactional is what makes Modify() eligible to be recorded, so without it these
	// specs could not tell "not transactional" from "no transaction".
	inline TStrongObjectPtr<UToolCallFakeClass> MakeEditableObject()
	{
		return TStrongObjectPtr<UToolCallFakeClass>(
			NewObject<UToolCallFakeClass>(
				GetTransientPackage(), NAME_None, RF_Transactional));
	}
}

BEGIN_DEFINE_SPEC(FTransactionBufferOverrideSpec,
	"AIAssistant.ToolsetRegistry.TransactionBufferOverrideSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FTransactionBufferOverrideSpec)

void FTransactionBufferOverrideSpec::Define()
{
	using namespace UE::ToolsetRegistry;
	using namespace UE::ToolsetRegistry::TransactionBufferOverrideTest;

	Describe(TEXT("A call given a capture buffer"), [this]()
	{
		It(TEXT("redirects the editor's undo buffer for the burst and restores it after"),
			[this]()
		{
			// The whole mechanism: edits land in the host's buffer, and only while the call
			// occupies the game thread.
			if (!TestNotNull(TEXT("The editor is available"), GEditor)) return;

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			UTransactor* const OriginalBuffer = GEditor->Trans;

			UTransactor* DuringBurst = nullptr;
			bool bActiveDuringBurst = false;
			{
				const FTransactionBufferOverride CaptureOverride(Buffer.Get());
				DuringBurst = GEditor->Trans;
				bActiveDuringBurst = CaptureOverride.IsActive();
			}

			TestTrue(TEXT("The capture buffer is installed for the burst"),
				DuringBurst == static_cast<UTransactor*>(Buffer.Get()));
			TestTrue(TEXT("And the override reports itself active"), bActiveDuringBurst);
			TestTrue(TEXT("The editor's own buffer is back afterwards"),
				GEditor->Trans == OriginalBuffer);
		});

		It(TEXT("installs each call's own buffer"), [this]()
		{
			// Two hosts dispatch through one registry and neither may capture into the
			// other's buffer, which is why the buffer rides the context.
			if (!TestNotNull(TEXT("The editor is available"), GEditor)) return;

			TStrongObjectPtr<UTransBuffer> FirstHostBuffer = MakeCaptureBuffer();
			TStrongObjectPtr<UTransBuffer> SecondHostBuffer = MakeCaptureBuffer();

			UTransactor* DuringFirst = nullptr;
			{
				const FTransactionBufferOverride CaptureOverride(FirstHostBuffer.Get());
				DuringFirst = GEditor->Trans;
			}

			UTransactor* DuringSecond = nullptr;
			{
				const FTransactionBufferOverride CaptureOverride(SecondHostBuffer.Get());
				DuringSecond = GEditor->Trans;
			}

			TestTrue(TEXT("The first host captured into its own buffer"),
				DuringFirst == static_cast<UTransactor*>(FirstHostBuffer.Get()));
			TestTrue(TEXT("The second host captured into its own buffer"),
				DuringSecond == static_cast<UTransactor*>(SecondHostBuffer.Get()));
		});

		It(TEXT("restores the editor's buffer between consecutive bursts of one call"), [this]()
		{
			// Between an async tool's bursts the editor must own its buffer again, or the
			// user's edits in the gaps land in the agent's capture.
			if (!TestNotNull(TEXT("The editor is available"), GEditor)) return;

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			UTransactor* const OriginalBuffer = GEditor->Trans;

			{
				const FTransactionBufferOverride CaptureOverride(Buffer.Get());
			}
			UTransactor* const BetweenBursts = GEditor->Trans;

			UTransactor* DuringSecondBurst = nullptr;
			{
				const FTransactionBufferOverride CaptureOverride(Buffer.Get());
				DuringSecondBurst = GEditor->Trans;
			}

			TestTrue(TEXT("The editor owns its buffer between bursts"),
				BetweenBursts == OriginalBuffer);
			TestTrue(TEXT("And the capture buffer is installed again for the next burst"),
				DuringSecondBurst == static_cast<UTransactor*>(Buffer.Get()));
			TestTrue(TEXT("And restored at the end"), GEditor->Trans == OriginalBuffer);
		});

		It(TEXT("records an edit the work made without a transaction of its own"), [this]()
		{
			// Installing is not enough: Modify() reaches a buffer only through GUndo, which
			// only Begin sets. Its return value is whether it reached one.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			TStrongObjectPtr<UToolCallFakeClass> EditedObject = MakeEditableObject();

			bool bRecordedDuringBurst = false;
			{
				const FTransactionBufferOverride CaptureOverride(Buffer.Get());
				bRecordedDuringBurst = EditedObject->Modify();
				EditedObject->Float = 1.0f;
			}

			TestTrue(TEXT("The edit was recorded"), bRecordedDuringBurst);
			TestFalse(TEXT("And an edit outside the burst is not"), EditedObject->Modify());
		});

		It(TEXT("keeps recording after work that opened its own transaction closes it"),
			[this]()
		{
			// A tool's own transaction must nest rather than replace, or its End() takes
			// GUndo away and strands every edit after it.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			TStrongObjectPtr<UToolCallFakeClass> EditedObject = MakeEditableObject();

			bool bRecordedInsideWorkTransaction = false;
			bool bRecordedAfterWorkTransaction = false;
			{
				const FTransactionBufferOverride CaptureOverride(Buffer.Get());

				GEditor->BeginTransaction(
					FText::FromString(TEXT("Work's own transaction")));
				bRecordedInsideWorkTransaction = EditedObject->Modify();
				EditedObject->Float = 1.0f;
				GEditor->EndTransaction();

				bRecordedAfterWorkTransaction = EditedObject->Modify();
				EditedObject->Float = 2.0f;
			}

			TestTrue(TEXT("The edit inside the work's transaction was recorded"),
				bRecordedInsideWorkTransaction);
			TestTrue(TEXT("And so was the one after the work closed it"),
				bRecordedAfterWorkTransaction);
		});

		It(TEXT("reports work that cancelled the transaction the span opened"), [this]()
		{
			// Cancel takes every nested level at once, so the work cannot cancel only its
			// own: GUndo goes with it and the rest of the span records nothing. Nothing
			// here can prevent that, so the span says so rather than losing it silently.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}
			AddExpectedError(TEXT("cancelled the transaction this span opened"),
				EAutomationExpectedErrorFlags::Contains, 1);

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			TStrongObjectPtr<UToolCallFakeClass> EditedObject = MakeEditableObject();
			UTransactor* const OriginalBuffer = GEditor->Trans;

			bool bRecordedAfterCancel = true;
			{
				const FTransactionBufferOverride CaptureOverride(Buffer.Get());
				EditedObject->Modify();
				EditedObject->Float = 1.0f;

				GEditor->BeginTransaction(FText::FromString(TEXT("Work's own")));
				GEditor->CancelTransaction(0);

				bRecordedAfterCancel = EditedObject->Modify();
			}

			TestFalse(TEXT("Edits after the cancel reached no buffer"), bRecordedAfterCancel);
			TestTrue(TEXT("The editor's buffer was still restored"),
				GEditor->Trans == OriginalBuffer);
		});

		It(TEXT("closes a transaction the work left open, keeping what the span captured"),
			[this]()
		{
			// One End() closes only the override's own level, so an unbalanced Begin would
			// otherwise leave GUndo naming a transaction on a buffer the span has released.
			// Begin nests on one transaction, so the edits made before the work's Begin are
			// in that same transaction and have to survive closing it.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}
			AddExpectedError(TEXT("left a transaction open on the installed buffer"),
				EAutomationExpectedErrorFlags::Contains, 1);

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			TStrongObjectPtr<UToolCallFakeClass> EditedObject = MakeEditableObject();

			{
				const FTransactionBufferOverride CaptureOverride(Buffer.Get());
				EditedObject->Modify();
				EditedObject->Float = 1.0f;

				GEditor->BeginTransaction(FText::FromString(TEXT("Never ended")));
				EditedObject->Modify();
				EditedObject->Float = 2.0f;
			}

			TestFalse(TEXT("The buffer holds no transaction afterwards"), Buffer->IsActive());
			TestEqual(TEXT("And kept the span's transaction rather than discarding it"),
				Buffer->GetQueueLength(), 1);
			TestFalse(TEXT("An edit afterwards reaches no buffer"), EditedObject->Modify());
		});
	});

	Describe(TEXT("An override constructed over an open transaction"), [this]()
	{
		It(TEXT("installs nothing and leaves that transaction recording"), [this]()
		{
			// Beginning on the capture buffer would take GUndo from the open transaction,
			// and the override's End() cannot give it back.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}
			AddExpectedError(TEXT("has a transaction open"),
				EAutomationExpectedErrorFlags::Contains, 1);

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			TStrongObjectPtr<UToolCallFakeClass> EditedObject = MakeEditableObject();
			UTransactor* const OriginalBuffer = GEditor->Trans;

			GEditor->BeginTransaction(FText::FromString(TEXT("The editor's own")));
			bool bReportedActive = true;
			bool bRecordedDuringBurst = false;
			UTransactor* DuringBurst = nullptr;
			{
				const FTransactionBufferOverride CaptureOverride(Buffer.Get());
				bReportedActive = CaptureOverride.IsActive();
				DuringBurst = GEditor->Trans;
				bRecordedDuringBurst = EditedObject->Modify();
				EditedObject->Float = 1.0f;
			}
			GEditor->EndTransaction();

			TestFalse(TEXT("The override reports itself inactive"), bReportedActive);
			TestTrue(TEXT("The editor's buffer was never displaced"),
				DuringBurst == OriginalBuffer);
			TestTrue(TEXT("And the open transaction kept recording"), bRecordedDuringBurst);
			TestEqual(TEXT("The refused buffer holds no transaction"),
				Buffer->GetQueueLength(), 0);
		});

	});

	Describe(TEXT("A call given no capture buffer"), [this]()
	{
		It(TEXT("leaves the editor's undo buffer alone"), [this]()
		{
			// The ordinary case for a host with no undo story: cost nothing, say nothing.
			if (!TestNotNull(TEXT("The editor is available"), GEditor)) return;

			UTransactor* const OriginalBuffer = GEditor->Trans;

			UTransactor* DuringBurst = nullptr;
			bool bCapturing = false;
			{
				const FTransactionBufferOverride CaptureOverride(nullptr);
				DuringBurst = GEditor->Trans;
				bCapturing = CaptureOverride.IsActive();
			}

			TestTrue(TEXT("Untouched during the burst"), DuringBurst == OriginalBuffer);
			TestFalse(TEXT("No redirect was installed"), bCapturing);
			TestTrue(TEXT("Still untouched afterwards"), GEditor->Trans == OriginalBuffer);
		});

		It(TEXT("leaves another override's redirect alone when it installs nothing"), [this]()
		{
			// Restoring here would hand the editor a buffer another override is mid-capture on.
			if (!TestNotNull(TEXT("The editor is available"), GEditor)) return;

			TStrongObjectPtr<UTransBuffer> ForeignBuffer = MakeCaptureBuffer();
			UTransactor* const OriginalBuffer = GEditor->Trans;
			TOptional<FTransactionBufferOverride> ForeignOverride;
			ForeignOverride.Emplace(ForeignBuffer.Get());
			if (!TestTrue(TEXT("An unrelated override is installed"),
				ForeignOverride->IsActive())) return;

			{
				const FTransactionBufferOverride CaptureOverride(nullptr);
			}

			TestTrue(TEXT("The unrelated override still stands"),
				GEditor->Trans == static_cast<UTransactor*>(ForeignBuffer.Get()));

			ForeignOverride.Reset();
			TestTrue(TEXT("And restoring it is still the owner's to do"),
				GEditor->Trans == OriginalBuffer);
		});
	});

	// Nesting is refused, so a displaced redirect can only come from code assigning
	// GEditor->Trans directly. These pin that such a redirect is left entirely alone.
	Describe(TEXT("An override whose redirect was replaced"), [this]()
	{
		It(TEXT("leaves the replacement redirect in place instead of restoring its own"),
			[this]()
		{
			// Restoring would discard a redirect this override does not own; whoever
			// replaced it owns putting it back.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}
			AddExpectedError(TEXT("no longer the one this override installed"),
				EAutomationExpectedErrorFlags::Contains, 1);

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			TStrongObjectPtr<UTransBuffer> ReplacementBuffer = MakeCaptureBuffer();
			UTransactor* const OriginalBuffer = GEditor->Trans;

			TOptional<FTransactionBufferOverride> CaptureOverride;
			CaptureOverride.Emplace(Buffer.Get());
			if (!TestTrue(TEXT("The override installed"), CaptureOverride->IsActive()))
			{
				return;
			}

			GEditor->Trans = ReplacementBuffer.Get();
			CaptureOverride.Reset();

			TestTrue(TEXT("The replacement redirect still stands"),
				GEditor->Trans == static_cast<UTransactor*>(ReplacementBuffer.Get()));

			// The override left both, so this spec undoes them. Transaction first, or GUndo
			// is stranded on a buffer the next spec would write through.
			Buffer->End();
			GEditor->Trans = OriginalBuffer;
		});

		It(TEXT("leaves the current transaction alone rather than ending it"), [this]()
		{
			// End() acts on GUndo, which names whichever buffer began last - not the one
			// End() is called on. Ending here would finalize the replacement's transaction
			// and leave GUndo null, so the rest of their work records nothing.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}
			AddExpectedError(TEXT("no longer the one this override installed"),
				EAutomationExpectedErrorFlags::Contains, 1);

			TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
			TStrongObjectPtr<UTransBuffer> ReplacementBuffer = MakeCaptureBuffer();
			UTransactor* const OriginalBuffer = GEditor->Trans;

			TOptional<FTransactionBufferOverride> CaptureOverride;
			CaptureOverride.Emplace(Buffer.Get());
			if (!TestTrue(TEXT("The override installed"), CaptureOverride->IsActive()))
			{
				return;
			}

			GEditor->Trans = ReplacementBuffer.Get();
			CaptureOverride.Reset();

			TestNotNull(TEXT("A transaction is still the current one"), GUndo);
			// The absolute count, not a before/after comparison: an override that never opened
			// a transaction would hold the buffer at zero across the destruction and compare
			// equal to itself.
			TestEqual(TEXT("And the buffer still holds the one transaction it opened"),
				Buffer->GetQueueLength(), 1);

			// The unfinished transaction is this spec's to clean up, since the override
			// deliberately left it: end it on the buffer that opened it, then restore.
			Buffer->End();
			GEditor->Trans = OriginalBuffer;
		});
	});

	Describe(TEXT("An override constructed while another is installed"), [this]()
	{
		It(TEXT("installs nothing and reports itself inactive"), [this]()
		{
			// Overrides do not nest: the inner one would take GUndo from the outer and never
			// give it back. Refusing leaves the installed span's redirect and transaction
			// exactly as they were, and tells the caller its work will not be captured.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}
			AddExpectedError(TEXT("an override is already installed"),
				EAutomationExpectedErrorFlags::Contains, 1);

			TStrongObjectPtr<UTransBuffer> InstalledBuffer = MakeCaptureBuffer();
			TStrongObjectPtr<UTransBuffer> RefusedBuffer = MakeCaptureBuffer();
			UTransactor* const OriginalBuffer = GEditor->Trans;

			bool bSecondReportedActive = true;
			UTransactor* DuringSecond = nullptr;
			{
				const FTransactionBufferOverride FirstOverride(InstalledBuffer.Get());
				if (!TestTrue(TEXT("The first override installed"), FirstOverride.IsActive()))
				{
					return;
				}

				{
					const FTransactionBufferOverride SecondOverride(RefusedBuffer.Get());
					bSecondReportedActive = SecondOverride.IsActive();
					DuringSecond = GEditor->Trans;
				}

				TestTrue(TEXT("The first override still holds the redirect after the second "
					"is gone"),
					GEditor->Trans == static_cast<UTransactor*>(InstalledBuffer.Get()));
			}

			TestFalse(TEXT("The second override reports itself inactive"),
				bSecondReportedActive);
			TestTrue(TEXT("And never displaced the first one's redirect"),
				DuringSecond == static_cast<UTransactor*>(InstalledBuffer.Get()));
			TestEqual(TEXT("The refused buffer holds no transaction"),
				RefusedBuffer->GetQueueLength(), 0);
			TestTrue(TEXT("And the editor's own buffer is back at the end"),
				GEditor->Trans == OriginalBuffer);
		});

		It(TEXT("installs again once the earlier override has been destroyed"), [this]()
		{
			// The refusal must not latch. A span that ends releases its claim, or one leaked
			// or displaced override would lock capture out for the rest of the session.
			if (!TestNotNull(TEXT("The editor is available"), GEditor))
			{
				return;
			}

			TStrongObjectPtr<UTransBuffer> FirstBuffer = MakeCaptureBuffer();
			TStrongObjectPtr<UTransBuffer> SecondBuffer = MakeCaptureBuffer();

			{
				const FTransactionBufferOverride FirstOverride(FirstBuffer.Get());
			}

			const FTransactionBufferOverride SecondOverride(SecondBuffer.Get());
			TestTrue(TEXT("The later override installs"), SecondOverride.IsActive());
			TestTrue(TEXT("And its buffer is the installed one"),
				GEditor->Trans == static_cast<UTransactor*>(SecondBuffer.Get()));
		});
	});
}

namespace UE::AsyncFunctionResult::Tests
{
	// A capture buffer standing in for the one a host hands down on the context. Initialized
	// like the editor's own so installing it is representative.
	inline TStrongObjectPtr<UTransBuffer> MakeCaptureBuffer()
	{
		TStrongObjectPtr<UTransBuffer> Buffer(NewObject<UTransBuffer>(GetTransientPackage()));
		Buffer->Initialize(1 * 1024 * 1024);
		return Buffer;
	}

	inline UE::AsyncFunctionResult::FAsyncFunctionResultContext ContextWithCaptureBuffer(UTransactor* Buffer)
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

	It(TEXT("installs each call's own buffer"), [this]
	{
		// Why the step lives on the carrier rather than on the registry: overlapping calls each
		// capture into their own buffer, so there is no one "currently executing" call to ask.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UTransBuffer> FirstBuffer = MakeCaptureBuffer();
		TStrongObjectPtr<UTransBuffer> SecondBuffer = MakeCaptureBuffer();
		TStrongObjectPtr<UAsyncFunctionResult> First(NewObject<UAsyncFunctionResult>());
		TStrongObjectPtr<UAsyncFunctionResult> Second(NewObject<UAsyncFunctionResult>());
		First->SetToolCallContext(ContextWithCaptureBuffer(FirstBuffer.Get()));
		Second->SetToolCallContext(ContextWithCaptureBuffer(SecondBuffer.Get()));

		UTransactor* const EditorsOwnBuffer = GEditor->Trans;

		TestTrue(TEXT("the first call's step opens"), First->BeginCaptureStep());
		TestTrue(TEXT("the first call's buffer is installed"),
			GEditor->Trans == static_cast<UTransactor*>(FirstBuffer.Get()));
		First->EndCaptureStep();

		TestTrue(TEXT("the second call's step opens"), Second->BeginCaptureStep());
		TestTrue(TEXT("the second call's buffer is installed"),
			GEditor->Trans == static_cast<UTransactor*>(SecondBuffer.Get()));
		Second->EndCaptureStep();

		TestTrue(TEXT("the editor's own buffer is back"), GEditor->Trans == EditorsOwnBuffer);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
