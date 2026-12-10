// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HeadlessUpdate.h"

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
#include "Logic/UpdateService.h"
#include "Misc/Paths.h"
#include "Models/ModelInterface.h"
#include "Parameters/SubmitToolParametersBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

// -update's event schema for -events-file=<path>; FHeadlessEventStream documents the stream
// mechanics. The stream opens with "session_start" and ends with "result".
//
// Schema (schema_version 1). Envelope on every event: {event, seq, utc(ISO-8601 Z)}.
//   session_start   + {schema_version, tool, mode, local_version, staged}
//   download_start  + {from_version, to_version}       when the version check found a newer one
//   result          + {schema_version, verdict, exit_code, local_version, latest_version,
//                      staged_version?, script_pid?, summary, reason?}
//
// `verdict` is one of UP_TO_DATE | UPDATE_STAGED | CANNOT_UPDATE | TIMEOUT. `staged` (session_start)
// is FPaths::IsStaged(); -update refuses on a local build.
// `local_version` is the version file next to the binary and is empty on a first run;
// `latest_version` is empty when Horde was never queried. On
// UPDATE_STAGED, `staged_version` is what was downloaded and `script_pid` is the update script
// process, which outlives this one. `reason` carries the failure text on CANNOT_UPDATE.
int32 HeadlessUpdateLoop()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(HeadlessUpdateLoop);

	const bool bCommandLineValid = FModelInterface::GetState() != ESubmitToolAppState::Errored;

	FString EventsFilePath;
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::EventsFile, EventsFilePath);
	FHeadlessEventStream EventStream(EventsFilePath);

	FSubmitToolParametersBuilder ParametersBuilder;
	const FSubmitToolParameters Parameters = ParametersBuilder.LoadConfigFromFiles();
	FUpdateService UpdateService(Parameters.HordeParameters, Parameters.AutoUpdateParameters, TWeakPtr<FSubmitToolServiceProvider>());

	const FString LocalVersion = UpdateService.GetLocalVersion();

	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("session_start"));
		Event->SetNumberField(TEXT("schema_version"), 1);
		Event->SetStringField(TEXT("tool"), TEXT("SubmitTool"));
		Event->SetStringField(TEXT("mode"), TEXT("update"));
		Event->SetStringField(TEXT("local_version"), LocalVersion);
		Event->SetBoolField(TEXT("staged"), FPaths::IsStaged());
		EventStream.Emit(Event);
	}

	EValidateExitCode ExitCode = EValidateExitCode::Passed;
	const TCHAR* Verdict = TEXT("UP_TO_DATE");
	FString LatestVersion;
	FString Reason;
	uint32 ScriptPid = 0;
	bool bStaged = false;

	if (!bCommandLineValid)
	{
		UE_LOGF(LogSubmitTool, Error, "Headless -update: aborting, the command line is not valid.");
		ExitCode = EValidateExitCode::SessionError;
		Verdict = TEXT("CANNOT_UPDATE");
		Reason = TEXT("The command line is not valid.");
	}
	else if (EventStream.HasOpenFailed())
	{
		// The caller asked for machine-readable output; a verdict it cannot read would look like success.
		UE_LOGF(LogSubmitTool, Error, "Headless -update: no events file, aborting before contacting Horde.");
		ExitCode = EValidateExitCode::SessionError;
		Verdict = TEXT("CANNOT_UPDATE");
		Reason = TEXT("Could not open the events file.");
	}
	else if (!FPaths::IsStaged())
	{
		UE_LOGF(LogSubmitTool, Error, "Headless -update: this is not a staged install, the update script would overwrite a local build.");
		ExitCode = EValidateExitCode::SessionError;
		Verdict = TEXT("CANNOT_UPDATE");
		Reason = TEXT("Not a staged install.");
	}
	else if (!Parameters.AutoUpdateParameters.bIsAutoUpdateOn)
	{
		UE_LOGF(LogSubmitTool, Error, "Headless -update: auto-update is disabled by configuration.");
		ExitCode = EValidateExitCode::SessionError;
		Verdict = TEXT("CANNOT_UPDATE");
		Reason = TEXT("Auto-update is disabled by configuration.");
	}
	else
	{
		LatestVersion = UpdateService.GetLatestVersion();
		if (LatestVersion.IsEmpty())
		{
			// Either no deploy id next to the binary or Horde did not answer.
			UE_LOGF(LogSubmitTool, Error, "Headless -update: could not determine the latest version from Horde.");
			ExitCode = EValidateExitCode::SessionError;
			Verdict = TEXT("CANNOT_UPDATE");
			Reason = TEXT("Could not determine the latest version from Horde.");
		}
		else if (LatestVersion == LocalVersion)
		{
			UE_LOGF(LogSubmitTool, Display, "Headless -update: already on the latest version %ls.", *LatestVersion);
		}
		else
		{
			{
				TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("download_start"));
				Event->SetStringField(TEXT("from_version"), LocalVersion);
				Event->SetStringField(TEXT("to_version"), LatestVersion);
				EventStream.Emit(Event);
			}

			bool bDownloadFinished = false;
			bool bDownloadSucceeded = false;
			const FDelegateHandle FinishedHandle = UpdateService.OnUpdateFinished.AddLambda(
				[&bDownloadFinished, &bDownloadSucceeded](bool bInSuccess)
				{
					bDownloadFinished = true;
					bDownloadSucceeded = bInSuccess;
				});

			// StageOnly: the script is launched below rather than from the download callback.
			UpdateService.InstallLatestVersion(EUpdateMode::StageOnly);

			constexpr double DownloadTimeoutSeconds = 900.0;
			constexpr float FrameTime = 1.0f / 30;
			double DeltaTime = 0.0;
			double LastTime = FPlatformTime::Seconds();
			const double StartTime = LastTime;
			while (!bDownloadFinished && FPlatformTime::Seconds() - StartTime < DownloadTimeoutSeconds)
			{
				FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
				FTSTicker::GetCoreTicker().Tick(DeltaTime);
				FPlatformProcess::Sleep(FMath::Max<float>(0.f, FrameTime - static_cast<float>(FPlatformTime::Seconds() - LastTime)));
				DeltaTime = FPlatformTime::Seconds() - LastTime;
				LastTime = FPlatformTime::Seconds();
			}

			// Before the captured locals go out of scope: on the timeout path the request is still live,
			// and the HTTP flush below can still deliver its completion.
			UpdateService.OnUpdateFinished.Remove(FinishedHandle);

			if (!bDownloadFinished)
			{
				UE_LOGF(LogSubmitTool, Error, "Headless -update: download timed out after %.0fs.", DownloadTimeoutSeconds);
				UpdateService.Cancel();
				ExitCode = EValidateExitCode::Timeout;
				Verdict = TEXT("TIMEOUT");
			}
			else if (!bDownloadSucceeded)
			{
				ExitCode = EValidateExitCode::SessionError;
				Verdict = TEXT("CANNOT_UPDATE");
				Reason = UpdateService.GetDownloadMessage();
				if (Reason.IsEmpty())
				{
					Reason = TEXT("The update could not be downloaded; see the log.");
				}
			}
			else if (UpdateService.GetDownloadedVersion().IsEmpty())
			{
				// InstallLatestVersion also reports success when its own fetch found the local version was
				// already current, in which case nothing was downloaded and there is nothing to swap.
				LatestVersion = UpdateService.GetLatestVersion();
				UE_LOGF(LogSubmitTool, Display, "Headless -update: already on the latest version %ls.", *LatestVersion);
			}
			else
			{
				bStaged = true;
			}
		}
	}

	// Drain in-flight HTTP before launching the script.
	FHttpModule::Get().GetHttpManager().Flush(EHttpFlushReason::FullFlush);

	if (bStaged)
	{
		ScriptPid = UpdateService.LaunchStagedUpdate();
		if (ScriptPid == 0)
		{
			ExitCode = EValidateExitCode::SessionError;
			Verdict = TEXT("CANNOT_UPDATE");
			Reason = TEXT("The update script could not be started.");
		}
		else
		{
			ExitCode = EValidateExitCode::UpdateStaged;
			Verdict = TEXT("UPDATE_STAGED");
		}
	}

	FString Summary = FString::Printf(TEXT("%ls (exit %d): local version %ls"),
		Verdict, static_cast<int32>(ExitCode), LocalVersion.IsEmpty() ? TEXT("unknown") : *LocalVersion);
	if (bStaged && ScriptPid != 0)
	{
		Summary += FString::Printf(TEXT("; staged %ls, update script pid %u"), *UpdateService.GetDownloadedVersion(), ScriptPid);
	}
	else if (!Reason.IsEmpty())
	{
		Summary += FString::Printf(TEXT("; %ls"), *Reason);
	}
	UE_LOGF(LogSubmitTool, Display, "UPDATE_RESULT: %ls", *Summary);

	{
		TSharedRef<FJsonObject> Event = FHeadlessEventStream::MakeEvent(TEXT("result"));
		Event->SetNumberField(TEXT("schema_version"), 1);
		Event->SetStringField(TEXT("verdict"), Verdict);
		Event->SetNumberField(TEXT("exit_code"), static_cast<int32>(ExitCode));
		Event->SetStringField(TEXT("local_version"), LocalVersion);
		Event->SetStringField(TEXT("latest_version"), LatestVersion);
		if (bStaged && ScriptPid != 0)
		{
			Event->SetStringField(TEXT("staged_version"), UpdateService.GetDownloadedVersion());
			Event->SetNumberField(TEXT("script_pid"), ScriptPid);
		}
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
