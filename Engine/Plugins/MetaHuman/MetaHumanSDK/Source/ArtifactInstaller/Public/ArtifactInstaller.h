// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ArtifactDownloaderTypes.h"
#include "ArtifactManifest.h"
#include "Misc/Optional.h"

class UArtifactDownloaderSubsystem;
class FArtifactRequestHandle;
class FArtifactInstaller;
class IEditorAccount;
class IModularFeature;

namespace UE::ArtifactInstaller
{
	/** Formats a byte count in the current locale using decimal units (1 MB = 1,000,000 bytes). */
	ARTIFACTINSTALLER_API FText FormatByteSize(uint64 NumBytes);
}

/** Identifies a manifest and the editor feature requesting its files. */
struct FArtifactInstallOptions
{
	/** Object path to a UArtifactManifest asset, for example /MyPlugin/Manifests/Samples.Samples. */
	FString ManifestPath;

	/** Name of the content as it should appear in status messages, for example "sample assets". */
	FText DisplayName;
};

/** What a request is doing or waiting for. Ready, Cancelled, and Failed are terminal. */
enum class EArtifactInstallState : uint8
{
	Checking,                     // Checking local files and, if needed, download information and free disk space.
	AwaitingDownloadConfirmation, // Waiting for the caller to confirm the total download size.
	AwaitingAgreements,           // Waiting for the user to review and accept each required agreement.
	ReadyToDownload,              // All confirmations are in place; the caller can start the download.
	Acquiring,                    // Downloading or verifying files.
	Registering,                  // Checking that installed Unreal packages can be found by the asset registry.
	Ready,                        // All required files are ready to use, whether downloaded or already present.
	Cancelled,                    // Stopped before completion; some files may already have been installed.
	Failed                        // The request could not make all required files ready.
};

/** Why the installer could not verify that there is enough space for the remaining files. */
enum class EArtifactInstallDiskSpaceFailure : uint8
{
	None,
	InsufficientSpace,
	Unavailable
};

/** Progress for one file that needs to be downloaded. */
struct FArtifactInstallFileStatus
{
	/** Mounted destination from the manifest, not an absolute disk path. */
	FString DestinationPath;

	/** Size and progress in bytes. The size is populated as the request checks each file. */
	int64 TotalBytes = 0;
	int64 CompletedBytes = 0;

	/** Current transfer rate, or zero when no estimate is available. */
	double BytesPerSecond = 0.0;

	/** Downloader phase for this file. bStarted tells you whether the request has begun acquiring it. */
	EArtifactDownloaderState State = EArtifactDownloaderState::Queued;
	bool bStarted = false;

	/** True once the downloader has successfully installed this file. */
	bool bComplete = false;
};

/** Free space measured on a destination volume. */
struct FArtifactInstallDiskSpaceStatus
{
	/** Mounted path of one file on the volume, not an absolute disk path. */
	FString DestinationPath;
	uint64 AvailableBytes = 0;
};

/** Space required and available on a destination volume that could not fit its files. */
struct FArtifactInstallDiskSpaceShortfall
{
	uint64 RequiredBytes = 0;
	uint64 AvailableBytes = 0;

	/** Formats both amounts, using exact bytes if rounding would hide the shortfall. */
	ARTIFACTINSTALLER_API void FormatSizes(FText& OutRequired, FText& OutAvailable) const;
};

/** State and progress reported to the caller. Copy it if you need to retain a snapshot. */
struct FArtifactInstallStatus
{
	EArtifactInstallState State = EArtifactInstallState::Checking;

	/** Byte counts for the files being acquired, excluding files that were already ready. */
	int64 TotalBytes = 0;
	int64 CompletedBytes = 0;

	/** True once the combined download size is known, even if the disk space check fails. */
	bool bSizeKnown = false;
	/** Per-volume snapshot from the last successful space check. Empty until the check passes, and cleared before rechecking. */
	TArray<FArtifactInstallDiskSpaceStatus> DestinationDiskSpace;

	/** Localized text describing the current activity. Empty when the request fails. */
	FText StatusMessage;
	/** Human-readable explanation of a failure, which may come from local checks or online work. */
	FText FailureMessage;
	/** Whether the request failed while checking download information or required agreements. */
	bool bDownloadInfoCheckFailed = false;
	/** Whether a destination disk lacked space or its free space could not be determined. */
	EArtifactInstallDiskSpaceFailure DiskSpaceFailure = EArtifactInstallDiskSpaceFailure::None;
	/** Measurements for the volume that blocked installation. Unset if no shortfall was measured. */
	TOptional<FArtifactInstallDiskSpaceShortfall> DiskSpaceShortfall;

	/** Number of files in FilesToDownload whose download information has been checked. */
	int32 CheckedFiles = 0;
	/** Files found missing or mismatched at the start. They stay in the list after downloading so callers can track progress. */
	TArray<FArtifactInstallFileStatus> FilesToDownload;

