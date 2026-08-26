// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebBrowser.h"
#include "Misc/AutomationTest.h"

#include "AIAssistantCurrentConfig.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	class FWebBrowserSelectionTestAccessor
	{
	public:
		static void SetSelectionState(SAIAssistantWebBrowser& Browser, const FConversationId& ConversationId, uint64 Generation, int32 FailureCount)
		{
			Browser.DesiredConversationId = ConversationId;
			Browser.DesiredConversationGeneration = Generation;
			Browser.DesiredConversationSelectionFailureCount = FailureCount;
			Browser.bDesiredConversationSelectionPending = true;
			Browser.bDesiredConversationRetryScheduled = false;
		}

		static bool HandleSelection(SAIAssistantWebBrowser& Browser, uint64 Generation, bool bSucceeded, const FString& ErrorMessage)
		{
			return Browser.HandleDesiredConversationSelection(Generation, bSucceeded, ErrorMessage);
		}

		static bool HasDesiredConversation(const SAIAssistantWebBrowser& Browser) { return Browser.DesiredConversationId.IsSet(); }
		static bool IsSelectionPending(const SAIAssistantWebBrowser& Browser) { return Browser.bDesiredConversationSelectionPending; }
		static bool IsRetryScheduled(const SAIAssistantWebBrowser& Browser) { return Browser.bDesiredConversationRetryScheduled; }
		static uint64 GetSelectionGeneration(const SAIAssistantWebBrowser& Browser) { return Browser.DesiredConversationGeneration; }
		static void ResetSelectionAttempt(SAIAssistantWebBrowser& Browser) { Browser.ResetDesiredConversationSelectionAttempt(); }
		static void SetRetryScheduled(SAIAssistantWebBrowser& Browser) { Browser.bDesiredConversationRetryScheduled = true; }
		static float GetRetryDelay(int32 FailureCount) { return SAIAssistantWebBrowser::GetConversationSelectionRetryDelay(FailureCount); }
		static FString GetRouteSegment(const FConversationId& ConversationId) { return SAIAssistantWebBrowser::GetConversationRouteSegment(ConversationId); }
		static void SetCurrentConfig(SAIAssistantWebBrowser& Browser, const TSharedPtr<FCurrentConfig>& CurrentConfig) { Browser.CurrentConfig = CurrentConfig; }
	};

	class FConversationSelectionTestBrowser : public SAIAssistantWebBrowser
	{
	public:
		bool RequestConversationSelection(const FConversationId& ConversationId, TFunction<void(bool, FString)> OnComplete) override
		{
			RequestedConversationIds.Add(ConversationId);
			PendingCompletions.Add(MoveTemp(OnComplete));
			return true;
		}

		void NavigateToConversation(const FConversationId& ConversationId) override
		{
			NavigatedConversationIds.Add(ConversationId);
		}

		void CompleteNextRequest(bool bSucceeded, const FString& ErrorMessage = FString())
		{
			TFunction<void(bool, FString)> Completion = MoveTemp(PendingCompletions[0]);
			PendingCompletions.RemoveAt(0);
			Completion(bSucceeded, ErrorMessage);
		}

		TArray<FConversationId> RequestedConversationIds;
		TArray<FConversationId> NavigatedConversationIds;

	private:
		TArray<TFunction<void(bool, FString)>> PendingCompletions;
	};
}

BEGIN_DEFINE_SPEC(FAIAssistantWebBrowserSelectionSpec, "AIAssistant.Assistant.WebBrowser.ConversationSelection", AIAssistantTest::Flags)
	FSimpleMulticastDelegate OnPreExit;
	TSharedPtr<UE::AIAssistant::FCurrentConfig> CurrentConfig;
	TSharedPtr<SAIAssistantWebBrowser> Browser;
END_DEFINE_SPEC(FAIAssistantWebBrowserSelectionSpec)

