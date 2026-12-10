// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/WorkerRequestsLocal.h"

#include "Cooker/CookTypes.h"
#include "Cooker/CookGenerationHelper.h"
#include "Cooker/CookPackageData.h"
#include "Cooker/CookRequests.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

class FConfigFile;
class ITargetPlatform;

namespace UE::Cook
{
struct FInstigator;

bool FWorkerRequestsLocal::HasExternalRequests() const
{
	return ExternalRequests.HasRequests();
}

int32 FWorkerRequestsLocal::GetNumExternalRequests() const
{
	return ExternalRequests.GetNumRequests();
}

EExternalRequestType FWorkerRequestsLocal::DequeueNextCluster(TArray<FSchedulerCallback>& OutCallbacks,
	TArray<FFilePlatformRequest>& OutBuildRequests)
{
	return ExternalRequests.DequeueNextCluster(OutCallbacks, OutBuildRequests);
}

bool FWorkerRequestsLocal::DequeueSchedulerCallbacks(TArray<FSchedulerCallback>& OutCallbacks)
{
	return ExternalRequests.DequeueCallbacks(OutCallbacks);
}

void FWorkerRequestsLocal::DequeueAllExternal(TArray<FSchedulerCallback>& OutCallbacks,
	TArray<FFilePlatformRequest>& OutCookRequests)
{
	ExternalRequests.DequeueAll(OutCallbacks, OutCookRequests);
}

void FWorkerRequestsLocal::QueueDiscoveredPackage(FCookDirector& Cooker, FPackageData& PackageData,
	FInstigator&& Instigator, FDiscoveredPlatformSet&& ReachablePlatforms, EUrgency Urgency,
	FGenerationHelper* ParentGenerationHelper)
{
	// FWorkerRequestsRemote needs to send ParentGenerationHelper data to the coordinator, but in the local case we
	// already consumed the data in FGenerationHelper::StartQueueGeneratedPackages, so we don't use the value here.
	(void)ParentGenerationHelper;
	Cooker.QueueDiscoveredPackageOnCoordinator(PackageData, MoveTemp(Instigator), MoveTemp(ReachablePlatforms), Urgency);
}

void FWorkerRequestsLocal::EndQueueGeneratedPackages(FCookDirector& Cooker,
	FGenerationHelper& GenerationHelper)
{
	GenerationHelper.EndQueueGeneratedPackagesOnCoordinator(Cooker, FWorkerId::Local());
}

void FWorkerRequestsLocal::ReportCookedRuntimeReferences(FCookDirector& Cooker, FPackageData& PackageData,
	const ITargetPlatform* TargetPlatform, TArray<TPair<FPackageData*, EInstigator>>&& RuntimeReferences)
{
	Cooker.ReportCookedRuntimeReferencesOnCoordinator(PackageData, TargetPlatform, MoveTemp(RuntimeReferences));
}

void FWorkerRequestsLocal::AddStartCookByTheBookRequest(FFilePlatformRequest&& Request)
{
	ExternalRequests.EnqueueUnique(MoveTemp(Request));
}

void FWorkerRequestsLocal::InitializeCookOnTheFly()
{
	ExternalRequests.CookRequestEvent.Reset(FPlatformProcess::GetSynchEventFromPool());
}

void FWorkerRequestsLocal::AddCookOnTheFlyRequest(FFilePlatformRequest&& Request)
{
	ExternalRequests.EnqueueUnique(MoveTemp(Request), true /* bForceFrontOfQueue */);
	if (ExternalRequests.CookRequestEvent)
	{
		ExternalRequests.CookRequestEvent->Trigger();
	}
}

void FWorkerRequestsLocal::AddCookOnTheFlyCallback(FSchedulerCallback&& Callback)
{
	ExternalRequests.AddCallback(MoveTemp(Callback));
	if (ExternalRequests.CookRequestEvent)
	{
		ExternalRequests.CookRequestEvent->Trigger();
	}
}

void FWorkerRequestsLocal::WaitForCookOnTheFlyEvents(int TimeoutMs)
{
	if (ExternalRequests.CookRequestEvent)
	{
		ExternalRequests.CookRequestEvent->Wait(TimeoutMs, true /* bIgnoreThreadIdleStats */);
	}
}

void FWorkerRequestsLocal::AddPublicInterfaceRequest(FFilePlatformRequest&& Request, bool bForceFrontOfQueue)
{
	ExternalRequests.EnqueueUnique(MoveTemp(Request), bForceFrontOfQueue);
}

void FWorkerRequestsLocal::RemapTargetPlatforms(const TMap<ITargetPlatform*, ITargetPlatform*>& Remap)
{
	ExternalRequests.RemapTargetPlatforms(Remap);
}

void FWorkerRequestsLocal::OnRemoveSessionPlatform(const ITargetPlatform* TargetPlatform)
{
	ExternalRequests.OnRemoveSessionPlatform(TargetPlatform);
}

void FWorkerRequestsLocal::ReportDemotion(FPackageData& PackageData, ESuppressCookReason Reason)
{
}

void FWorkerRequestsLocal::ReportPromoteToSaveComplete(FPackageData& PackageData)
{
}

void FWorkerRequestsLocal::GetInitializeConfigSettings(FCookDirector& Cooker,
	const FString& OutputDirectoryOverride, FInitializeConfigSettings& Settings)
{
	Settings.LoadLocal(OutputDirectoryOverride);
}

void FWorkerRequestsLocal::GetBeginCookConfigSettings(FCookDirector& Cooker, FBeginCookContext& BeginContext,
	FBeginCookConfigSettings& Settings)
{
	Settings.LoadLocal(BeginContext);
}

void FWorkerRequestsLocal::GetBeginCookIncrementalFlags(FCookDirector& Cooker, FBeginCookContext& BeginContext)
{
	BeginContext.Cooker.LoadBeginCookIncrementalFlagsLocal(BeginContext);
}

ECookMode FWorkerRequestsLocal::GetCoordinatorCookMode(FCookDirector& Cooker)
{
	return Cooker.GetCookMode();
}

void FWorkerRequestsLocal::LogAllRequestedFiles()
{
	ExternalRequests.LogAllRequestedFiles();
}

}