	/** Agreements to present, including their text. AcceptedAgreements lists ones accepted in this request. */
	TArray<FArtifactAgreement> Agreements;
	/** Acceptances recorded by this request, not a list of everything the user has accepted with the service. */
	TArray<FArtifactAgreement> AcceptedAgreements;
	/** Pass the revision of the list you showed the user when accepting an agreement. */
	uint32 AgreementRevision = 0;
	/**
	 * True when the request checked the agreements again during acquisition and found terms still needing acceptance.
	 * Use this to explain why the user is being asked to review agreements again.
	 */
	bool bTermsChanged = false;
};

/**
 * Installs the exact file versions listed in a manifest. After Start, if files are needed, call ConfirmDownloadSize
 * once the user has seen and approved the size. Present any agreements for acceptance, then call StartDownload
 * when the request is ReadyToDownload. Already-installed files need no confirmation.
 *
 * Keep a shared pointer before calling Start. Use the request and release the last reference on the game thread;
 * callbacks also run there. A request runs once. Create a new one to retry.
 */
class FArtifactInstallRequest : public TSharedFromThis<FArtifactInstallRequest>
{
public:
	/** Called for state or progress updates. The status is valid only for the duration of the callback. */
	using FOnStateUpdate = TFunction<void(const FArtifactInstallStatus&)>;
	/** Called after the final update: true for Ready, or false and an explanation for Failed. Not called on cancellation. */
	using FOnComplete = TFunction<void(bool, const FText&)>;

	/** Stops the request if the caller releases it before completion. */
	ARTIFACTINSTALLER_API ~FArtifactInstallRequest();

	/**
	 * Checks the manifest and local files. If anything needs to be downloaded, looks up its size and checks
	 * free space on the destination disks before requesting confirmation. Online checks can ask the editor
	 * host to prompt for sign-in. Callbacks can run before Start returns.
	 */
	ARTIFACTINSTALLER_API void Start();

	/**
	 * Records the user's approval of the displayed download size. Does not check disk space or start a transfer.
	 * Only works in AwaitingDownloadConfirmation when the size is known.
	 */
	ARTIFACTINSTALLER_API void ConfirmDownloadSize();

	/**
	 * Records the user's acceptance of the agreement text you showed them. Only works in AwaitingAgreements.
	 * Stale and duplicate actions are ignored.
	 *
	 * @param Id The service's identifier for the agreement the user accepted.
	 * @param Version The service's version of that individual agreement; this is the version recorded as accepted.
	 * @param ReviewedRevision The request's AgreementRevision from the status you used to display the text. It guards
	 *                         against accepting from an out-of-date view, even if the same ID and version still appear.
	 */
	ARTIFACTINSTALLER_API void AcceptAgreement(const FString& Id, int32 Version, uint32 ReviewedRevision);

	/** Starts or resumes acquisition in ReadyToDownload if enough space is still available. If terms change, the request can return to Checking. */
	ARTIFACTINSTALLER_API void StartDownload();

	/** Stops the request without sending another status or completion update. It does not undo files already installed. */
	ARTIFACTINSTALLER_API void Cancel();

	/** Returns the live status, including its State. Copy it to keep the values across later updates. */
	const FArtifactInstallStatus& GetStatus() const { return Progress; }

	/** Returns the options supplied when this request was created. */
	const FArtifactInstallOptions& GetOptions() const { return Options; }

	/** Broadcast when this request is canceled while active, after state becomes Cancelled. */
	DECLARE_MULTICAST_DELEGATE(FOnCancelled);
	FOnCancelled& OnCancelled() { return CancelledDelegate; }

private:
	friend class FArtifactInstaller;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FArtifactInstallerWizardSpec;
#endif
	FArtifactInstallRequest(FArtifactInstaller& InOwner, FArtifactInstallOptions InOptions, FOnStateUpdate InUpdate, FOnComplete InComplete);
	FArtifactInstallRequest(const FArtifactInstallRequest&) = delete;
	FArtifactInstallRequest(FArtifactInstallRequest&&) = delete;
	FArtifactInstallRequest& operator=(const FArtifactInstallRequest&) = delete;
	FArtifactInstallRequest& operator=(FArtifactInstallRequest&&) = delete;

	bool IsActive() const;
	void CancelInternal(bool bInDestroying);
	void Notify();
	void Finish(bool bSuccess, const FText& Error);
	void FinishCheckFailure(const FArtifactManifestEntry& File, const TCHAR* Stage, const FString& Reason, const FText& Error);
	bool CheckDiskSpace();
	void QueryNext();
	void OnQueryComplete(const FArtifactQueryResult& Result);
	void DownloadNext();
	void OnDownloadProgress(const FArtifactProgress& Value);
	void OnDownloadComplete(const FArtifactOutcome& Outcome);
	void Register();
	void UpdateConsentState();
	void BeginRefresh();
	void WatchAccount();
	void StopWatchingAccount();
	void OnAccountChanged();
	void OnAccountFeatureRegistered(const FName& Type, IModularFeature* Feature);
	void OnAccountFeatureUnregistered(const FName& Type, IModularFeature* Feature);