void FAIAssistantWebBrowserSelectionSpec::Define()
{
	using namespace UE::AIAssistant;

	BeforeEach([this]()
	{
		FCurrentConfig::FConstructorArgs ConstructorArgs;
		ConstructorArgs.OnPreExit = &OnPreExit;
		CurrentConfig = MakeShared<FCurrentConfig>(ConstructorArgs);
		Browser = MakeShared<SAIAssistantWebBrowser>();
		FWebBrowserSelectionTestAccessor::SetCurrentConfig(*Browser, CurrentConfig);
	});
	AfterEach([this]()
	{
		OnPreExit.Broadcast();
		Browser.Reset();
		CurrentConfig.Reset();
		OnPreExit.Clear();
	});

	It("ignores a stale successful selection", [this]()
	{
		FWebBrowserSelectionTestAccessor::SetSelectionState(*Browser, MakeConversationId(TEXT("NewConversation")), 2, 0);
		TestFalse(TEXT("stale selection must not navigate"), FWebBrowserSelectionTestAccessor::HandleSelection(*Browser, 1, true, FString()));
		TestTrue(TEXT("new selection remains desired"), FWebBrowserSelectionTestAccessor::HasDesiredConversation(*Browser));
		TestTrue(TEXT("new selection remains pending"), FWebBrowserSelectionTestAccessor::IsSelectionPending(*Browser));
	});

	It("accepts the current successful selection", [this]()
	{
		FWebBrowserSelectionTestAccessor::SetSelectionState(*Browser, MakeConversationId(TEXT("CurrentConversation")), 2, 0);
		TestTrue(TEXT("current selection can navigate"), FWebBrowserSelectionTestAccessor::HandleSelection(*Browser, 2, true, FString()));
		TestFalse(TEXT("desired selection is cleared"), FWebBrowserSelectionTestAccessor::HasDesiredConversation(*Browser));
		TestFalse(TEXT("selection is no longer pending"), FWebBrowserSelectionTestAccessor::IsSelectionPending(*Browser));
	});

	It("stops after the maximum failure count", [this]()
	{
		FConversationId FailedConversationId;
		FString FailureMessage;
		Browser->OnConversationSelectionFailed.AddLambda([&FailedConversationId, &FailureMessage](const FConversationId& ConversationId, const FString& ErrorMessage)
		{
			FailedConversationId = ConversationId;
			FailureMessage = ErrorMessage;
		});
		FWebBrowserSelectionTestAccessor::SetSelectionState(*Browser, MakeConversationId(TEXT("MissingConversation")), 2, 7);
		TestFalse(TEXT("failed selection cannot navigate"), FWebBrowserSelectionTestAccessor::HandleSelection(*Browser, 2, false, TEXT("not found")));
		TestFalse(TEXT("desired selection is cleared"), FWebBrowserSelectionTestAccessor::HasDesiredConversation(*Browser));
		TestFalse(TEXT("selection is no longer pending"), FWebBrowserSelectionTestAccessor::IsSelectionPending(*Browser));
		TestEqual(TEXT("failed conversation is reported"), FailedConversationId.Id, TEXT("MissingConversation"));
		TestEqual(TEXT("failure is reported"), FailureMessage, TEXT("not found"));
	});

	It("uses capped exponential backoff", [this]()
	{
		TestEqual(TEXT("first retry"), FWebBrowserSelectionTestAccessor::GetRetryDelay(1), 0.25f);
		TestEqual(TEXT("second retry"), FWebBrowserSelectionTestAccessor::GetRetryDelay(2), 0.5f);
		TestEqual(TEXT("fourth retry"), FWebBrowserSelectionTestAccessor::GetRetryDelay(4), 2.0f);
		TestEqual(TEXT("later retry"), FWebBrowserSelectionTestAccessor::GetRetryDelay(8), 2.0f);
	});

	It("requests, retries, completes, and navigates a conversation selection", [this]()
	{
		TSharedRef<FConversationSelectionTestBrowser> TestBrowser = MakeShared<FConversationSelectionTestBrowser>();
		const FConversationId ConversationId = MakeConversationId(TEXT("RestoredConversation"));
		TestBrowser->SelectConversation(ConversationId);
		if (!TestEqual(TEXT("initial request count"), TestBrowser->RequestedConversationIds.Num(), 1))
		{
			return;
		}
		TestBrowser->CompleteNextRequest(false, TEXT("not ready"));
		TestEqual(TEXT("navigation count after failure"), TestBrowser->NavigatedConversationIds.Num(), 0);
		FTSTicker::GetCoreTicker().Tick(1.0f);
		if (!TestEqual(TEXT("retry request count"), TestBrowser->RequestedConversationIds.Num(), 2))
		{
			return;
		}
		TestBrowser->CompleteNextRequest(true);
		if (TestEqual(TEXT("navigation count after completion"), TestBrowser->NavigatedConversationIds.Num(), 1))
		{
			TestEqual(TEXT("navigated conversation"), TestBrowser->NavigatedConversationIds[0].Id, ConversationId.Id);
		}
	});

	It("preserves case and escapes the route segment", [this]()
	{
		TestEqual(TEXT("route segment"), FWebBrowserSelectionTestAccessor::GetRouteSegment(MakeConversationId(TEXT("AbC/\" "))), TEXT("AbC%2F%22%20"));
	});

	It("resets the pending attempt when the web application is replaced", [this]()
	{
		FWebBrowserSelectionTestAccessor::SetSelectionState(*Browser, MakeConversationId(TEXT("RestoredConversation")), 2, 4);
		FWebBrowserSelectionTestAccessor::SetRetryScheduled(*Browser);
		FWebBrowserSelectionTestAccessor::ResetSelectionAttempt(*Browser);
		TestTrue(TEXT("desired selection remains available"), FWebBrowserSelectionTestAccessor::HasDesiredConversation(*Browser));
		TestFalse(TEXT("selection is no longer pending"), FWebBrowserSelectionTestAccessor::IsSelectionPending(*Browser));
		TestFalse(TEXT("retry is no longer scheduled"), FWebBrowserSelectionTestAccessor::IsRetryScheduled(*Browser));
		TestEqual(TEXT("selection generation advances"), FWebBrowserSelectionTestAccessor::GetSelectionGeneration(*Browser), uint64(3));
	});
}

#endif
