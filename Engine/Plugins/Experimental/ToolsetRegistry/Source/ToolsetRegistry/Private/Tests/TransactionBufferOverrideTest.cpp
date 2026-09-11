// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
#endif

#include "ToolsetRegistry/TransactionBufferOverride.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::ToolsetRegistry::TransactionBufferOverrideTest
{
	// A capture buffer standing in for the one a host would hand down. Initialized like the
	// editor's own so installing it is representative.
	inline TStrongObjectPtr<UTransBuffer> MakeCaptureBuffer()
	{
		TStrongObjectPtr<UTransBuffer> Buffer(NewObject<UTransBuffer>(GetTransientPackage()));
		Buffer->Initialize(1 * 1024 * 1024);
		return Buffer;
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
			// The whole mechanism: a call's edits land in the host's buffer instead of the
			// editor's own, and only while the call is actually occupying the game thread.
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
			// Why the buffer rides the context: two hosts can dispatch through one registry, and
			// neither may capture into the other's buffer. A single installed buffer could not
			// tell them apart.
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
			// An asynchronous tool resumes many times. Between its bursts the editor must own its
			// undo buffer again, or edits the user makes in the gaps land in the agent's capture.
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
	});

	Describe(TEXT("A call given no capture buffer"), [this]()
	{
		It(TEXT("leaves the editor's undo buffer alone"), [this]()
		{
			// The ordinary case, and what every host with no undo story gets. Bracketing a call
			// that has nothing to capture into must cost nothing and say nothing.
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

		It(TEXT("does not restore a buffer some other override owns"), [this]()
		{
			// A burst that installed nothing must not put back whatever an unrelated override
			// saved; that would hand the editor a buffer mid-capture.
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

	Describe(TEXT("Overrides destroyed out of order"), [this]()
	{
		It(TEXT("restores only the buffer it saved, and nothing once displaced"), [this]()
		{
			// Each override owns only the redirect it installed. Destroying the outer one first
			// would put back a buffer the inner one has since displaced, silently discarding the
			// inner redirect; it refuses instead. Nothing then walks the nest back to the
			// editor's own buffer - the inner override restores what it saved, which is the
			// outer capture buffer - so callers must destroy in reverse order of construction.
			if (!TestNotNull(TEXT("The editor is available"), GEditor)) return;
			AddExpectedError(TEXT("no longer the one this override installed"),
				EAutomationExpectedErrorFlags::Contains, 1);

			TStrongObjectPtr<UTransBuffer> OuterBuffer = MakeCaptureBuffer();
			TStrongObjectPtr<UTransBuffer> InnerBuffer = MakeCaptureBuffer();
			UTransactor* const OriginalBuffer = GEditor->Trans;

			TOptional<FTransactionBufferOverride> Outer;
			TOptional<FTransactionBufferOverride> Inner;
			Outer.Emplace(OuterBuffer.Get());
			Inner.Emplace(InnerBuffer.Get());
			if (!TestTrue(TEXT("Outer installed"), Outer->IsActive())) return;
			if (!TestTrue(TEXT("Inner installed"), Inner->IsActive())) return;

			// Destroyed out of order: the outer redirect goes first.
			Outer.Reset();

			TestTrue(TEXT("The inner redirect is untouched"),
				GEditor->Trans == static_cast<UTransactor*>(InnerBuffer.Get()));

			Inner.Reset();
			TestTrue(TEXT("The inner one puts back only what it saved"),
				GEditor->Trans == static_cast<UTransactor*>(OuterBuffer.Get()));

			// Both overrides are gone and the editor is still redirected, so put its buffer back
			// by hand rather than leaving the redirect for the next spec to trip over.
			GEditor->Trans = OriginalBuffer;
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
