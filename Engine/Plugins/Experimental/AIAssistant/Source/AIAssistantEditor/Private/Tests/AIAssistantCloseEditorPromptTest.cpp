// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "AIAssistant.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant::CloseEditorPromptTest
{
	// Records which way an FCloseEditorPrompt asked and answers with Answer. When
	// bConfirmAgainWhileAsking is set, the next question first asks the prompt again, as a
	// second close request does while the first question is up, and records that result.
	struct FCloseEditorQuestionRecorder
	{
		FCloseEditorPrompt Prompt;
		EAppReturnType::Type Answer = EAppReturnType::Yes;
		int32 PlatformMessageBoxCount = 0;
		int32 EditorDialogCount = 0;
		FText LastMessage;
		bool bConfirmAgainWhileAsking = false;
		TArray<bool> ResultsWhileAsking;

		bool Confirm(bool bModalUiSuppressed)
		{
			return Prompt.Confirm(bModalUiSuppressed,
				[this, bModalUiSuppressed](const FText& Message, const FText& Title)
					-> EAppReturnType::Type
				{
					++PlatformMessageBoxCount;
					LastMessage = Message;
					ConfirmAgainIfRequested(bModalUiSuppressed);
					return Answer;
				},
				[this, bModalUiSuppressed](const FText& Message, const FText& Title)
					-> EAppReturnType::Type
				{
					++EditorDialogCount;
					LastMessage = Message;
					ConfirmAgainIfRequested(bModalUiSuppressed);
					return Answer;
				});
		}

		void ConfirmAgainIfRequested(bool bModalUiSuppressed)
		{
			if (bConfirmAgainWhileAsking)
			{
				bConfirmAgainWhileAsking = false;
				ResultsWhileAsking.Add(Confirm(bModalUiSuppressed));
			}
		}
	};
}

BEGIN_DEFINE_SPEC(
	FAIAssistantCloseEditorPromptSpec,
	"AIAssistant.Assistant.CloseEditorPrompt",
	AIAssistantTest::Flags)
	UE::AIAssistant::CloseEditorPromptTest::FCloseEditorQuestionRecorder Recorder;
	// The answer the close dialog's buttons write. A member rather than a local, because the
	// static analyzer does not see the button delegates write a local through its reference.
	EAppReturnType::Type DialogAnswer = EAppReturnType::Cancel;
END_DEFINE_SPEC(FAIAssistantCloseEditorPromptSpec)

