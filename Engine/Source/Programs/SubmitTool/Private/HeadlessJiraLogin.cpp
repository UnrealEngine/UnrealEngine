// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HeadlessJiraLogin.h"

#include "Async/TaskGraphInterfaces.h"
#include "CommandLine/CmdLineParameters.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HeadlessEventStream.h"
#include "HeadlessValidate.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/CredentialsService.h"
#include "Logic/JiraService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Models/ModelInterface.h"
#include "Parameters/SubmitToolParametersBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Function.h"

// -jira-login's event schema for -events-file=<path>; FHeadlessEventStream documents the stream
// mechanics. The stream opens with "session_start" and ends with "result".
//
// Schema (schema_version 1). Envelope on every event: {event, seq, utc(ISO-8601 Z)}.
//   session_start   + {schema_version, tool, mode, pid}
//   login_url       + {url}                  once the login has started; it only completes in a browser on this machine
//   result          + {schema_version, verdict, exit_code, summary, reason?}
//
// `verdict` is one of LOGGED_IN | TIMEOUT | CANNOT_LOGIN | PORT_IN_USE | LOGIN_FAILED. If the process exits
// without a "result", the exit code is authoritative.

namespace
{
	constexpr double DefaultLoginTimeoutSeconds = 300.0;

	struct FLoginState
	{
		bool bDone = false;
		bool bSuccess = false;
		FString FailureReason;
	};

	double GetLoginTimeoutSeconds()
	{
		// ValidateParameters already rejected a non-numeric or non-positive value.
		FString Value;
		return FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::Timeout, Value) ? FCString::Atod(*Value) : DefaultLoginTimeoutSeconds;
	}

	void PumpUntil(TFunctionRef<bool()> InShouldStop, double InSeconds)
	{
		constexpr float FrameTime = 1.0f / 30;
		double DeltaTime = 0.0;
		double LastTime = FPlatformTime::Seconds();
		const double StartTime = LastTime;
		while (!InShouldStop() && FPlatformTime::Seconds() - StartTime < InSeconds)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(DeltaTime);
			FPlatformProcess::Sleep(FMath::Max<float>(0.f, FrameTime - static_cast<float>(FPlatformTime::Seconds() - LastTime)));
			DeltaTime = FPlatformTime::Seconds() - LastTime;
			LastTime = FPlatformTime::Seconds();
		}
	}
}

