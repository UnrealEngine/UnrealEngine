// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IrisIADAsyncLoadHandler.h"

#include "IrisIADBridgeLog.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Net::IADBridge
{

// Global enable for the replication-driven on-demand install path. Kept named net.iris.EnableIADReplication
// (it moved out of IrisCore into this plugin) so existing dashboards/automation keep working. When false the
// handler declines every request and Iris performs a normal load.
static bool bEnableIADReplication = false;
static FAutoConsoleVariableRef CVarEnableIADReplication(
	TEXT("net.iris.EnableIADReplication"),
	bEnableIADReplication,
	TEXT("Enable the replication-driven on-demand install path. When true, the IAD bridge installs any on-demand package before Iris loads it. When false, Iris falls back to a normal async load (correct for regular / StreamOnDemand content)."),
	ECVF_Default);

// When enabled, every replication-driven load whose target package is on-demand is logged with a
// "ReplicationDownload:" prefix, so the IAD fetches replication triggers can be grepped/counted.
static bool bLogReplicationDownloads = false;
static FAutoConsoleVariableRef CVarLogReplicationDownloads(
	TEXT("net.iris.LogReplicationDownloads"),
	bLogReplicationDownloads,
	TEXT("Log each replication-driven async load whose target package is in an on-demand container (i.e. could need a network fetch). Use to count / inspect IAD downloads triggered by replication."),
	ECVF_Default);

// Process-wide counters for replication-triggered on-demand installs. Updated from the install/load
// completion paths and read by the on-screen debug overlay (see IrisIADBridgeModule.cpp). FThreadSafeCounter
// rather than std::atomic so the updates are AutoRTFM-safe (install completions can run inside a transaction).
namespace ReplicationDownloadCounters
{
	static FThreadSafeCounter InflightInstalls;
	static FThreadSafeCounter CompletedInstalls;
	static FThreadSafeCounter FailedInstalls;
	static FThreadSafeCounter64 TotalBytesFetched;
}

FReplicationDownloadStatsSnapshot FIrisIADAsyncLoadHandler::GetStats()
{
	FReplicationDownloadStatsSnapshot Snapshot;
	Snapshot.InflightInstalls = ReplicationDownloadCounters::InflightInstalls.GetValue();
	Snapshot.CompletedInstalls = ReplicationDownloadCounters::CompletedInstalls.GetValue();
	Snapshot.FailedInstalls = ReplicationDownloadCounters::FailedInstalls.GetValue();
	Snapshot.TotalBytesFetched = static_cast<uint64>(ReplicationDownloadCounters::TotalBytesFetched.GetValue());
	return Snapshot;
}

FIrisIADAsyncLoadHandler::FIrisIADAsyncLoadHandler()
{
	PostGarbageCollectHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddRaw(this, &FIrisIADAsyncLoadHandler::OnPostGarbageCollect);
}

FIrisIADAsyncLoadHandler::~FIrisIADAsyncLoadHandler()
{
	FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostGarbageCollectHandle);
	CancelAll();
}

void FIrisIADAsyncLoadHandler::FireCompletions(TArray<FLoadPackageAsyncDelegate>& Completions, FName PackagePath, UPackage* Package, EAsyncLoadingResult::Type Result)
{
	for (FLoadPackageAsyncDelegate& Completion : Completions)
	{
		Completion.ExecuteIfBound(PackagePath, Package, Result);
	}
}