void FAIAssistantCloseEditorPromptSpec::Define()
{
	using namespace UE::AIAssistant::CloseEditorPromptTest;

	BeforeEach([this]() -> void
	{
		Recorder = FCloseEditorQuestionRecorder();
	});

	Describe(TEXT("FCloseEditorPrompt"), [this]() -> void
	{
		It(TEXT("asks through the editor dialog while modal UI is allowed"), [this]() -> void
		{
			Recorder.Confirm(/*bModalUiSuppressed*/ false);

			TestEqual(TEXT("EditorDialogCount"), Recorder.EditorDialogCount, 1);
			TestEqual(TEXT("PlatformMessageBoxCount"), Recorder.PlatformMessageBoxCount, 0);
			TestFalse(TEXT("MessageIsEmpty"), Recorder.LastMessage.IsEmpty());
		});

		It(TEXT("asks through the platform message box while modal UI is suppressed"),
			[this]() -> void
		{
			Recorder.Confirm(/*bModalUiSuppressed*/ true);

			TestEqual(TEXT("PlatformMessageBoxCount"), Recorder.PlatformMessageBoxCount, 1);
			TestEqual(TEXT("EditorDialogCount"), Recorder.EditorDialogCount, 0);
			TestFalse(TEXT("MessageIsEmpty"), Recorder.LastMessage.IsEmpty());
		});

		It(TEXT("allows the close when the user answers yes"), [this]() -> void
		{
			Recorder.Answer = EAppReturnType::Yes;

			TestTrue(TEXT("CloseAllowedFromTheEditorDialog"),
				Recorder.Confirm(/*bModalUiSuppressed*/ false));
			TestTrue(TEXT("CloseAllowedFromThePlatformMessageBox"),
				Recorder.Confirm(/*bModalUiSuppressed*/ true));
		});

		It(TEXT("keeps the editor open for any answer other than yes"), [this]() -> void
		{
			for (const EAppReturnType::Type Answer : {EAppReturnType::No, EAppReturnType::Cancel})
			{
				Recorder.Answer = Answer;

				TestFalse(TEXT("CloseAllowedFromTheEditorDialog"),
					Recorder.Confirm(/*bModalUiSuppressed*/ false));
				TestFalse(TEXT("CloseAllowedFromThePlatformMessageBox"),
					Recorder.Confirm(/*bModalUiSuppressed*/ true));
			}
		});

		It(TEXT("refuses a close requested while its question is up without asking again"),
			[this]() -> void
		{
			for (const bool bModalUiSuppressed : {false, true})
			{
				Recorder = FCloseEditorQuestionRecorder();
				Recorder.Answer = EAppReturnType::Yes;
				Recorder.bConfirmAgainWhileAsking = true;

				TestTrue(TEXT("FirstCloseAllowed"), Recorder.Confirm(bModalUiSuppressed));
				TestEqual(TEXT("QuestionCount"),
					Recorder.PlatformMessageBoxCount + Recorder.EditorDialogCount, 1);
				if (TestEqual(TEXT("ResultsWhileAskingCount"),
					Recorder.ResultsWhileAsking.Num(), 1))
				{
					TestFalse(TEXT("CloseAllowedWhileAsking"), Recorder.ResultsWhileAsking[0]);
				}
			}
		});

		It(TEXT("asks again once its earlier question is answered"), [this]() -> void
		{
			Recorder.Answer = EAppReturnType::No;
			TestFalse(TEXT("FirstCloseAllowed"), Recorder.Confirm(/*bModalUiSuppressed*/ true));

			Recorder.Answer = EAppReturnType::Yes;
			TestTrue(TEXT("SecondCloseAllowed"), Recorder.Confirm(/*bModalUiSuppressed*/ true));
			TestEqual(TEXT("PlatformMessageBoxCount"), Recorder.PlatformMessageBoxCount, 2);
		});
	});

	Describe(TEXT("MakeCloseEditorDialogButtons"), [this]() -> void
	{
		It(TEXT("focuses a button that answers no and also answers the Escape key"),
			[this]() -> void
		{
			EAppReturnType::Type Answer = EAppReturnType::Cancel;
			const TArray<SCustomDialog::FButton> Buttons =
				UE::AIAssistant::MakeCloseEditorDialogButtons(Answer);

			int32 FocusedCount = 0;
			for (const SCustomDialog::FButton& Button : Buttons)
			{
				if (!Button.bShouldFocus)
				{
					continue;
				}
				++FocusedCount;
				TestTrue(TEXT("FocusedButtonHasCancelRole"),
					Button.ButtonRole == SCustomDialog::EButtonRole::Cancel);
				Answer = EAppReturnType::Cancel;
				Button.OnClicked.ExecuteIfBound();
				TestEqual(TEXT("FocusedButtonAnswer"), Answer, EAppReturnType::No);
			}
			TestEqual(TEXT("FocusedCount"), FocusedCount, 1);
		});

		It(TEXT("answers yes from one unfocused button that the Enter hotkey does not trigger"),
			[this]() -> void
		{
			DialogAnswer = EAppReturnType::Cancel;
			const TArray<SCustomDialog::FButton> Buttons =
				UE::AIAssistant::MakeCloseEditorDialogButtons(DialogAnswer);

			int32 YesCount = 0;
			for (const SCustomDialog::FButton& Button : Buttons)
			{
				TestFalse(TEXT("ButtonHasConfirmRole"),
					Button.ButtonRole == SCustomDialog::EButtonRole::Confirm);
				DialogAnswer = EAppReturnType::Cancel;
				Button.OnClicked.ExecuteIfBound();
				if (DialogAnswer == EAppReturnType::Yes)
				{
					++YesCount;
					TestFalse(TEXT("YesButtonFocused"), Button.bShouldFocus);
					TestFalse(TEXT("YesButtonPrimary"), Button.bIsPrimary);
				}
			}
			TestEqual(TEXT("YesCount"), YesCount, 1);
			TestEqual(TEXT("ButtonCount"), Buttons.Num(), 2);
		});

		It(TEXT("leaves the answer unchanged when no button is clicked"), [this]() -> void
		{
			EAppReturnType::Type Answer = EAppReturnType::No;
			const TArray<SCustomDialog::FButton> Buttons =
				UE::AIAssistant::MakeCloseEditorDialogButtons(Answer);

			TestEqual(TEXT("Answer"), Answer, EAppReturnType::No);
			TestEqual(TEXT("ButtonCount"), Buttons.Num(), 2);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