int32 HeadlessJiraLoginLoop()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(HeadlessJiraLoginLoop);

	const bool bCommandLineValid = FModelInterface::GetState() != ESubmitToolAppState::Errored;

	FString EventsFilePath;
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::EventsFile, EventsFilePath);
	FHeadlessEventStream EventStream(EventsFilePath);
	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("session_start"));
		Event->SetNumberField(TEXT("schema_version"), 1);
		Event->SetStringField(TEXT("tool"), TEXT("SubmitTool"));
		Event->SetStringField(TEXT("mode"), TEXT("jira_login"));
		Event->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
		EventStream.Emit(Event);
	}

	EValidateExitCode ExitCode = EValidateExitCode::Passed;
	const TCHAR* Verdict = TEXT("LOGGED_IN");
	FString Reason;

	FSubmitToolParametersBuilder ParametersBuilder;
	FSubmitToolParameters Parameters = ParametersBuilder.LoadConfigFromFiles();
	// No Okta token tool (it starts its own browser login) and no Jira server address (no issue fetches or token
	// refreshes that could overwrite the new token). The OAuth login uses neither.
	Parameters.OAuthParameters.OAuthTokenTool.Empty();
	Parameters.JiraParameters.ServerAddress.Empty();

	TSharedRef<FSubmitToolServiceProvider> ServiceProvider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FCredentialsService> Credentials = MakeShared<FCredentialsService>(Parameters);
	ServiceProvider->RegisterService<ICredentialsService>(Credentials);
	TSharedRef<FJiraService> JiraService = MakeShared<FJiraService>(Parameters.JiraParameters, 512, ServiceProvider);
	ServiceProvider->RegisterService<FJiraService>(JiraService);

	if (!bCommandLineValid)
	{
		UE_LOGF(LogSubmitTool, Error, "Headless -jira-login: aborting, the command line is not valid.");
		ExitCode = EValidateExitCode::SessionError;
		Verdict = TEXT("CANNOT_LOGIN");
		Reason = TEXT("The command line is not valid.");
	}
	else if (EventStream.HasOpenFailed())
	{
		UE_LOGF(LogSubmitTool, Error, "Headless -jira-login: no events file, aborting before the login.");
		ExitCode = EValidateExitCode::SessionError;
		Verdict = TEXT("CANNOT_LOGIN");
		Reason = TEXT("Could not open the events file.");
	}
	else if (!JiraService->CanRequestLogin())
	{
		UE_LOGF(LogSubmitTool, Error, "Headless -jira-login: Jira OAuth is not configured or Jira is disabled.");
		ExitCode = EValidateExitCode::SessionError;
		Verdict = TEXT("CANNOT_LOGIN");
		Reason = TEXT("Jira OAuth is not configured or Jira is disabled; with basic auth, log in from the SubmitTool Jira tag.");
	}
	else
	{
		TSharedRef<FLoginState> LoginState = MakeShared<FLoginState>();
		JiraService->RequestLogin([LoginState](bool bInSuccess, const FString& InFailureReason)
		{
			LoginState->bDone = true;
			LoginState->bSuccess = bInSuccess;
			LoginState->FailureReason = InFailureReason;
		});

		if (LoginState->bDone && !LoginState->bSuccess)
		{
			// Past CanRequestLogin, only a listener that cannot start completes synchronously.
			ExitCode = EValidateExitCode::SessionError;
			Verdict = TEXT("PORT_IN_USE");
			Reason = FString::Printf(TEXT("%ls. If a login in an open SubmitTool completed, the saved credentials are already fresh; otherwise finish it there or close it."), *LoginState->FailureReason);
		}
		else
		{
			const FString LoginUrl = JiraService->BuildAuthorizeUrl();
			UE_LOGF(LogSubmitTool, Display, "JIRA_LOGIN_URL: %ls", *LoginUrl);
			{
				TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("login_url"));
				Event->SetStringField(TEXT("url"), LoginUrl);
				EventStream.Emit(Event);
			}

			const double LoginTimeoutSeconds = GetLoginTimeoutSeconds();
			PumpUntil([&LoginState]() { return LoginState->bDone; }, LoginTimeoutSeconds);
			const bool bTimedOut = !LoginState->bDone;
			if (bTimedOut)
			{
				// A token exchange already in flight can still complete the login.
				FHttpModule::Get().GetHttpManager().Flush(EHttpFlushReason::Default);
			}
			if (LoginState->bDone)
			{
				// A failure answered inside the redirect handler is still being written to the browser.
				PumpUntil([]() { return false; }, 0.5);
			}

			// Past the deadline only a completed login changes the verdict; the flush cancels an unfinished exchange.
			if (!LoginState->bDone || (bTimedOut && !LoginState->bSuccess))
			{
				ExitCode = EValidateExitCode::Timeout;
				Verdict = TEXT("TIMEOUT");
				Reason = FString::Printf(TEXT("No login completed within %ls seconds."), *FString::SanitizeFloat(LoginTimeoutSeconds, 0));
			}
			else if (!LoginState->bSuccess)
			{
				ExitCode = EValidateExitCode::SessionError;
				Verdict = TEXT("LOGIN_FAILED");
				Reason = LoginState->FailureReason;
			}
			else
			{
				// SaveCredentials only warns when it cannot write, so prove the new token is on disk.
				FCredentialsService Reloaded(Parameters);
				const TUniquePtr<FJiraToken>& SavedToken = Reloaded.GetJiraToken();
				const TUniquePtr<FJiraToken>& CurrentToken = Credentials->GetJiraToken();
				if (!SavedToken || !CurrentToken
					|| !SavedToken->Access_Token.Equals(CurrentToken->Access_Token)
					|| !SavedToken->Refresh_Token.Equals(CurrentToken->Refresh_Token))
				{
					UE_LOGF(LogSubmitTool, Error, "Headless -jira-login: the new Jira login could not be saved to disk.");
					ExitCode = EValidateExitCode::SessionError;
					Verdict = TEXT("LOGIN_FAILED");
					Reason = TEXT("The new Jira login could not be saved to disk.");
				}
			}
		}
	}

	FString Summary = FString::Printf(TEXT("%ls (exit %d)"), Verdict, static_cast<int32>(ExitCode));
	if (!Reason.IsEmpty())
	{
		Summary += FString::Printf(TEXT(": %ls"), *Reason);
	}
	UE_LOGF(LogSubmitTool, Display, "JIRA_LOGIN_RESULT: %ls", *Summary);

	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("result"));
		Event->SetNumberField(TEXT("schema_version"), 1);
		Event->SetStringField(TEXT("verdict"), Verdict);
		Event->SetNumberField(TEXT("exit_code"), static_cast<int32>(ExitCode));
		if (!Reason.IsEmpty())
		{
			Event->SetStringField(TEXT("reason"), Reason);
		}
		Event->SetStringField(TEXT("summary"), Summary);
		EventStream.Emit(Event);
	}

	// The forced exit delivers the code on the platforms whose RequestExitWithStatus honours it; the
	// return below covers the others.
	GLog->Flush();
	FPlatformMisc::RequestExitWithStatus(/*Force*/ true, static_cast<uint8>(ExitCode));
	return static_cast<int32>(ExitCode);
}