UE::Net::EIrisAsyncLoadResult FIrisIADAsyncLoadHandler::RequestAsyncLoad(FName PackagePath, TAsyncLoadPriority Priority, FLoadPackageAsyncDelegate OnCompleted)
{
	// Kill-switch: decline so Iris does a normal load.
	if (!bEnableIADReplication)
	{
		return UE::Net::EIrisAsyncLoadResult::Declined;
	}

	UE::IoStore::IOnDemandIoStore* Store = UE::IoStore::TryGetOnDemandIoStore();
	if (Store == nullptr)
	{
		return UE::Net::EIrisAsyncLoadResult::Declined;
	}

	const FPackageId PackageId = FPackageId::FromName(PackagePath);

	// Only claim packages that are actually on-demand. Non-on-demand packages (and transient query
	// failures) are declined so Iris loads them directly -- preserving today's behavior where regular /
	// StreamOnDemand content is loaded without an install.
	UE::IoStore::FOnDemandIsOnDemandArgs IsOnDemandArgs;
	IsOnDemandArgs.PackageIds.Add(PackageId);
	const TIoStatusOr<UE::IoStore::FOnDemandIsOnDemandResult> IsOnDemandResult = Store->GetIsOnDemand(IsOnDemandArgs);
	if (!IsOnDemandResult.IsOk() || !IsOnDemandResult.ValueOrDie().bIsOnDemand)
	{
		return UE::Net::EIrisAsyncLoadResult::Declined;
	}

	{
		UE::TUniqueLock Lock(InstallsMutex);

		// Dedup by package: if an install/load is already in flight for this package, just attach our
		// completion to it (replaces Iris' old per-RefHandle WaitingRefHandles merge, now package-keyed).
		if (FInstall* Existing = Installs.Find(PackagePath))
		{
			Existing->Completions.Add(MoveTemp(OnCompleted));
			return UE::Net::EIrisAsyncLoadResult::Started;
		}

		FInstall NewInstall;
		NewInstall.ContentHandle = UE::IoStore::FOnDemandContentHandle::Create(FString::Printf(TEXT("IrisIADBridge:%s"), *PackagePath.ToString()));
		NewInstall.Completions.Add(MoveTemp(OnCompleted));

		UE::IoStore::FOnDemandInstallArgs InstallArgs;
		InstallArgs.PackageIds.Add(PackageId);
		InstallArgs.ContentHandle = NewInstall.ContentHandle;
		InstallArgs.Priority = Priority;
		// CallbackOnGameThread: completions must fire on the game thread.
		// InstallSoftReferences: pin soft refs + lazy bulk data too, otherwise lazy chunk reads hit NotInstalled.
		// AllowMissingDependencies: don't fail the install on missing iochunk dependencies.
		InstallArgs.Options =
			UE::IoStore::EOnDemandInstallOptions::CallbackOnGameThread
			| UE::IoStore::EOnDemandInstallOptions::AllowMissingDependencies
			| UE::IoStore::EOnDemandInstallOptions::InstallSoftReferences;

		// CallbackOnGameThread defers the completion, so it cannot fire synchronously inside Install() and
		// touch the entry before we store the request below. Cancel is likewise asynchronous, so the callback
		// can outlive the handler -- hold a weak reference and drop the completion if it has been destroyed.
		UE::IoStore::FOnDemandInstallRequest InFlight = Store->Install(MoveTemp(InstallArgs),
			[WeakThis = AsWeak(), PackagePath, Priority](UE::IoStore::FOnDemandInstallResult Result)
			{
				if (TSharedPtr<FIrisIADAsyncLoadHandler> PinnedThis = WeakThis.Pin())
				{
					PinnedThis->OnInstallComplete(PackagePath, Priority, MoveTemp(Result));
				}
			});

		// FOnDemandIoStore::Install discards the completion callback and returns an unissued request when the
		// installer is not up (pre-OnPostFork on forking servers, or a failed install cache init). Claiming the
		// load would leave Iris waiting forever on a delegate that can never fire, so report Failed and let it
		// mark the reference broken. An issued request is constructed Pending, so None is unambiguous.
		if (InFlight.GetStatus() == UE::IoStore::FOnDemandInstallRequest::EStatus::None)
		{
			UE_LOGF(LogIrisIADBridge, Error,
				"ReplicationDownload: install could not be issued for %ls (on-demand installer unavailable); failing the load.",
				*PackagePath.ToString());

			return UE::Net::EIrisAsyncLoadResult::Failed;
		}

		NewInstall.InstallRequest = MoveTemp(InFlight);
		Installs.Add(PackagePath, MoveTemp(NewInstall));
	}

	ReplicationDownloadCounters::InflightInstalls.Increment();

	UE_CLOGF(bLogReplicationDownloads, LogIrisIADBridge, Display,
		"ReplicationDownload: %ls -- on-demand, installing before load", *PackagePath.ToString());

	return UE::Net::EIrisAsyncLoadResult::Started;
}

