// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Cooker/CookDirector.h"
#include "Cooker/CookRequests.h"
#include "Cooker/CookTypes.h"
#include "Cooker/CookWorkerClient.h"
#include "HAL/Platform.h"
#include "Cooker/IWorkerRequests.h"

class FConfigFile;
class ITargetPlatform;

namespace UE::Cook { struct FCoordinatorConnectionInfo; }

namespace UE::Cook
{
struct FInstigator;
struct FPackageData;

/**
 * An IWorkerRequests for CookWorkers in MultiProcess cooks: functions are implemented as interprocess messages
 * to/from the CookCoordinator.
 */
class FWorkerRequestsRemote : public IWorkerRequests
{
public:
	FWorkerRequestsRemote(FCookDirector& InCooker);

	virtual bool HasExternalRequests() const override;
	virtual int32 GetNumExternalRequests() const override;
	virtual EExternalRequestType DequeueNextCluster(TArray<FSchedulerCallback>& OutCallbacks,
		TArray<FFilePlatformRequest>& OutBuildRequests) override;
	virtual bool DequeueSchedulerCallbacks(TArray<FSchedulerCallback>& OutCallbacks) override;
	virtual void DequeueAllExternal(TArray<FSchedulerCallback>& OutCallbacks,
		TArray<FFilePlatformRequest>& OutCookRequests) override;
	virtual void RemapTargetPlatforms(const TMap<ITargetPlatform*, ITargetPlatform*>& Remap) override;
	virtual void OnRemoveSessionPlatform(const ITargetPlatform* TargetPlatform) override;
	virtual void QueueDiscoveredPackage(FCookDirector& Cooker, FPackageData& PackageData,
		FInstigator&& Instigator, FDiscoveredPlatformSet&& ReachablePlatforms, EUrgency Urgency,
		FGenerationHelper* ParentGenerationHelper) override;
	virtual void EndQueueGeneratedPackages(FCookDirector& Cooker, FGenerationHelper& GenerationHelper) override;
	virtual void ReportCookedRuntimeReferences(FCookDirector& Cooker, FPackageData& PackageData,
		const ITargetPlatform* TargetPlatform,
		TArray<TPair<FPackageData*, EInstigator>>&& RuntimeReferences) override;
	virtual void AddStartCookByTheBookRequest(FFilePlatformRequest&& Request) override;
	virtual void InitializeCookOnTheFly() override;
	virtual void AddCookOnTheFlyRequest(FFilePlatformRequest&& Request) override;
	virtual void AddCookOnTheFlyCallback(FSchedulerCallback&& Callback) override;
	virtual void WaitForCookOnTheFlyEvents(int TimeoutMs) override;
	virtual void AddPublicInterfaceRequest(FFilePlatformRequest&& Request, bool bForceFrontOfQueue) override;

	virtual void ReportDemotion(FPackageData& PackageData, ESuppressCookReason Reason) override;
	virtual void ReportPromoteToSaveComplete(FPackageData& PackageData) override;
	virtual void GetInitializeConfigSettings(FCookDirector& Cooker, const FString& OutputOverrideDirectory,
		FInitializeConfigSettings& Settings) override;
	virtual void GetBeginCookConfigSettings(FCookDirector& Cooker, FBeginCookContext& BeginContext,
		FBeginCookConfigSettings& Settings) override;
	virtual void GetBeginCookIncrementalFlags(FCookDirector& Cooker, FBeginCookContext& BeginContext) override;
	virtual ECookMode GetCoordinatorCookMode(FCookDirector& Cooker) override;

	virtual void LogAllRequestedFiles() override;

private:
	void LogCalledCookByTheBookError(const TCHAR* FunctionName) const;
	void LogCalledCookOnTheFlyError(const TCHAR* FunctionName) const;
	void LogCalledPublicInterfaceError(const TCHAR* FunctionName) const;

private:
	FExternalRequests ExternalRequests;
	FCookWorkerClient& CookWorkerClient;
};

}