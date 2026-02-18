// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolModes/InstallManifestMode.h"

#include "Algo/Transform.h"
#include "Async/TaskGraphInterfaces.h"
#include "BuildPatchTool.h"
#include "Containers/Ticker.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Interfaces/ToolMode.h"
#include "Interfaces/IBuildPatchServicesModule.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "ToolModes/ToolModesHelp.h"

class FInstallManifestToolMode : public BuildPatchTool::IToolMode
{
public:
	FInstallManifestToolMode(IBuildPatchServicesModule& BpsInterface, const TCHAR* CommandLine);
	virtual BuildPatchTool::EReturnCode Execute() override;

private:
	void RequestManifestFile(const FString& ManifestUri);
	void AppManifestHttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, FString ManifestUri);
	void FilterInstallation(const IBuildManifestRef& BuildManifest);
	void StartInstallation(const IBuildManifestRef& BuildManifest);
	void OnInstallComplete(const IBuildInstallerRef& Installer);
	void ExitTool(BuildPatchTool::EReturnCode InReturnCode);
	bool ProcessCommandline();
	void LogConfig() const;

private:
	static TCHAR const* const MODE_NAME;
	IBuildPatchServicesModule& BpsInterface;
	const TCHAR* CommandLine;
	BuildPatchTool::EReturnCode ReturnCode;
	bool bHelp;
	FString Manifest;
	FString PrevManifest;
	FString OutputDir;
	TSet<FString> FileList;
	TArray<FString> CloudDirs;
	TMap<FGuid, TArray<uint8>> EncryptionSecrets;
	IBuildManifestPtr InstallManifest;
	IBuildManifestPtr CurrentManifest;
	IBuildInstallerPtr BuildInstaller;
	bool bRejectSymlinks = false;
};

FInstallManifestToolMode::FInstallManifestToolMode(IBuildPatchServicesModule& InBpsInterface, const TCHAR* InCommandLine)
	: BpsInterface(InBpsInterface)
	, CommandLine(InCommandLine)
	, ReturnCode(BuildPatchTool::EReturnCode::OK)
	, bHelp(false)
{
}

BuildPatchTool::EReturnCode FInstallManifestToolMode::Execute()
{
	// Run any core initialisation required.
	FHttpModule::Get();

	// Parse commandline.
	if (ProcessCommandline() == false)
	{
		return BuildPatchTool::EReturnCode::ArgumentProcessingError;
	}

	// Print help if requested.
	if (bHelp)
	{
		PrintHelp<BuildPatchTool::FInstallManifestToolModeHelp>();
		return BuildPatchTool::EReturnCode::OK;
	}
	LogConfig();

	// Register secrets.
	for (const TPair<FGuid, TArray<uint8>>& IdKeyPair : EncryptionSecrets)
	{
		BpsInterface.RegisterEncryptionSecret(IdKeyPair.Key, IdKeyPair.Value);
	}

	// Main timers.
	double DeltaTime = 0.0;
	double LastTime = FPlatformTime::Seconds();

	// Setup desired frame times.
	const float MainsFramerate = 100.0f;
	const float MainsFrameTime = 1.0f / MainsFramerate;

	// Kick off the first stage then run the tick loop.
	if (!PrevManifest.IsEmpty())
	{
		RequestManifestFile(PrevManifest);
	}
	RequestManifestFile(Manifest);
	while (!IsEngineExitRequested())
	{
		// Increment global frame counter once for each app tick.
		GFrameCounter++;

		// Application tick.
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FTSTicker::GetCoreTicker().Tick(DeltaTime);

		// Flush logs.
		GLog->FlushThreadedLogs();

		// Control frame rate.
		FPlatformProcess::Sleep(FMath::Max<float>(0.0f, MainsFrameTime - (FPlatformTime::Seconds() - LastTime)));

		// Calculate deltas.
		const double AppTime = FPlatformTime::Seconds();
		DeltaTime = AppTime - LastTime;
		LastTime = AppTime;
	}

	return ReturnCode;
}