UE::Net::EIrisSyncLoadResult FIrisIADAsyncLoadHandler::TrySyncLoad(FName PackagePath, UPackage*& OutPackage)
{
	// Kill-switch: decline so Iris does its normal synchronous load.
	if (!bEnableIADReplication)
	{
		return UE::Net::EIrisSyncLoadResult::Declined;
	}

	UE::IoStore::IOnDemandIoStore* Store = UE::IoStore::TryGetOnDemandIoStore();
	if (Store == nullptr)
	{
		return UE::Net::EIrisSyncLoadResult::Declined;
	}

	const FPackageId PackageId = FPackageId::FromName(PackagePath);

	// Only claim packages that are actually on-demand. Non-on-demand packages (and transient query failures)
	// are declined so Iris loads them directly -- matching RequestAsyncLoad and preserving the pre-IAD behavior
	// for regular / StreamOnDemand content.
	UE::IoStore::FOnDemandIsOnDemandArgs IsOnDemandArgs;
	IsOnDemandArgs.PackageIds.Add(PackageId);
	const TIoStatusOr<UE::IoStore::FOnDemandIsOnDemandResult> IsOnDemandResult = Store->GetIsOnDemand(IsOnDemandArgs);
	if (!IsOnDemandResult.IsOk() || !IsOnDemandResult.ValueOrDie().bIsOnDemand)
	{
		return UE::Net::EIrisSyncLoadResult::Declined;
	}

	// The package is on-demand. A synchronous LoadPackage would issue chunk reads that only resolve if the
	// content is already installed/pinned in the install cache. The public IOnDemandIoStore interface exposes
	// no synchronous query that can confirm that state (GetInstallSize reports TOC bytes, not what is actually
	// cached; the DoNotDownload install is asynchronous), and we must not block-install here. So we fail fast:
	// IrisCore must NOT issue a doomed blocking load. This restores the detect-and-fail-fast guard that existed
	// before the on-demand path was moved out of IrisCore into this handler.
	UE_LOGF(LogIrisIADBridge, Error,
		"ReplicationDownload: %ls is on-demand and cannot be loaded synchronously (chunks not guaranteed installed). Failing fast; not issuing a blocking load. Resolve this reference via the async path or pre-install the content.",
		*PackagePath.ToString());

	return UE::Net::EIrisSyncLoadResult::Failed;
}