	FArtifactInstaller& Owner;
	FArtifactInstallOptions Options;
	bool bStarted = false;
	bool bCompleted = false;
	bool bCallbacksCancelled = false;
#if WITH_DEV_AUTOMATION_TESTS
	bool bForceLowDiskSpaceForTest = false;
#endif
	EArtifactInstallState State = EArtifactInstallState::Checking;
	FArtifactInstallStatus Progress;
	FOnStateUpdate OnStateUpdate;
	FOnComplete OnComplete;
	TWeakObjectPtr<UArtifactDownloaderSubsystem> Subsystem;
	TSharedPtr<FArtifactRequestHandle> Handle;
	FString CallingPluginName;
	TArray<FArtifactManifestEntry> Files;
	TArray<int32> MissingFiles;
	TArray<TArray<int32>> FileAgreementIndices;
	TArray<FArtifactAgreement> PreviousAcceptances;
	int32 NextFile = 0;
	int32 RefreshingFile = INDEX_NONE;
	int32 LastRefreshedFile = INDEX_NONE;
	int64 ConfirmedTotalBytes = 0;
	TOptional<int64> FinalTotalBytes;
	bool bConfirmed = false;
	double SpeedTime = 0.0;
	int64 SpeedBytes = 0;
	int32 SpeedAttempt = 0;
	IEditorAccount* WatchedAccount = nullptr;
	FDelegateHandle AccountChangedHandle;
	FDelegateHandle AccountFeatureHandle;
	FDelegateHandle AccountFeatureRegisteredHandle;
	FOnCancelled CancelledDelegate;
};

/**
 * Creates manifest installation requests and checks whether the required files are already installed.
 * Runs on the editor's game thread.
 */
class FArtifactInstaller
{
public:
	/** Observational lifecycle delegates fired on the game thread for every request in this process. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRequestStarted, const TSharedRef<FArtifactInstallRequest>&);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnRequestStatusChanged, const TSharedRef<FArtifactInstallRequest>&, const FArtifactInstallStatus&);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRequestCancelled, const FArtifactInstallRequest&);

	/** Returns the installer shared by all callers in this editor process. */
	static ARTIFACTINSTALLER_API FArtifactInstaller& Get();

	/** Creates an inactive request. Keep the returned pointer before calling Start; Start can complete inline. */
	ARTIFACTINSTALLER_API TSharedPtr<FArtifactInstallRequest> CreateRequest(FArtifactInstallOptions Options,
		FArtifactInstallRequest::FOnStateUpdate OnStateUpdate, FArtifactInstallRequest::FOnComplete OnComplete);

	/**
	 * Synchronously loads the manifest and checks the version record next to each file. Each .uasset or .umap
	 * must also be visible to the asset registry as an on-disk asset named after its file. If an asset is
	 * not visible, this scans only the manifest's asset files and checks again. This does not contact the
	 * service, download, or rehash files. OutError explains a failure.
	 */
	ARTIFACTINSTALLER_API bool CheckLocalFiles(const FArtifactInstallOptions& Options, FText& OutError) const;

	/**
	 * True if any caller has an active request, even one waiting for user input. Start rejects a second request
	 * during that time. Use GetStatus on your own request to find out what it is doing.
	 */
	ARTIFACTINSTALLER_API bool HasActiveRequest() const;

	/** Fires when a request begins running on the game thread. */
	FOnRequestStarted& OnRequestStarted() { return RequestStartedDelegate; }

	/** Fires whenever a request publishes a status or state transition (including Ready and Failed). */
	FOnRequestStatusChanged& OnRequestStatusChanged() { return RequestStatusChangedDelegate; }

	/** Fires when a request is canceled while active. */
	FOnRequestCancelled& OnRequestCancelled() { return RequestCancelledDelegate; }

private:
	friend class FArtifactInstallerModule;
	friend class FArtifactInstallRequest;
	FArtifactInstaller() = default;
	FArtifactInstaller(const FArtifactInstaller&) = delete;
	FArtifactInstaller(FArtifactInstaller&&) = delete;
	FArtifactInstaller& operator=(const FArtifactInstaller&) = delete;
	FArtifactInstaller& operator=(FArtifactInstaller&&) = delete;

	void Shutdown();

	TWeakPtr<FArtifactInstallRequest> ActiveRequest;
	bool bShutdown = false;
	FOnRequestStarted RequestStartedDelegate;
	FOnRequestStatusChanged RequestStatusChangedDelegate;
	FOnRequestCancelled RequestCancelledDelegate;
};
