// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UpdateService.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "JsonObjectConverter.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "CommandLine/CmdLineParameters.h"
#include "Configuration/Configuration.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/ProcessWrapper.h"
#include "Models/HordeDeploymentData.h"
#include "Framework/Application/SlateApplication.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Logic/Services/Interfaces/IChangelistService.h"

#if PLATFORM_WINDOWS
static const TCHAR* const UpdateScriptFileName = TEXT("UpdateSubmitTool.ps1");
static const TCHAR* const UpdateScriptCommand = TEXT("powershell");
#elif PLATFORM_MAC
static const TCHAR* const UpdateScriptFileName = TEXT("UpdateSubmitTool.sh");
static const TCHAR* const UpdateScriptCommand = TEXT("/bin/sh");
#else
static const TCHAR* const UpdateScriptFileName = TEXT("UpdateSubmitTool.sh");
static const TCHAR* const UpdateScriptCommand = TEXT("sh");
#endif

FUpdateService::FUpdateService(const FHordeParameters& InHordeParameters, const FAutoUpdateParameters& InAutoUpdateParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider) :
	HordeParameters(InHordeParameters),
	AutoUpdateParameters(InAutoUpdateParameters),
	ServiceProvider(InServiceProvider),
	DownloadFile(nullptr),
	Downloaded(0),
	DeployIdFilePath(FConfiguration::Substitute(TEXT("$(SubmitToolConfigDir)DeployId.ini"))),
	LocalDownloadZip(FConfiguration::Substitute(TEXT("$(localappdata)/SubmitTool/Downloads/latestsubmittool.zip"))),
	LocalVersionFile(FConfiguration::Substitute(TEXT("$(SubmitToolSavedDir)Version.txt"))),
	UpdateFailedFile(FConfiguration::Substitute(TEXT("$(SubmitToolSavedDir)UpdateFailed.txt"))),
	LocalAutoUpdateScript(FConfiguration::Substitute(FString::Printf(TEXT("$(localappdata)/SubmitTool/Scripts/%s"), UpdateScriptFileName)))
{
}

FUpdateService::~FUpdateService()
{
}

bool FUpdateService::CheckForNewVersion()
{
	if (!FPaths::IsStaged())
	{
		return false;
	}

	if (!this->AutoUpdateParameters.bIsAutoUpdateOn)
	{
		return false;
	}

	LoadPreviousUpdateError();

	GetLocalVersion();
	GetLatestVersion();

	UE_LOGF(LogSubmitToolDebug, Log, "Submit Tool Versions:\nLocal Version: %ls\nRemote Version: %ls", *LocalVersion, *RemoteVersion);

	if (RemoteVersion.IsEmpty())
	{
		// Horde was not reachable, so the caller shows the main UI and the pane that reports
		// PreviousUpdateError is never built. The file stays for a launch that can report it.
		return false;
	}

	IFileManager::Get().Delete(*UpdateFailedFile, false, true, true);

	return LocalVersion != RemoteVersion;
}

uint32 FUpdateService::LaunchStagedUpdate()
{
	if (LatestVersionDownloaded.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Warning, "Cannot launch the update script: no version was downloaded.");
		return 0;
	}

	return StartAutoUpdateScript(/*bInAllowRelaunch*/ false);
}

uint32 FUpdateService::StartAutoUpdateScript(bool bInAllowRelaunch)
{
	// security to avoid deleting the current folder while debugging
	// the update script assumes that the submit tool is staged and installed in isolation
	if (!FPaths::IsStaged())
	{
		return 0;
	}

#if PLATFORM_MAC
	// install path is five levels above the engine path for Mac: ExtractTargetFolder/Mac/SubmitTool.app/Contents/UE/Engine
	const FString InstallFolder = FPaths::ConvertRelativePathToFull(FString::Printf(TEXT("%s../../../../.."), *FPaths::EngineDir()));
#else
	// install path is two levels above the engine path for Linux & Windows: ExtractTargetFolder/Windows/Engine
	const FString InstallFolder = FPaths::ConvertRelativePathToFull(FString::Printf(TEXT("%s../.."), *FPaths::EngineDir()));
#endif
	// copy the auto update script
	const FString& UpdateScriptDirectory = FPaths::GetPath(LocalAutoUpdateScript);
	IFileManager::Get().MakeDirectory(*UpdateScriptDirectory, true);
	IFileManager::Get().Copy(*LocalAutoUpdateScript, UpdateScriptFileName, true, true);

	FString RootDir;
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::RootDir, RootDir);

	// A trailing separator makes the quoted argument below end in \", which the receiving process
	// reads as an escaped quote and then treats the following arguments as part of the value.
	// NormalizeDirectoryName drops it, and turns the separators into forward slashes.
	RootDir.TrimStartAndEndInline();
	FPaths::NormalizeDirectoryName(RootDir);

	// GetSubmitToolArgs reads the changelist service, which -update never creates, so only ask for the
	// relaunch arguments when the script is going to use them.
	const FString RelaunchArgs = bInAllowRelaunch ? TEXT("1 ") + GetSubmitToolArgs() : FString(TEXT("0"));

	// Positional, and read in this order by Script/<Platform>/UpdateSubmitTool.*. Mac wraps the call in
	// -c, so its paths are single quoted.
