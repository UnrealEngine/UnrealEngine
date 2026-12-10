// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "PlayCheckSessionTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Editor.h"
#include "Features/IModularFeatures.h"
#include "IPIEAuthorizer.h"

#define LOCTEXT_NAMESPACE "PlayCheckSessionStartTest"

DEFINE_LOG_CATEGORY_STATIC(LogPlayCheckSessionStartTest, Log, All);

namespace UE::PlayCheck::SessionStartTestPrivate
{
	// Refuses play as Verse does with unresolved script errors: allowed by the silent check, refused when play is requested,
	// after logging the error that is the reason.
	class FRefusingPIEAuthorizer : public IPIEAuthorizer
	{
	protected:
		virtual TValueOrError<bool, FText> IsPIEAuthorizedInternal(const bool /*bIsSimulateInEditor*/) const override
		{
			return MakeValue(true);
		}

		virtual TValueOrError<bool, FText> RequestPIEPermissionInternal(const bool /*bIsSimulateInEditor*/) const override
		{
			UE_LOGF(LogPlayCheckSessionStartTest, Error, "PlayCheck test script error at line 7.");
			return MakeError(LOCTEXT("Refusal", "PlayCheck test refusal."));
		}
	};
}

BEGIN_DEFINE_SPEC(FPlayCheckSessionStartSpec, "PlayCheck.Session.Start",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::PlayCheck::SessionStartTestPrivate::FRefusingPIEAuthorizer Authorizer;

	// Not counted against the test, and not expected messages either: those reach the log as Verbose, below what StartSession
	// quotes. Its error is checked for both lines instead.
	virtual TArray<FString> GetSuppressedLogCategories() override
	{
		return { TEXT("LogPlayLevel"), TEXT("LogPlayCheckSessionStartTest") };
	}
END_DEFINE_SPEC(FPlayCheckSessionStartSpec)

void FPlayCheckSessionStartSpec::Define()
{
	Describe(TEXT("a plugin refusing play"), [this]()
	{
		BeforeEach([this]()
		{
			IModularFeatures::Get().RegisterModularFeature(IPIEAuthorizer::GetModularFeatureName(), &Authorizer);
		});

		// Also when the test times out, so no later test's play is refused.
		AfterEach([this]()
		{
			IModularFeatures::Get().UnregisterModularFeature(IPIEAuthorizer::GetModularFeatureName(), &Authorizer);
		});

		LatentIt(TEXT("fails StartSession with the plugin's reason and the errors logged with it"), FTimespan::FromSeconds(30.0), [this](const FDoneDelegate& Done)
		{
			// StartSession is refused while another session runs or is queued, which says nothing about a refusing plugin.
			if (GEditor->IsPlaySessionInProgress())
			{
				AddWarning(TEXT("Skipped: a play session is already running or queued."));
				Done.Execute();
				return;
			}
			AddExpectedMessagePlain(TEXT("StartSession: failed"), ELogVerbosity::Warning);
			FPlayCheckSessionOptions Options;
			Options.NumClients = 1;
			Options.NetMode = EPlayCheckSessionNetMode::Standalone;
			Options.TimeoutSeconds = 20.0f;
			UE::PlayCheck::StartSession(Options, [this, Done](const FPlayCheckSessionResult& /*Result*/, const FString& Error)
			{
				TestTrue(FString::Printf(TEXT("the session ended before it started (%s)"), *Error), Error.StartsWith(TEXT("the play session ended before it started")));
				TestTrue(FString::Printf(TEXT("the error names the plugin's reason (%s)"), *Error), Error.Contains(TEXT("Play-In-Editor canceled by plugin: PlayCheck test refusal.")));
				TestTrue(FString::Printf(TEXT("the error quotes the error logged with it (%s)"), *Error), Error.Contains(TEXT("PlayCheck test script error at line 7.")));
				// A session this test started, or its request left queued by a timeout, would outlive the test.
				if (GEditor->IsPlaySessionInProgress())
				{
					UE::PlayCheck::StopSession([Done](const FString& /*StopError*/) { Done.Execute(); });
					return;
				}
				Done.Execute();
			});
		});
	});
}

#undef LOCTEXT_NAMESPACE

#endif