void FIrisIADAsyncLoadHandler::OnInstallComplete(FName PackagePath, TAsyncLoadPriority Priority, UE::IoStore::FOnDemandInstallResult Result)
{
	ReplicationDownloadCounters::InflightInstalls.Decrement();

	if (!Result.IsOk())
	{
		ReplicationDownloadCounters::FailedInstalls.Increment();

		// Pull the entry out under the lock, then fire completions with the lock released.
		TArray<FLoadPackageAsyncDelegate> Completions;
		{
			UE::TUniqueLock Lock(InstallsMutex);
			if (FInstall* Entry = Installs.Find(PackagePath))
			{
				Completions = MoveTemp(Entry->Completions);
				Installs.Remove(PackagePath); // Releases the content handle pin.
			}
			else
			{
				// Canceled (CancelAll) while in flight -- nothing to fire.
				return;
			}
		}

		UE_LOGF(LogIrisIADBridge, Error, "ReplicationDownload: install FAILED for %ls: %ls",
			*PackagePath.ToString(), *Result.Error->GetErrorMessage().ToString());

		FireCompletions(Completions, PackagePath, nullptr, EAsyncLoadingResult::Failed);
		return;
	}

	const uint64 DownloadedBytes = Result.Progress.GetTotalDownloadSize();
	ReplicationDownloadCounters::CompletedInstalls.Increment();
	ReplicationDownloadCounters::TotalBytesFetched.Add(static_cast<int64>(DownloadedBytes));

	UE_CLOGF(bLogReplicationDownloads, LogIrisIADBridge, Display,
		"ReplicationDownload: install OK for %ls -- fetched %llu bytes", *PackagePath.ToString(), DownloadedBytes);

	// Install succeeded: the entry (and its still-pinned content handle) stays in the map until the package
	// load completes. Kick a normal async load, routing completion back to OnPackageLoaded on the game thread.
	{
		UE::TUniqueLock Lock(InstallsMutex);
		if (!Installs.Contains(PackagePath))
		{
			// Canceled between install completion and here -- nothing to load.
			return;
		}
	}

	// CancelAll cannot cancel an in-flight LoadPackageAsync. CreateSPLambda is the weak-binding idiom despite the
	// name -- TBaseSPLambdaDelegateInstance stores the handler as a TWeakPtr and AsyncLoading2 fires the callback
	// through ExecuteIfBound, so a load completing after the handler is destroyed is dropped, not dereferenced.
	LoadPackageAsync(PackagePath.ToString(),
		FLoadPackageAsyncDelegate::CreateSPLambda(this,
			[this](const FName& LoadedPackageName, UPackage* LoadedPackage, EAsyncLoadingResult::Type LoadResult)
			{
				OnPackageLoaded(LoadedPackageName, LoadedPackage, LoadResult);
			}),
		Priority);
}

void FIrisIADAsyncLoadHandler::OnPackageLoaded(FName PackagePath, UPackage* Package, EAsyncLoadingResult::Type Result)
{
	TArray<FLoadPackageAsyncDelegate> Completions;
	{
		UE::TUniqueLock Lock(InstallsMutex);
		FInstall* Entry = Installs.Find(PackagePath);
		if (Entry == nullptr)
		{
			// Canceled (CancelAll) while the load was in flight.
			return;
		}

		Completions = MoveTemp(Entry->Completions);

		if (Package != nullptr && Result == EAsyncLoadingResult::Succeeded)
		{
			// Keep the chunks pinned while the loaded package is resident: on-demand-backed assets read
			// install-cache chunks (streamed mips/audio/bulk) after load. Released in OnPostGarbageCollect once
			// the package is collected -- a referenced export keeps its package alive, so this never unpins early.
			ResidentPins.Add(FObjectKey(Package), MoveTemp(Entry->ContentHandle));
		}
		// On failure nothing is resident to protect; dropping the entry releases the pin.
		Installs.Remove(PackagePath);
	}

	FireCompletions(Completions, PackagePath, Package, Result);
}

void FIrisIADAsyncLoadHandler::OnPostGarbageCollect()
{
	// A referenced export keeps its package reachable through GC, so a resident pin's key resolves to null only
	// once its package (and thus the asset) has been collected -- the point at which the chunks are no longer
	// needed and can be unpinned. Runs on the game thread after GC with the GC lock released.
	UE::TUniqueLock Lock(InstallsMutex);
	for (auto It = ResidentPins.CreateIterator(); It; ++It)
	{
		if (It.Key().ResolveObjectPtr() == nullptr)
		{
			It.RemoveCurrent(); // Releases the content handle pin.
		}
	}
}

void FIrisIADAsyncLoadHandler::CancelAll()
{
	TArray<UE::IoStore::FOnDemandInstallRequest> ToCancel;
	{
		UE::TUniqueLock Lock(InstallsMutex);
		ToCancel.Reserve(Installs.Num());
		for (TPair<FName, FInstall>& Pair : Installs)
		{
			ToCancel.Add(MoveTemp(Pair.Value.InstallRequest));
		}
		Installs.Empty();      // releases in-flight content handles
		ResidentPins.Empty();  // releases pins held for resident packages
	}

	for (UE::IoStore::FOnDemandInstallRequest& Request : ToCancel)
	{
		Request.Cancel();
	}
}

} // namespace UE::Net::IADBridge