#if PLATFORM_WINDOWS
	const FString Args = FString::Printf(TEXT("-ExecutionPolicy Bypass -file \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" %s"),
#elif PLATFORM_MAC
	// The inherited command line carries quoted paths, and CreateProc ends a quoted argument at the
	// first token closing a quote, so embedding it in the -c string truncates everything after it.
	// Pass it as positional parameters instead.
	const FString Args = FString::Printf(TEXT("-c \"'%s' \"$@\"\" sh \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" %s"),
#else
	const FString Args = FString::Printf(TEXT("\"%s\" \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" \"%s\" %s"),
#endif
		*FPaths::ConvertRelativePathToFull(LocalAutoUpdateScript),
		*LocalDownloadZip,
		*InstallFolder,
		FPlatformProcess::ExecutableName(true),
		*LatestVersionDownloaded,
		*LocalVersionFile,
		FPlatformProcess::ExecutablePath(),
		*RootDir,
		*RelaunchArgs);

	UE_LOGF(LogSubmitTool, Warning, "Starting Auto-Update Script %ls %ls", UpdateScriptCommand, *Args);

	const bool bLaunchDetached = false;
	const bool bLaunchesHidden = false;
	const bool bLaunchesReallyHidden = false;

	// No pipes: CloseAllWindowsImmediately below starts the shutdown that ends this process, and the
	// script does all of its work after that. A piped stdout went to a reader that had stopped, so
	// nothing reached the log and the console window the user is looking at stayed empty. Unpiped, the
	// script prints to its own console; its transcript in Saved/Logs covers the after-the-fact case.
	const bool bUsePipes = false;

	// Still bound with no pipes: this delegate also carries the wrapper's own messages, including the
	// one naming a failed CreateProc.
	FProcessWrapper ScriptProcess =
		FProcessWrapper(TEXT("AutoUpdateScript"),
			UpdateScriptCommand,
			Args,
			nullptr,
			FOnOutputLine::CreateLambda([](FString InOutput, const EProcessOutputType& OutputType){ UE_LOGF(LogSubmitToolDebug, Log, "AutoUpdateOutput: %ls", *InOutput); }),
			FString(),
			bLaunchesHidden,
			bLaunchesReallyHidden,
			bLaunchDetached,
			false,
			bUsePipes);

	if (!ScriptProcess.Start())
	{
		return 0;
	}

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().CloseAllWindowsImmediately();
	}

	return ScriptProcess.GetProcessId();
}

const FString& FUpdateService::GetDeployId()
{
	if(DeployId.IsEmpty())
	{
		UE_LOGF(LogSubmitToolDebug, Log, "Trying to load deploy id from file %ls", *DeployIdFilePath);
		if(FPaths::FileExists(DeployIdFilePath))
		{
			FFileHelper::LoadFileToString(DeployId, *DeployIdFilePath);
			DeployId.TrimStartAndEndInline();
		}
	}

	return DeployId;
}

void FUpdateService::Cancel()
{
	if (this->DownloadRequest.IsValid() && DownloadRequest->GetStatus() == EHttpRequestStatus::Processing)
	{
		this->DownloadRequest->CancelRequest();
	}

	this->Downloaded = 0;
}


void FUpdateService::InstallLatestVersion(EUpdateMode InMode)
{
	if(GetDeployId().IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Warning, "Cannot update: no deploy id at %ls.", *DeployIdFilePath);
		OnUpdateFinished.Broadcast(false);
		return;
	}

	TSharedPtr<IHttpRequest> Request = FHttpModule::Get().CreateRequest();

	const FString& Url = FString::Format(TEXT("{0}api/v1/tools/{1}"), { HordeParameters.HordeServerAddress,  DeployId });

	Request->SetURL(Url);
	Request->SetVerb(TEXT("GET"));

	Request->OnProcessRequestComplete().BindLambda([this, InMode](FHttpRequestPtr Request, FHttpResponsePtr HttpResponse, bool bConnectedSuccessfully)
		{
			if (!bConnectedSuccessfully)
			{
				if (HttpResponse.IsValid())
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error %d", HttpResponse->GetResponseCode());
					UE_LOGF(LogSubmitToolDebug, Warning, "Unable to connect to horde. Connection error\nResponse: %ls", *HttpResponse->GetContentAsString());
				}
				else
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error, no response.");
				}
				OnUpdateFinished.Broadcast(false);
				return;
			}

			if (HttpResponse.IsValid())
			{
				if (EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
				{
					FDeploymentList DeploymentList;

					FString Content = HttpResponse->GetContentAsString();
					FJsonObjectConverter::JsonObjectStringToUStruct<FDeploymentList>(*Content, &DeploymentList);

					const int32 Num = DeploymentList.Deployments.Num();
					if (Num == 0)
					{
						UE_LOGF(LogSubmitTool, Warning, "Unable to retrieve latest deployment from Horde.");
						OnUpdateFinished.Broadcast(false);
						return;
					}

					int32 Latest = 0;
					for (int Idx = 1; Idx < Num; Idx++)
					{
						FDateTime LatestTime;
						FDateTime::ParseIso8601(*DeploymentList.Deployments[Latest].StartedAt, LatestTime);

						FDateTime CurrentTime;
						FDateTime::ParseIso8601(*DeploymentList.Deployments[Idx].StartedAt, CurrentTime);

						if (CurrentTime > LatestTime)
						{
							Latest = Idx;
						}
					}

					const FString& LatestVersion = DeploymentList.Deployments[Latest].Id;
					if (!LatestVersion.IsEmpty())
					{
						RemoteVersion = LatestVersion;
					}

					UE_LOGF(LogSubmitTool, Display, "Local SubmitTool version: %ls.", *GetLocalVersion());
					UE_LOGF(LogSubmitTool, Display, "Latest SubmitTool version available on Horde: %ls.", *LatestVersion);

					if (LatestVersion != GetLocalVersion())
					{
						UE_LOGF(LogSubmitTool, Display, "Submit Tool needs to be updated.");
						this->DownloadLatestVersion(DeployId, LatestVersion, InMode);
					}
					else
					{
						// Reachable when the version moved between the caller's check and this fetch.
						UE_LOGF(LogSubmitTool, Display, "Submit Tool is already on version %ls, nothing to download.", *LatestVersion);
						OnUpdateFinished.Broadcast(true);
					}
				}
				else
				{
					UE_LOGF(LogSubmitTool, Warning, "Unable to fetch latest Submmit Tool deployment. Failed with code %d", HttpResponse->GetResponseCode());
					UE_LOGF(LogSubmitToolDebug, Warning, "Unable to fetch latest Submmit Tool deployment. Failed with code %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
					OnUpdateFinished.Broadcast(false);
				}
			}
			else
			{
				UE_LOGF(LogSubmitTool, Warning, "Unable to fetch latest Submmit Tool deployment, no response.");
				OnUpdateFinished.Broadcast(false);
			}
		});

	Request->ProcessRequest();
}

const FString& FUpdateService::GetLatestVersion(bool bForce)
{
	if(GetDeployId().IsEmpty())
	{
		return RemoteVersion;
	}

	if(!RemoteVersion.IsEmpty() && !bForce)
	{
		return RemoteVersion;
	}

	TSharedPtr<IHttpRequest> Request = FHttpModule::Get().CreateRequest();

	const FString& Url = FString::Format(TEXT("{0}api/v1/tools/{1}"), { HordeParameters.HordeServerAddress,  DeployId });

	UE_LOGF(LogSubmitToolDebug, Log, "Fetching last version from horde using URL: %ls", *Url);

	Request->SetURL(Url);
	Request->SetVerb(TEXT("GET"));
	Request->ProcessRequestUntilComplete();

	FHttpResponsePtr HttpResponse = Request->GetResponse();

	if (Request->GetStatus() == EHttpRequestStatus::Succeeded)
	{
		FDeploymentList DeploymentList;

		FString Content = HttpResponse->GetContentAsString();
		FJsonObjectConverter::JsonObjectStringToUStruct<FDeploymentList>(*Content, &DeploymentList);

		const int32 Num = DeploymentList.Deployments.Num();
		if (Num == 0)
		{
			UE_LOGF(LogSubmitTool, Warning, "Unable to retrieve latest deployment from Horde.");
			return RemoteVersion;
		}

		int32 Latest = 0;
		for (int Idx = 1; Idx < Num; Idx++)
		{
			FDateTime LatestTime;
			FDateTime::ParseIso8601(*DeploymentList.Deployments[Latest].StartedAt, LatestTime);

			FDateTime CurrentTime;
			FDateTime::ParseIso8601(*DeploymentList.Deployments[Idx].StartedAt, CurrentTime);

			if (CurrentTime > LatestTime)
			{
				Latest = Idx;
			}
		}

		RemoteVersion = DeploymentList.Deployments[Latest].Id;
	}
	else if (Request->GetStatus() == EHttpRequestStatus::Failed)
	{
		if (HttpResponse.IsValid())
		{
			UE_LOGF(LogSubmitTool, Warning, "Unable to fetch latest Submmit Tool deployment. Failed with code %d", HttpResponse->GetResponseCode());
			UE_LOGF(LogSubmitToolDebug, Warning, "Unable to fetch latest Submmit Tool deployment. Failed with code %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
		}
		else
		{
			UE_LOGF(LogSubmitTool, Warning, "Unable to fetch latest Submmit Tool deployment.");
		}
	}

	return RemoteVersion;
}

void FUpdateService::LoadPreviousUpdateError()
{
	if (!FPaths::FileExists(UpdateFailedFile))
	{
		return;
	}

	FFileHelper::LoadFileToString(PreviousUpdateError, *UpdateFailedFile);
	PreviousUpdateError.TrimStartAndEndInline();

	if (!PreviousUpdateError.IsEmpty())
	{
		UE_LOGF(LogSubmitTool, Warning, "The last update did not install: %ls", *PreviousUpdateError);
	}
}

const FString& FUpdateService::GetLocalVersion()
{
	if (LocalVersion.IsEmpty() && FPaths::FileExists(LocalVersionFile))
	{
		FFileHelper::LoadFileToString(LocalVersion, *LocalVersionFile);
			
		LocalVersion = LocalVersion
			.TrimStartAndEnd()
			.Replace(*FString("\r"), *FString(""))
			.Replace(*FString("\n"), *FString(""))
			;
	}

	return LocalVersion;
}


const FString FUpdateService::GetDownloadMessage()
{
	if(Downloaded != 0 && DownloadErrorMessage.IsEmpty())
	{
		return FString::Printf(TEXT("Downloading: %s"), *GetReadableDownloadSize());
	}
	else
	{
		return DownloadErrorMessage;
	}
}

void FUpdateService::SaveLocalVersionToFile() const
{
	if(!LocalVersion.IsEmpty())
	{
		UE_LOGF(LogSubmitToolDebug, Log, "Saving current version to file %ls", *LocalVersionFile);
		FFileHelper::SaveStringToFile(LocalVersion, *LocalVersionFile);
	}
}


bool FUpdateService::DownloadLatestVersion(const FString& InDeployId, const FString& InLatestVersion, EUpdateMode InMode)
{
	UE_LOGF(LogSubmitTool, Display, "Downloading latest Submit Tool version: %ls.", *InLatestVersion);

	FString Url = FString::Format(TEXT("{0}api/v1/tools/{1}?action=download"), { HordeParameters.HordeServerAddress,  InDeployId });

	this->DownloadRequest = FHttpModule::Get().CreateRequest();
	this->DownloadRequest->SetURL(Url);
	this->DownloadRequest->SetVerb(TEXT("GET"));

	IFileManager::Get().Delete(*LocalDownloadZip, false, true, true);

	this->DownloadFile = IFileManager::Get().CreateFileWriter(*LocalDownloadZip, EFileWrite::FILEWRITE_AllowRead);

	FHttpRequestStreamDelegateV2 StreamDelegate;
	StreamDelegate.BindLambda([this](void* InDataPtr, int64& InOutLength) {this->OnProcessDownloadRequestStream(InDataPtr, InOutLength); });
	this->DownloadRequest->SetResponseBodyReceiveStreamDelegateV2(StreamDelegate);

	this->DownloadRequest->OnProcessRequestComplete().BindLambda([this, InLatestVersion, InMode](FHttpRequestPtr Request, FHttpResponsePtr HttpResponse, bool bConnectedSuccessfully)
		{
			if (!bConnectedSuccessfully)
			{
				if (HttpResponse.IsValid())
				{
					DownloadErrorMessage = FString::Printf(TEXT("Unable to download latest Submit Tool deployment. Failed with code %d, See Logs for more info."), HttpResponse->GetResponseCode());
					UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
				}
				else
				{
					DownloadErrorMessage = FString::Printf(TEXT("Unable to download latest Submit Tool deployment. Unknown Error."));
					UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error, no response.");
				}
				OnUpdateFinished.Broadcast(false);
				return;
			}

			if (HttpResponse.IsValid())
			{
				if(DownloadFile)
				{
					this->DownloadFile->Flush();
					this->DownloadFile->Close();
					delete DownloadFile; DownloadFile = nullptr;
				}

				if (EHttpResponseCodes::IsOk(HttpResponse->GetResponseCode()))
				{
					LatestVersionDownloaded = InLatestVersion;
					bool bLaunched = true;
					if (InMode == EUpdateMode::RelaunchAfterUpdate)
					{
						bLaunched = StartAutoUpdateScript(/*bInAllowRelaunch*/ true) != 0;
						if (!bLaunched)
						{
							DownloadErrorMessage = TEXT("Could not start the update script. See logs for more info.");
						}
					}
					OnUpdateFinished.Broadcast(bLaunched);
				}
				else
				{
					DownloadErrorMessage = FString::Printf(TEXT("Unable to download latest Submit Tool deployment. Failed with code %d, See Logs for more info."), HttpResponse->GetResponseCode());
					UE_LOGF(LogSubmitTool, Warning, "Unable to download latest Submit Tool deployment. Failed with code %d", HttpResponse->GetResponseCode());
					UE_LOGF(LogSubmitToolDebug, Warning, "Unable to download latest Submit Tool deployment. Failed with code %d\nResponse: %ls", HttpResponse->GetResponseCode(), *HttpResponse->GetContentAsString());
					OnUpdateFinished.Broadcast(false);
				}
			}
			else
			{
				DownloadErrorMessage = FString::Printf(TEXT("Unable to download latest Submit Tool deployment. Unknown Error."));
				UE_LOGF(LogSubmitTool, Warning, "Unable to connect to horde. Connection error, no response.");
				OnUpdateFinished.Broadcast(false);
			}
		});

	DownloadErrorMessage = FString();
	DownloadRequest->ProcessRequest();
	return true;
}

void FUpdateService::OnProcessDownloadRequestStream(void* InDataPtr, int64& InOutLength)
{
	if (DownloadFile == nullptr || !DownloadRequest.IsValid())
	{
		return;
	}

	if (DownloadRequest->GetStatus() == EHttpRequestStatus::Failed)
	{
		return;
	}
	this->DownloadFile->Serialize(InDataPtr, InOutLength);
	Downloaded += InOutLength;
}

FString FUpdateService::GetSubmitToolArgs() const
{
	// Rebuilt from the parsed values rather than forwarded verbatim. A caller can pass \"value\", and
	// FString::TrimQuotes trims each end independently, so CreateProc drops the closing quote off a
	// token that does not also start with one. The unmatched quote left behind makes the next process
	// read that value as the rest of the command line.
	FString Commandline;

	for (const TSharedPtr<FCmdLineParameter>& Parameter : FSubmitToolCmdLine::SubmitToolCmdLineArgs)
	{
		if (Parameter->bIsFlag)
		{
			if (FCmdLineParameters::Get().Contains(Parameter->Key))
			{
				Commandline += FString::Printf(TEXT(" -%s"), *Parameter->Key);
			}

			continue;
		}

		FString Value;
		if (!FCmdLineParameters::Get().GetValue(Parameter->Key, Value) || Value.IsEmpty())
		{
			continue;
		}

		if (Parameter->Key == FSubmitToolCmdLine::P4ChangeList && Value.Equals(TEXT("default")))
		{
			const TSharedPtr<FSubmitToolServiceProvider> Provider = ServiceProvider.Pin();
			Value = Provider.IsValid() ? Provider->GetService<IChangelistService>()->GetCLID() : FString();
			if (Value.IsEmpty())
			{
				continue;
			}
		}

		// Plain quotes: they survive CreateProc on every platform and keep values containing spaces
		// in one piece.
		Commandline += FString::Printf(TEXT(" -%s \"%s\""), *Parameter->Key, *Value);
	}

	return Commandline;
}

const FString FUpdateService::GetReadableDownloadSize()
{
	static const TCHAR* Units[] = { TEXT("B"), TEXT("KB"), TEXT("MB"), TEXT("GB"), TEXT("TB"), TEXT("PB"), TEXT("EB") };

	uint64 UnitIndex = 0;
	long bytes = Downloaded;
	while((bytes > 1024) && (UnitIndex++ < (UE_ARRAY_COUNT(Units) - 1)))
	{
		bytes >>= 10llu;
	}

	return FString::Printf(TEXT("%lu%s"), bytes, Units[UnitIndex]);
}