void FInstallManifestToolMode::RequestManifestFile(const FString& ManifestUri)
{
	const bool bIsHttpRequest = ManifestUri.StartsWith(TEXT("http"), ESearchCase::IgnoreCase);
	if (bIsHttpRequest)
	{
		// Create a HTTP request.
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> HttpRequest = FHttpModule::Get().CreateRequest();
		HttpRequest->OnProcessRequestComplete().BindRaw(this, &FInstallManifestToolMode::AppManifestHttpRequestComplete, ManifestUri);
		HttpRequest->SetURL(ManifestUri);
		HttpRequest->SetVerb(TEXT("GET"));
		if (!HttpRequest->ProcessRequest())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Unable to process manifest http request %s"), *ManifestUri);
			ExitTool(BuildPatchTool::EReturnCode::ToolFailure);
		}
	}
	else
	{
		// Read direct from file.
		IBuildManifestPtr LoadedManifest = BpsInterface.LoadManifestFromFile(ManifestUri);
		if (!LoadedManifest.IsValid())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Unable to read manifest from %s"), *ManifestUri);
			ExitTool(BuildPatchTool::EReturnCode::InvalidData);
		}
		else if(ManifestUri == Manifest)
		{
			InstallManifest = LoadedManifest;
		}
		else
		{
			CurrentManifest = LoadedManifest;
		}

		// Are we done loading?
		const bool bLoadComplete = (PrevManifest.IsEmpty() || CurrentManifest.IsValid()) && InstallManifest.IsValid();
		if (bLoadComplete)
		{
			FilterInstallation(InstallManifest.ToSharedRef());
		}
	}
}

void FInstallManifestToolMode::AppManifestHttpRequestComplete(FHttpRequestPtr HttpRequest, FHttpResponsePtr HttpResponse, bool bSucceeded, FString ManifestUri)
{
	if (bSucceeded && HttpResponse.IsValid())
	{
		IBuildManifestPtr LoadedManifest = BpsInterface.MakeManifestFromData(HttpResponse->GetContent());
		if (!LoadedManifest.IsValid())
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Unable to serialise manifest from %s"), *HttpRequest->GetURL());
			ExitTool(BuildPatchTool::EReturnCode::InvalidData);
		}
		else if(ManifestUri == Manifest)
		{
			InstallManifest = LoadedManifest;
		}
		else
		{
			CurrentManifest = LoadedManifest;
		}

		// Are we done loading?
		const bool bLoadComplete = (PrevManifest.IsEmpty() || CurrentManifest.IsValid()) && InstallManifest.IsValid();
		if (bLoadComplete)
		{
			FilterInstallation(InstallManifest.ToSharedRef());
		}
	}
	else
	{
		UE_LOG(LogBuildPatchTool, Error, TEXT("Unable to download manifest from %s"), *HttpRequest->GetURL());
		ExitTool(BuildPatchTool::EReturnCode::InvalidData);
	}
}

void FInstallManifestToolMode::FilterInstallation(const IBuildManifestRef& BuildManifest)
{
	if (FileList.Num() > 0)
	{
		IBuildManifestPtr FilteredManifest = BpsInterface.MergeManifests(BuildManifest, BuildManifest, BuildManifest->GetVersionString(), TSet<FString>(), FileList);
		if (FilteredManifest.IsValid())
		{
			StartInstallation(FilteredManifest.ToSharedRef());
		}
		else
		{
			UE_LOG(LogBuildPatchTool, Error, TEXT("Manifest filtering failed, check file list."));
			ExitTool(BuildPatchTool::EReturnCode::ArgumentProcessingError);
		}
	}
	else
	{
		StartInstallation(BuildManifest);
	}
}

void FInstallManifestToolMode::StartInstallation(const IBuildManifestRef& BuildManifest)
{
	using namespace BuildPatchServices;

	TSet<FGuid> AvailableSecrets;
	Algo::Transform(EncryptionSecrets, AvailableSecrets, &TPair<FGuid, TArray<uint8>>::Key);
	TSet<FGuid> NecessaryEncryptionSecrets = BuildManifest->GetNecessaryEncryptionSecretIds();

	// Configure the installer.
	FBuildInstallerConfiguration Configuration({ FInstallerAction::MakeInstallOrUpdate(CurrentManifest, BuildManifest) });
	Configuration.InstallDirectory = OutputDir;
	Configuration.StagingDirectory = FPaths::Combine(OutputDir, TEXT(".bptstage"));
	Configuration.CloudDirectories = CloudDirs;
	Configuration.EncryptionSecrets.Append(EncryptionSecrets);
	Configuration.bRejectSymlinks = bRejectSymlinks;
	if (NecessaryEncryptionSecrets.Difference(AvailableSecrets).Num() > 0)
	{
		Configuration.InstallMode = EInstallMode::Preload;
	}

	// Start the installer.
	FBuildPatchInstallerDelegate InstallerCompleteDelegate = FBuildPatchInstallerDelegate::CreateRaw(this, &FInstallManifestToolMode::OnInstallComplete);
	BuildInstaller = BpsInterface.CreateBuildInstaller(Configuration, MoveTemp(InstallerCompleteDelegate));
	BuildInstaller->StartInstallation();

}

