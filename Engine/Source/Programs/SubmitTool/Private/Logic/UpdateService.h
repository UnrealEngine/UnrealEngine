// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Parameters/SubmitToolParameters.h"
#include "Logic/Services/Interfaces/ISubmitToolService.h"

class IHttpRequest;
class FSubmitToolServiceProvider;

enum class EUpdateMode : uint8
{
	// Download, then launch the swap script from the download callback and let it restart SubmitTool
	// with the arguments this instance was given.
	RelaunchAfterUpdate,
	// Download only. The caller launches the script itself via LaunchStagedUpdate() and nothing is
	// restarted.
	StageOnly,
};

class FUpdateService final: public ISubmitToolService
{
public:
	FUpdateService() = delete;
	FUpdateService(const FHordeParameters& InHordeParameters, const FAutoUpdateParameters& InAutoUpdateParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider);
	~FUpdateService();

	bool CheckForNewVersion();

	const FString& GetDeployId();
	const FString& GetLocalVersion();
	const FString& GetLatestVersion(bool bForce = false);
	const FString& GetDownloadedVersion() const { return LatestVersionDownloaded; }

	// Why the last swap script did not install what it downloaded, empty if it did or if this instance
	// was not started by one. Populated by CheckForNewVersion.
	const FString& GetPreviousUpdateError() const { return PreviousUpdateError; }

	void InstallLatestVersion(EUpdateMode InMode = EUpdateMode::RelaunchAfterUpdate);
	void Cancel();

	// Launches the swap script for a StageOnly install and returns its process id, 0 if it did not
	// start. The script kills SubmitTool by name and overwrites the install folder, so call this once
	// the caller is done with the current binary.
	uint32 LaunchStagedUpdate();

	// Broadcast once per InstallLatestVersion call, from every path that ends the attempt.
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnUpdateFinished, bool /*bSuccess*/);
	FOnUpdateFinished OnUpdateFinished;

	const FString GetDownloadMessage();

private:
	bool DownloadLatestVersion(const FString& DeployId, const FString& LatestVersion, EUpdateMode InMode);
	FString GetSubmitToolArgs() const;
	uint32 StartAutoUpdateScript(bool bInAllowRelaunch);
	void SaveLocalVersionToFile() const;

	void OnProcessDownloadRequestStream(void* InDataPtr, int64& InOutLength);
	const FString GetReadableDownloadSize();

	// Consumes the file the swap script leaves behind on failure, so the reason is reported once.
	void LoadPreviousUpdateError();

private:
	const FHordeParameters& HordeParameters;
	const FAutoUpdateParameters& AutoUpdateParameters;
	TWeakPtr<FSubmitToolServiceProvider> ServiceProvider;

	FArchive* DownloadFile;
	TSharedPtr<IHttpRequest> DownloadRequest;
	long Downloaded = 0;

	FString LatestVersionDownloaded;

	const FString DeployIdFilePath;
	const FString LocalDownloadZip;
	const FString LocalVersionFile;
	const FString UpdateFailedFile;
	const FString LocalAutoUpdateScript;

	FString DeployId;
	FString LocalVersion;
	FString RemoteVersion;

	FString DownloadErrorMessage;
	FString PreviousUpdateError;
};

Expose_TNameOf(FUpdateService);