void FInstallManifestToolMode::OnInstallComplete(const IBuildInstallerRef& Installer)
{
	using namespace BuildPatchServices;
	const FBuildInstallerConfiguration& InstallerConfiguration = Installer->GetConfiguration();
	const FBuildInstallStats& InstallBuildStatistics = Installer->GetBuildStatistics();
	const bool bSuccess = Installer->CompletedSuccessfully();

	if (!bSuccess)
	{
		UE_LOG(LogBuildPatchTool, Display, TEXT("Install completed with failure. Error code: %s."), *Installer->GetErrorCode());
		ExitTool(BuildPatchTool::EReturnCode::ToolFailure);
	}
	else
	{
		UE_LOG(LogBuildPatchTool, Display, TEXT("Install completed successfully."));
		ExitTool(BuildPatchTool::EReturnCode::OK);
	}
}

void FInstallManifestToolMode::ExitTool(BuildPatchTool::EReturnCode InReturnCode)
{
	ReturnCode = InReturnCode;
	RequestEngineExit(TEXT("Installer complete."));
}

bool FInstallManifestToolMode::ProcessCommandline()
{
#define PARSE_SWITCH(Switch) ParseSwitch(TEXT(#Switch "="), Switch, Switches)

	TArray<FString> Tokens, Switches;
	FCommandLine::Parse(CommandLine, Tokens, Switches);

	bHelp = ParseOption(TEXT("help"), Switches);
	if (bHelp)
	{
		return true;
	}

	PARSE_SWITCH(Manifest);
	PARSE_SWITCH(PrevManifest);
	PARSE_SWITCH(OutputDir);
	PARSE_SWITCH(FileList);
	PARSE_SWITCH(CloudDirs);

	bRejectSymlinks = ParseOption(TEXT("RejectSymlinks"), Switches);

	NormalizeUriFile(Manifest);
	NormalizeUriFile(PrevManifest);
	NormalizeUriPath(OutputDir);
	for (FString& File : FileList)
	{
		NormalizeUriPath(File);
	}
	for (FString& CloudDir : CloudDirs)
	{
		NormalizeUriFile(CloudDir);
	}
	if (CloudDirs.Num() == 0)
	{
		CloudDirs.Add(FPaths::GetPath(Manifest));
	}

	// Parse all the secret key and ID pairs.
	FString ParseErrorMessage;
	if (!ParsePairs(TEXT("EncryptionSecretId="), TEXT("EncryptionSecretKey="), Switches, EncryptionSecrets, ParseErrorMessage) && !ParseErrorMessage.IsEmpty())
	{
		UE_LOG(LogBuildPatchTool, Error, TEXT("%s"), *ParseErrorMessage);
		return false;
	}

#undef PARSE_SWITCH
	return true;
}

void FInstallManifestToolMode::LogConfig() const
{
	UE_LOG(LogBuildPatchTool, Log, TEXT("-----Configuration for InstallManifest------"));
	UE_LOG(LogBuildPatchTool, Log, TEXT("  PrevManifest:   %s"), *PrevManifest);
	UE_LOG(LogBuildPatchTool, Log, TEXT("  Manifest:       %s"), *Manifest);
	UE_LOG(LogBuildPatchTool, Log, TEXT("  RejectSymlinks: %s"), bRejectSymlinks ? TEXT("true") : TEXT("false"));
	UE_LOG(LogBuildPatchTool, Log, TEXT("  OutputDir:      %s"), *OutputDir);
	bool bFirst = true;
	for (const FString& File : FileList)
	{
		if (bFirst)
		{
			bFirst = false;
			UE_LOG(LogBuildPatchTool, Log, TEXT("  FileList:     %s"), *File);
		}
		else
		{
			UE_LOG(LogBuildPatchTool, Log, TEXT("                %s"), *File);
		}
	}
	bFirst = true;
	for (const FString& CloudDir : CloudDirs)
	{
		if (bFirst)
		{
			bFirst = false;
			UE_LOG(LogBuildPatchTool, Log, TEXT("  CloudDirs:      %s"), *CloudDir);
		}
		else
		{
			UE_LOG(LogBuildPatchTool, Log, TEXT("                  %s"), *CloudDir);
		}
	}
	for (const TPair<FGuid, TArray<uint8>>& EncryptionSecret : EncryptionSecrets)
	{
		UE_LOG(LogBuildPatchTool, Log, TEXT("  AvailableSecretId: %s"), *EncryptionSecret.Key.ToString());
	}
}

IMPLEMENT_BPT_MODE(InstallManifest, FInstallManifestToolMode);
