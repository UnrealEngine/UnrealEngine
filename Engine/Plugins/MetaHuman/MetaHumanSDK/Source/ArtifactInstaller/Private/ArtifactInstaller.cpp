// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactInstaller.h"
#include "ArtifactDownloaderSubsystem.h"
#include "ArtifactInstallDiskSpace.h"
#include "ArtifactInstallerLog.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Features/IModularFeatures.h"
#include "HAL/PlatformTime.h"
#include "IEditorAccount.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PluginBlueprintLibrary.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"

#define LOCTEXT_NAMESPACE "ArtifactInstaller"

DEFINE_LOG_CATEGORY(LogArtifactInstaller);

namespace
{
struct FArtifactByteSizeUnit
{
	uint64 Threshold;
	EMemoryUnit Unit;
};

const FArtifactByteSizeUnit& SelectArtifactByteSizeUnit(uint64 NumBytes)
{
	static constexpr FArtifactByteSizeUnit Units[] = {
		{ 1'000'000'000'000'000'000ull, EMemoryUnit::Unit_EB },
		{ 1'000'000'000'000'000ull, EMemoryUnit::Unit_PB },
		{ 1'000'000'000'000ull, EMemoryUnit::Unit_TB },
		{ 1'000'000'000ull, EMemoryUnit::Unit_GB },
		{ 1'000'000ull, EMemoryUnit::Unit_MB },
		{ 1'000ull, EMemoryUnit::Unit_KB },
	};
	for (const FArtifactByteSizeUnit& Entry : Units)
	{
		if (NumBytes >= Entry.Threshold)
		{
			return Entry;
		}
	}
	static constexpr FArtifactByteSizeUnit Bytes{ 0, EMemoryUnit::Unit_Bytes };
	return Bytes;
}
}

FText UE::ArtifactInstaller::FormatByteSize(uint64 NumBytes)
{
	return FText::AsMemory(NumBytes, SelectArtifactByteSizeUnit(NumBytes).Unit);
}

void FArtifactInstallDiskSpaceShortfall::FormatSizes(FText& OutRequired, FText& OutAvailable) const
{
	const FArtifactByteSizeUnit& Required = SelectArtifactByteSizeUnit(RequiredBytes);
	const FArtifactByteSizeUnit& Available = SelectArtifactByteSizeUnit(AvailableBytes);
	OutRequired = FText::AsMemory(RequiredBytes, Required.Unit);
	OutAvailable = FText::AsMemory(AvailableBytes, Available.Unit);
	// Across a unit boundary, both values can round to the boundary (e.g. 1 TB and 1,000 GB).
	const bool bSameRoundedSize = Required.Unit == Available.Unit
		? OutRequired.EqualTo(OutAvailable)
		: OutRequired.EqualTo(FText::AsMemory(Required.Threshold, Required.Unit))
			&& OutAvailable.EqualTo(FText::AsMemory(Required.Threshold, Available.Unit));
	if (bSameRoundedSize)
	{
		OutRequired = FText::AsMemory(RequiredBytes, EMemoryUnit::Unit_Bytes);
		OutAvailable = FText::AsMemory(AvailableBytes, EMemoryUnit::Unit_Bytes);
	}
}

namespace UE::ArtifactInstaller::Private
{
	FText FileError(const FString& Filename, const FText& Error)
	{
		return FText::Format(LOCTEXT("FileError", "{0}: {1}"), FText::FromString(Filename), Error);
	}

	FText FileError(const FArtifactManifestEntry& File, const FText& Error)
	{
		return FileError(File.DestinationPath, Error);
	}

	FText CheckFileError(const FArtifactManifestEntry& File, const FText& Error)
	{
		return FText::Format(LOCTEXT("CheckFileError", "{0}: {1}"), FText::FromString(FPaths::GetCleanFilename(File.DestinationPath)), Error);
	}

	FString EscapeCheckLogField(const FString& Value)
	{
		FString Escaped;
		Escaped.Reserve(Value.Len());
		for (const TCHAR Character : Value)
		{
			const uint32 Code = static_cast<uint32>(Character);
			if (Code < 0x20 || (Code >= 0x7f && Code <= 0x9f) || Code == 0x2028 || Code == 0x2029)
			{
				Escaped.Appendf(TEXT("\\u%04X"), Code);
				continue;
			}
			if (Character == TEXT('\\') || Character == TEXT('"')) { Escaped.AppendChar(TEXT('\\')); }
			Escaped.AppendChar(Character);
		}
		return Escaped;
	}

	UArtifactDownloaderSubsystem* GetSubsystem(FText& Error)
	{
		UArtifactDownloaderSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UArtifactDownloaderSubsystem>() : nullptr;
		if (!Subsystem) { Error = LOCTEXT("NoSubsystem", "The artifact downloader subsystem is unavailable in this process."); }
		return Subsystem;
	}

	const UArtifactManifest* LoadManifest(const FArtifactInstallOptions& InOptions, FText& OutError)
	{
		const UArtifactManifest* Manifest = LoadObject<UArtifactManifest>(nullptr, *InOptions.ManifestPath);
		if (!Manifest)
		{
			OutError = FText::Format(LOCTEXT("ManifestMissing", "The manifest for {0} is missing: {1}."), InOptions.DisplayName, FText::FromString(InOptions.ManifestPath));
			return nullptr;
		}
		TArray<FString> Errors;
		if (!Manifest->Validate(Errors, true))
		{
			OutError = FText::FromString(FString::Join(Errors, TEXT("\n")));
			return nullptr;
		}
		return Manifest;
	}

	bool LocalPath(const FArtifactManifestEntry& File, FString& Filename, FText& Error)
	{
		if (!FPackageName::TryConvertLongPackageNameToFilename(File.DestinationPath, Filename))
		{
			Error = FText::Format(LOCTEXT("MountUnavailable", "The mount for '{0}' is not available. Make sure its plugin is loaded."), FText::FromString(File.DestinationPath));
			return false;
		}
		Filename = FPaths::ConvertRelativePathToFull(Filename);
		return true;
	}

	bool TargetPath(const FArtifactManifestEntry& File, FString& Filename, FText& Error)
	{
		if (!LocalPath(File, Filename, Error)) { return false; }
		const TRefCountPtr<UE::PackageName::IMountPoint> MountPoint = FPackageName::FindMountPointByChildLongPackageName(File.DestinationPath);
		if (MountPoint && MountPoint->IsMounted() && MountPoint->IsReadOnly())
		{
			Error = FileError(FPaths::GetCleanFilename(File.DestinationPath), LOCTEXT("ReadOnlyMount", "The destination mount is read-only."));
			return false;
		}
		return true;
	}

	bool IsInstalled(UArtifactDownloaderSubsystem& Subsystem, const FArtifactManifestEntry& File, FText& Error)
	{
		Error = FText::GetEmpty();
		FString Filename;
		if (!LocalPath(File, Filename, Error)) { return false; }
		FArtifactLocalResult Result;
		return Subsystem.GetLocalVersion(File.ItemId, Filename, Result) && Result.LocalVersion.IsSet()
			&& Result.LocalVersion->Equals(File.Version, ESearchCase::CaseSensitive);
	}

	static bool VerifyLocalFiles(const TArray<FArtifactManifestEntry>& Files, const TWeakObjectPtr<UArtifactDownloaderSubsystem>& Subsystem, FText& Error)
	{
		check(IsInGameThread());
		const TStrongObjectPtr<UArtifactDownloaderSubsystem> Manager = Subsystem.Pin();
		if (!Manager.IsValid() || GetSubsystem(Error) != Manager.Get())
		{
			UE_LOGF(LogArtifactInstaller, Warning, "Registration failed: stage=LocalVerification reason=Download service unavailable or changed");
			if (Error.IsEmpty()) { Error = LOCTEXT("ServiceChanged", "The download service is unavailable. Retry the request."); }
			return false;
		}
		for (const FArtifactManifestEntry& File : Files)
		{
			if (!IsInstalled(*Manager.Get(), File, Error))
			{
				UE_LOGF(LogArtifactInstaller, Warning, "Registration failed: stage=LocalVerification item=\"%ls\" version=\"%ls\" destination=\"%ls\" reason=%ls",
					*EscapeCheckLogField(File.ItemId), *EscapeCheckLogField(File.Version), *EscapeCheckLogField(File.DestinationPath),
					Error.IsEmpty() ? TEXT("Missing or mismatched trusted record") : TEXT("Cannot resolve local path"));
				Error = CheckFileError(File, LOCTEXT("RegistrationPinMissing", "The installed file or its required version could not be verified. Retry the installation."));
				return false;
			}
		}
		return true;
	}

	bool IsAsset(const FArtifactManifestEntry& File)
	{
		return File.DestinationPath.EndsWith(TEXT(".uasset"), ESearchCase::IgnoreCase)
			|| File.DestinationPath.EndsWith(TEXT(".umap"), ESearchCase::IgnoreCase);
	}

	FString PackageNameFor(const FArtifactManifestEntry& File)
	{
		return FPaths::GetBaseFilename(File.DestinationPath, false);
	}

	bool CanReplace(const FArtifactManifestEntry& File, FText& Error)
	{
		if (IsAsset(File) && FindPackage(nullptr, *PackageNameFor(File)))
		{
			UE_LOGF(LogArtifactInstaller, Warning, "Cannot install %ls because its package is still loaded. Restart the editor, then retry.", *File.DestinationPath);
			Error = FileError(File, LOCTEXT("Loaded", "This package is loaded and cannot be replaced safely. Close its users or restart the editor, then retry."));
			return false;
		}
		return true;
	}

	bool SameAgreement(const FArtifactAgreement& A, const FArtifactAgreement& B)
	{
		return A.Id.Equals(B.Id, ESearchCase::CaseSensitive) && A.Version == B.Version;
	}

	bool HasAgreement(const TArray<FArtifactAgreement>& Agreements, const FArtifactAgreement& Agreement)
	{
		return Agreements.ContainsByPredicate([&Agreement](const FArtifactAgreement& Other) { return SameAgreement(Other, Agreement); });
	}

	bool Discover(const TArray<FArtifactManifestEntry>& Files, FText& Error, bool bScan)
	{
		check(IsInGameThread());
		TArray<FString> AssetFiles;
		bool bHasAssets = false;
		for (const FArtifactManifestEntry& File : Files)
		{
			if (!IsAsset(File)) { continue; }
			bHasAssets = true;
			if (bScan)
			{
				FString Filename;
				if (!LocalPath(File, Filename, Error)) { return false; }
				AssetFiles.AddUnique(MoveTemp(Filename));
			}
		}
		if (!bHasAssets)
		{
			Error = FText::GetEmpty();
			return true;
		}
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		if (bScan) { Registry.ScanFilesSynchronous(AssetFiles, true); }
		for (const FArtifactManifestEntry& File : Files)
		{
			if (!IsAsset(File)) { continue; }
			const FString ObjectPath = PackageNameFor(File) + TEXT(".") + FPaths::GetBaseFilename(File.DestinationPath);
			if (!Registry.GetAssetByObjectPath(FSoftObjectPath(ObjectPath), true).IsValid())
			{
				Error = FileError(File, LOCTEXT("NotDiscoverable", "The expected asset was not found in the Asset Registry after scanning."));
				return false;
			}
		}
		Error = FText::GetEmpty();
		return true;
	}
}

using namespace UE::ArtifactInstaller::Private;

FArtifactInstaller& FArtifactInstaller::Get()
{
	static FArtifactInstaller Instance;
	return Instance;
}

TSharedPtr<FArtifactInstallRequest> FArtifactInstaller::CreateRequest(FArtifactInstallOptions Options,
	FArtifactInstallRequest::FOnStateUpdate OnStateUpdate, FArtifactInstallRequest::FOnComplete OnComplete)
{
	check(IsInGameThread());
	return MakeShareable(new FArtifactInstallRequest(*this, MoveTemp(Options), MoveTemp(OnStateUpdate), MoveTemp(OnComplete)));
}

bool FArtifactInstaller::HasActiveRequest() const
{
	check(IsInGameThread());
	const TSharedPtr<FArtifactInstallRequest> Request = ActiveRequest.Pin();
	return Request && Request->IsActive();
}

void FArtifactInstaller::Shutdown()
{
	check(IsInGameThread());
	bShutdown = true;
	if (TSharedPtr<FArtifactInstallRequest> Request = ActiveRequest.Pin()) { Request->Cancel(); }
	ActiveRequest.Reset();
}

bool FArtifactInstaller::CheckLocalFiles(const FArtifactInstallOptions& Options, FText& OutError) const
{
	check(IsInGameThread());
	if (bShutdown) { OutError = LOCTEXT("Shutdown", "The installer has shut down."); return false; }
	const UArtifactManifest* Manifest = LoadManifest(Options, OutError);
	if (!Manifest) { return false; }
	const TArray<FArtifactManifestEntry> Files = Manifest->Entries;
	UArtifactDownloaderSubsystem* Subsystem = GetSubsystem(OutError);
	if (!Subsystem) { return false; }
	for (const FArtifactManifestEntry& File : Files)
	{
		if (!IsInstalled(*Subsystem, File, OutError))
		{
			if (OutError.IsEmpty()) { OutError = FileError(File, LOCTEXT("MissingFile", "The file is missing or its installed version could not be verified against the manifest.")); }
			return false;
		}
	}
	return Discover(Files, OutError, false) || Discover(Files, OutError, true);
}

FArtifactInstallRequest::FArtifactInstallRequest(FArtifactInstaller& InOwner, FArtifactInstallOptions InOptions, FOnStateUpdate InUpdate, FOnComplete InComplete)
	: Owner(InOwner), Options(MoveTemp(InOptions)), OnStateUpdate(MoveTemp(InUpdate)), OnComplete(MoveTemp(InComplete))
{
	Progress.StatusMessage = FText::Format(LOCTEXT("Checking", "Checking required {0}..."), Options.DisplayName);
}

FArtifactInstallRequest::~FArtifactInstallRequest()
{
	CancelledDelegate.Clear();
	CancelInternal(/*bInDestroying=*/true);
}

bool FArtifactInstallRequest::IsActive() const
{
	return bStarted && !bCompleted && State != EArtifactInstallState::Cancelled;
}

void FArtifactInstallRequest::Notify()
{
	Progress.State = State;
	if (State == EArtifactInstallState::Cancelled) { return; }
	const TSharedRef<FArtifactInstallRequest> Self = AsShared();
	const FArtifactInstallStatus Value = Progress;
	Owner.RequestStatusChangedDelegate.Broadcast(Self, Value);
	if (State != EArtifactInstallState::Cancelled && OnStateUpdate)
	{
		FOnStateUpdate Callback = OnStateUpdate;
		Callback(Value);
	}
}

void FArtifactInstallRequest::Finish(bool bSuccess, const FText& Error)
{
	check(IsInGameThread());
	if (bCompleted || State == EArtifactInstallState::Cancelled) { return; }
	const TSharedRef<FArtifactInstallRequest> KeepAlive = AsShared();
	bCompleted = true;
	StopWatchingAccount();
	for (FArtifactInstallFileStatus& Row : Progress.FilesToDownload) { Row.BytesPerSecond = 0.0; }
	State = bSuccess ? EArtifactInstallState::Ready : EArtifactInstallState::Failed;
	Progress.StatusMessage = bSuccess ? FText::Format(LOCTEXT("Ready", "Ready: {0}."), Options.DisplayName) : FText::GetEmpty();
	Progress.FailureMessage = bSuccess ? FText::GetEmpty() : Error;
	Notify();
	if (bCallbacksCancelled) { return; }
	FOnComplete Completion = MoveTemp(OnComplete);
	OnStateUpdate = nullptr;
	CancelledDelegate.Clear();
	if (Completion) { Completion(bSuccess, Error); }
}

void FArtifactInstallRequest::FinishCheckFailure(const FArtifactManifestEntry& File, const TCHAR* Stage, const FString& Reason, const FText& Error)
{
	UE_LOGF(LogArtifactInstaller, Warning, "Check failed: stage=%ls item=\"%ls\" version=\"%ls\" destination=\"%ls\" reason=%ls",
		Stage, *EscapeCheckLogField(File.ItemId), *EscapeCheckLogField(File.Version), *EscapeCheckLogField(File.DestinationPath), *Reason);
	Progress.bDownloadInfoCheckFailed = true;
	Finish(false, Error);
}

bool FArtifactInstallRequest::CheckDiskSpace()
{
	Progress.DestinationDiskSpace.Reset();
	const FText Unavailable = LOCTEXT("DiskSpaceUnavailable", "Couldn't determine how much free space is available on the destination drive. Make sure the drive is accessible and try again.");
	TArray<FArtifactInstallDiskSpaceFile> Pending;
	Pending.Reserve(MissingFiles.Num());
	TArray<int32> PendingManifestIndices;
	PendingManifestIndices.Reserve(MissingFiles.Num());
	for (int32 Index = 0; Index < MissingFiles.Num(); ++Index)
	{
		const FArtifactInstallFileStatus& Row = Progress.FilesToDownload[Index];
		if (Row.bComplete) { continue; }
		const int32 ManifestIndex = MissingFiles[Index];
		const FArtifactManifestEntry& File = Files[ManifestIndex];
		FString Filename;
		FText PathError;
		if (!TargetPath(File, Filename, PathError))
		{
			UE_LOGF(LogArtifactInstaller, Warning, "Disk space check failed: cannot resolve destination=\"%ls\"", *EscapeCheckLogField(File.DestinationPath));
			Progress.DiskSpaceFailure = EArtifactInstallDiskSpaceFailure::Unavailable;
			Finish(false, Unavailable);
			return false;
		}
		// Staging is beside the target. Budget the whole file without relying on a resumable part or
		// on space potentially reclaimed by replacement. Leave room for allocation and the version record.
		constexpr uint64 PerFileAllowance = 1024 * 1024;
		Pending.Add({ MoveTemp(Filename), static_cast<uint64>(Row.TotalBytes) + PerFileAllowance });
		PendingManifestIndices.Add(ManifestIndex);
	}

#if WITH_DEV_AUTOMATION_TESTS
	const bool bForceFailure = bForceLowDiskSpaceForTest;
#else
	const bool bForceFailure = false;
#endif
	TArray<FArtifactInstallDiskSpaceSnapshot> Destinations;
	const TOptional<FArtifactInstallDiskSpaceResult> Failure = FindInstallDiskSpaceFailure(Pending, ProbeInstallDiskSpace, Destinations, bForceFailure);
	if (!Failure.IsSet())
	{
		Progress.DestinationDiskSpace.Reserve(Destinations.Num());
		for (const FArtifactInstallDiskSpaceSnapshot& Destination : Destinations)
		{
			const FArtifactManifestEntry& File = Files[PendingManifestIndices[Destination.FirstFileIndex]];
			Progress.DestinationDiskSpace.Add({ File.DestinationPath, Destination.AvailableBytes });
		}
		return true;
	}
	if (Failure->bProbeFailed)
	{
		UE_LOGF(LogArtifactInstaller, Warning, "Disk space check failed: cannot determine free space for destination=\"%ls\"", *EscapeCheckLogField(Failure->Filename));
		Progress.DiskSpaceFailure = EArtifactInstallDiskSpaceFailure::Unavailable;
		Finish(false, Unavailable);
		return false;
	}

	UE_LOGF(LogArtifactInstaller, Warning, "Disk space check failed: destination=\"%ls\" required=%llu available=%llu preview=%d",
		*EscapeCheckLogField(Failure->Filename), Failure->RequiredBytes, Failure->FreeBytes, static_cast<int32>(bForceFailure));
	Progress.DiskSpaceFailure = EArtifactInstallDiskSpaceFailure::InsufficientSpace;
	Progress.DiskSpaceShortfall = FArtifactInstallDiskSpaceShortfall{ Failure->RequiredBytes, Failure->FreeBytes };
	FText Required;
	FText Available;
	Progress.DiskSpaceShortfall->FormatSizes(Required, Available);
	Finish(false, FText::Format(LOCTEXT("InsufficientDiskSpace", "Installation needs {0} of free space on the destination drive. Only {1} is available. Free up space and try again."),
		Required, Available));
	return false;
}

void FArtifactInstallRequest::Start()
{
	check(IsInGameThread());
	if (bStarted || bCompleted || State == EArtifactInstallState::Cancelled) { return; }
	const TSharedRef<FArtifactInstallRequest> KeepAlive = AsShared();
	bStarted = true;
	if (Owner.bShutdown) { Cancel(); return; }
	if (Owner.HasActiveRequest())
	{
		Finish(false, LOCTEXT("Duplicate", "Another installation request is active. Wait for it to finish or cancel it before retrying."));
		return;
	}
	Owner.ActiveRequest = KeepAlive;
	Owner.RequestStartedDelegate.Broadcast(KeepAlive);
	if (!IsActive()) { return; }
	FText Error;
	const UArtifactManifest* Manifest = LoadManifest(Options, Error);
	if (!Manifest) { Finish(false, Error); return; }
	Files = Manifest->Entries;
	if (!UPluginBlueprintLibrary::GetPluginNameForObjectPath(FSoftObjectPath(Manifest), CallingPluginName))
	{
		CallingPluginName = TEXT("Unknown");
	}
	Subsystem = GetSubsystem(Error);
	if (!Subsystem.IsValid()) { Finish(false, Error); return; }
	Notify();
	if (!IsActive()) { return; }
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		if (!IsInstalled(*Subsystem.Get(), Files[Index], Error))
		{
			if (!Error.IsEmpty() || !CanReplace(Files[Index], Error)) { Finish(false, Error); return; }
			FString Filename;
			if (!TargetPath(Files[Index], Filename, Error)) { Finish(false, Error); return; }
			MissingFiles.Add(Index);
		}
	}
	if (MissingFiles.IsEmpty())
	{
		bool bReady = Discover(Files, Error, false);
		if (!IsActive()) { return; }
		if (!bReady) { bReady = Discover(Files, Error, true); }
		if (!IsActive()) { return; }
		if (bReady) { bReady = VerifyLocalFiles(Files, Subsystem, Error); }
		Finish(bReady, Error);
		return;
	}
	for (int32 Index : MissingFiles)
	{
		FArtifactInstallFileStatus& Row = Progress.FilesToDownload.AddDefaulted_GetRef();
		Row.DestinationPath = Files[Index].DestinationPath;
	}
	FileAgreementIndices.SetNum(MissingFiles.Num());
	WatchAccount();
	Notify();
	if (!IsActive()) { return; }
	QueryNext();
}

void FArtifactInstallRequest::Cancel()
{
	CancelInternal(/*bInDestroying=*/false);
}

void FArtifactInstallRequest::CancelInternal(bool bInDestroying)
{
	check(IsInGameThread());
	const bool bWasActive = IsActive();
	const TSharedPtr<FArtifactInstallRequest> KeepAlive = (!bInDestroying && bWasActive && DoesSharedInstanceExist())
		? AsShared().ToSharedPtr()
		: TSharedPtr<FArtifactInstallRequest>();
	bCallbacksCancelled = true;
	OnStateUpdate = nullptr;
	OnComplete = nullptr;
	if (Handle) { Handle->Cancel(); Handle.Reset(); }
	StopWatchingAccount();
	for (FArtifactInstallFileStatus& Row : Progress.FilesToDownload) { Row.BytesPerSecond = 0.0; }
	if (State == EArtifactInstallState::Ready || State == EArtifactInstallState::Failed) { return; }
	State = EArtifactInstallState::Cancelled;
	Progress.State = State;
	bCompleted = true;
	if (bWasActive)
	{
		// Notify global observers (such as the editor toast) even on destruction, before per-request handlers tear down flow state.
		Owner.RequestCancelledDelegate.Broadcast(*this);
		if (!bInDestroying)
		{
			CancelledDelegate.Broadcast();
			CancelledDelegate.Clear();
		}
	}
}

void FArtifactInstallRequest::QueryNext()
{
	if (!IsActive()) { return; }
	while (NextFile < MissingFiles.Num() && Progress.FilesToDownload[NextFile].bComplete) { ++NextFile; }
	if (NextFile == MissingFiles.Num())
	{
		Progress.TotalBytes = 0;
		for (int32 Index = 0; Index < Progress.FilesToDownload.Num(); ++Index)
		{
			const FArtifactInstallFileStatus& Row = Progress.FilesToDownload[Index];
			if (Row.TotalBytes < 0 || Progress.TotalBytes > MAX_int64 - Row.TotalBytes)
			{
				FinishCheckFailure(Files[MissingFiles[Index]], TEXT("Validation"), TEXT("Invalid aggregate size"), LOCTEXT("InvalidSize", "The aggregate download size is invalid."));
				return;
			}
			Progress.TotalBytes += Row.TotalBytes;
		}
		Progress.CompletedBytes = 0;
		for (const FArtifactInstallFileStatus& Row : Progress.FilesToDownload) { Progress.CompletedBytes += Row.CompletedBytes; }
		Progress.bSizeKnown = true;
		if (!CheckDiskSpace()) { return; }
		if (RefreshingFile != INDEX_NONE)
		{
			for (const FArtifactAgreement& Agreement : Progress.Agreements)
			{
				if (PreviousAcceptances.ContainsByPredicate([&Agreement](const FArtifactAgreement& Accepted)
					{ return SameAgreement(Accepted, Agreement) && Accepted.Text.Equals(Agreement.Text, ESearchCase::CaseSensitive); }))
				{
					Progress.AcceptedAgreements.Add(Agreement);
				}
			}
			PreviousAcceptances.Reset();
			if (!FileAgreementIndices[RefreshingFile].ContainsByPredicate([this](int32 Index)
				{ return !HasAgreement(Progress.AcceptedAgreements, Progress.Agreements[Index]); }))
			{
				Finish(false, LOCTEXT("LicenceRefreshNoChange", "The service requires an agreement, but no new agreement was available to review. Retry later."));
				return;
			}
			Progress.bTermsChanged = true;
			LastRefreshedFile = RefreshingFile;
			RefreshingFile = INDEX_NONE;
		}
		++Progress.AgreementRevision;
		if (bConfirmed && ConfirmedTotalBytes != Progress.TotalBytes) { bConfirmed = false; }
		UpdateConsentState();
		return;
	}
	const FArtifactManifestEntry& File = Files[MissingFiles[NextFile]];
	Progress.StatusMessage = FText::Format(LOCTEXT("Query", "Looking up {0} and licence agreements..."), Options.DisplayName);
	Notify();
	if (!IsActive() || State != EArtifactInstallState::Checking) { return; }
	FText Error;
	UArtifactDownloaderSubsystem* Manager = GetSubsystem(Error);
	if (!Manager || Manager != Subsystem.Get())
	{
		FinishCheckFailure(File, TEXT("QueryStart"), TEXT("Download service unavailable or changed"), Error.IsEmpty() ? LOCTEXT("ServiceChanged", "The download service is unavailable. Retry the request.") : Error);
		return;
	}
	FArtifactQueryRequest Query;
	Query.ItemId = File.ItemId;
	if (!TargetPath(File, Query.TargetPath, Error))
	{
		FinishCheckFailure(File, TEXT("QueryStart"), TEXT("Invalid target path"), CheckFileError(File, LOCTEXT("CheckMountUnavailable", "The destination mount is not available. Make sure its plugin is loaded.")));
		return;
	}
	Query.OnComplete = FOnArtifactQueryComplete::CreateSP(this, &FArtifactInstallRequest::OnQueryComplete);
	if (!Manager->QueryItem(Query, Handle)) { FinishCheckFailure(File, TEXT("QueryStart"), TEXT("Internal error starting query"), LOCTEXT("QueryInternalError", "Internal error starting the query.")); }
}

void FArtifactInstallRequest::OnQueryComplete(const FArtifactQueryResult& Result)
{
	if (!IsActive()) { return; }
	Handle.Reset();
	const FArtifactManifestEntry& File = Files[MissingFiles[NextFile]];
	if (Result.Code != EArtifactOutcome::Ok)
	{
		FText Error = Result.Code == EArtifactOutcome::NotSignedIn
			? LOCTEXT("CheckNotSignedIn", "The download service couldn't verify your sign-in.")
			: (Result.Message.IsEmpty() ? LOCTEXT("CheckFailed", "The download service couldn't check the required content. Try again.") : Result.Message);
		if (Result.Code == EArtifactOutcome::NotFound) { Error = CheckFileError(File, Error); }
		FinishCheckFailure(File, TEXT("QueryResult"), StaticEnum<EArtifactOutcome>()->GetNameStringByValue(static_cast<int64>(Result.Code)), Error);
		return;
	}
	const FArtifactVersionInfo* Version = Result.Versions.FindByPredicate([&File](const FArtifactVersionInfo& Value)
	{
		return Value.Version.Equals(File.Version, ESearchCase::CaseSensitive);
	});
	if (!Version) { FinishCheckFailure(File, TEXT("Validation"), TEXT("Required version not offered"), CheckFileError(File, LOCTEXT("VersionNotOffered", "The required version is not offered by the service."))); return; }
	if (Version->Size < 0)
	{
		FinishCheckFailure(File, TEXT("Validation"), TEXT("Invalid version size"), LOCTEXT("InvalidSize", "The aggregate download size is invalid."));
		return;
	}
	Progress.FilesToDownload[NextFile].TotalBytes = Version->Size;
	Progress.FilesToDownload[NextFile].CompletedBytes = FMath::Min(Progress.FilesToDownload[NextFile].CompletedBytes, Version->Size);
	for (const FArtifactAgreement& Agreement : Result.Agreements)
	{
		int32 AgreementIndex = Progress.Agreements.IndexOfByPredicate([&Agreement](const FArtifactAgreement& Value)
			{ return Value.Id.Equals(Agreement.Id, ESearchCase::IgnoreCase); });
		if (Agreement.Id.TrimStartAndEnd().IsEmpty() || Agreement.Version < 1 || Agreement.Text.TrimStartAndEnd().IsEmpty()
			|| (AgreementIndex != INDEX_NONE && (!SameAgreement(Progress.Agreements[AgreementIndex], Agreement)
				|| !Progress.Agreements[AgreementIndex].Text.Equals(Agreement.Text, ESearchCase::CaseSensitive))))
		{
			FinishCheckFailure(File, TEXT("Validation"), TEXT("Incomplete or conflicting licence metadata"), LOCTEXT("InvalidAgreement", "The service returned incomplete or conflicting licence terms. Retry later."));
			return;
		}
		if (AgreementIndex == INDEX_NONE)
		{
			AgreementIndex = Progress.Agreements.Add(Agreement);
		}
		FileAgreementIndices[NextFile].AddUnique(AgreementIndex);
	}
	++Progress.CheckedFiles;
	++NextFile;
	QueryNext();
}

void FArtifactInstallRequest::UpdateConsentState()
{
	if (!IsActive()) { return; }
	if (!bConfirmed)
	{
		State = EArtifactInstallState::AwaitingDownloadConfirmation;
		Progress.StatusMessage = LOCTEXT("ConfirmDownload", "Review the total download size and confirm to continue.");
	}
	else if (Progress.AcceptedAgreements.Num() != Progress.Agreements.Num())
	{
		State = EArtifactInstallState::AwaitingAgreements;
		Progress.StatusMessage = LOCTEXT("ReviewAgreements", "Review and accept each required licence agreement.");
	}
	else
	{
		State = EArtifactInstallState::ReadyToDownload;
		Progress.StatusMessage = LOCTEXT("ReadyToDownload", "Ready to download.");
	}
	Notify();
}

void FArtifactInstallRequest::ConfirmDownloadSize()
{
	check(IsInGameThread());
	if (!IsActive() || State != EArtifactInstallState::AwaitingDownloadConfirmation || !Progress.bSizeKnown) { return; }
	const TSharedRef<FArtifactInstallRequest> KeepAlive = AsShared();
	bConfirmed = true;
	ConfirmedTotalBytes = Progress.TotalBytes;
	UpdateConsentState();
}

void FArtifactInstallRequest::AcceptAgreement(const FString& Id, int32 Version, uint32 ReviewedRevision)
{
	check(IsInGameThread());
	if (!IsActive() || State != EArtifactInstallState::AwaitingAgreements || Progress.AgreementRevision != ReviewedRevision) { return; }
	const TSharedRef<FArtifactInstallRequest> KeepAlive = AsShared();
	const FArtifactAgreement* Agreement = Progress.Agreements.FindByPredicate([&](const FArtifactAgreement& Value)
		{ return Value.Id.Equals(Id, ESearchCase::CaseSensitive) && Value.Version == Version; });
	if (!Agreement || HasAgreement(Progress.AcceptedAgreements, *Agreement)) { return; }
	Progress.AcceptedAgreements.Add(*Agreement);
	UpdateConsentState();
}

void FArtifactInstallRequest::StartDownload()
{
	check(IsInGameThread());
	if (!IsActive() || State != EArtifactInstallState::ReadyToDownload) { return; }
	const TSharedRef<FArtifactInstallRequest> KeepAlive = AsShared();
	if (!CheckDiskSpace()) { return; }
	State = EArtifactInstallState::Acquiring;
	NextFile = 0;
	DownloadNext();
}

void FArtifactInstallRequest::BeginRefresh()
{
	RefreshingFile = NextFile;
	PreviousAcceptances = MoveTemp(Progress.AcceptedAgreements);
	Progress.AcceptedAgreements.Reset();
	Progress.Agreements.Reset();
	for (TArray<int32>& Indices : FileAgreementIndices) { Indices.Reset(); }
	Progress.CheckedFiles = 0;
	for (const FArtifactInstallFileStatus& Row : Progress.FilesToDownload) { if (Row.bComplete) { ++Progress.CheckedFiles; } }
	Progress.bSizeKnown = false;
	Progress.DestinationDiskSpace.Reset();
	State = EArtifactInstallState::Checking;
	NextFile = 0;
	QueryNext();
}

void FArtifactInstallRequest::DownloadNext()
{
	if (!IsActive()) { return; }
	while (NextFile < MissingFiles.Num() && Progress.FilesToDownload[NextFile].bComplete) { ++NextFile; }
	if (NextFile == MissingFiles.Num()) { Register(); return; }
	const FArtifactManifestEntry& File = Files[MissingFiles[NextFile]];
	FArtifactInstallFileStatus& Row = Progress.FilesToDownload[NextFile];
	Progress.StatusMessage = FText::Format(LOCTEXT("Download", "Downloading required {0}..."), Options.DisplayName);
	Row.bStarted = true;
	Row.State = EArtifactDownloaderState::Queued;
	Row.BytesPerSecond = 0.0;
	SpeedTime = 0.0;
	SpeedAttempt = 0;
	Notify();
	if (!IsActive() || State != EArtifactInstallState::Acquiring) { return; }
	FText Error;
	if (!CanReplace(File, Error)) { Finish(false, Error); return; }
	UArtifactDownloaderSubsystem* Manager = GetSubsystem(Error);
	if (!Manager || Manager != Subsystem.Get()) { Finish(false, Error.IsEmpty() ? LOCTEXT("ServiceChanged", "The download service is unavailable. Retry the request.") : Error); return; }
	FArtifactGetRequest Request;
	Request.ItemId = File.ItemId;
	Request.Version = File.Version;
	if (!TargetPath(File, Request.TargetPath, Error)) { Finish(false, Error); return; }
	Request.PluginName = CallingPluginName;
	for (int32 Index : FileAgreementIndices[NextFile])
	{
		const FArtifactAgreement& Agreement = Progress.Agreements[Index];
		if (HasAgreement(Progress.AcceptedAgreements, Agreement))
		{
			FArtifactAgreement& Accepted = Request.AcceptedAgreements.AddDefaulted_GetRef();
			Accepted.Id = Agreement.Id;
			Accepted.Version = Agreement.Version;
		}
	}
	Request.OnProgress = FOnArtifactProgress::CreateSP(this, &FArtifactInstallRequest::OnDownloadProgress);
	Request.OnComplete = FOnArtifactGetComplete::CreateSP(this, &FArtifactInstallRequest::OnDownloadComplete);
	FinalTotalBytes.Reset();
	if (!Manager->GetItem(Request, Handle)) { Finish(false, FileError(File, LOCTEXT("GetInternalError", "Internal error starting the download."))); }
}

void FArtifactInstallRequest::OnDownloadProgress(const FArtifactProgress& Value)
{
	check(IsInGameThread());
	if (!IsActive()) { return; }
	const TSharedRef<FArtifactInstallRequest> KeepAlive = AsShared();
	FArtifactInstallFileStatus& Row = Progress.FilesToDownload[NextFile];
	const FArtifactManifestEntry& File = Files[MissingFiles[NextFile]];
	if ((Value.State == EArtifactDownloaderState::Downloading || Value.State == EArtifactDownloaderState::Verifying)
		&& (Value.Version.IsEmpty() || !Value.Version.Equals(File.Version, ESearchCase::CaseSensitive) || Value.BytesTotal != Row.TotalBytes))
	{
		UE_LOGF(LogArtifactInstaller, Warning, "Download metadata changed: destination=\"%ls\" expected_version=\"%ls\" actual_version=\"%ls\" expected_bytes=%lld actual_bytes=%lld",
			*EscapeCheckLogField(File.DestinationPath), *EscapeCheckLogField(File.Version), *EscapeCheckLogField(Value.Version), Row.TotalBytes, Value.BytesTotal);
		if (Handle) { Handle->Cancel(); Handle.Reset(); }
		Finish(false, FileError(FPaths::GetCleanFilename(File.DestinationPath), LOCTEXT("DownloadMetadataChanged", "Download metadata changed. Retry to review the download.")));
		return;
	}
	if (Value.State == EArtifactDownloaderState::Done) { FinalTotalBytes = Value.BytesTotal; }
	const int64 Bytes = FMath::Clamp<int64>(Value.BytesDone, 0, Row.TotalBytes);
	const double Now = FPlatformTime::Seconds();
	if (Value.State == EArtifactDownloaderState::Downloading)
	{
		if (Row.State == EArtifactDownloaderState::Downloading && SpeedAttempt == Value.Attempt && SpeedTime > 0.0 && Now > SpeedTime && Bytes >= SpeedBytes)
		{
			Row.BytesPerSecond = static_cast<double>(Bytes - SpeedBytes) / (Now - SpeedTime);
		}
		else { Row.BytesPerSecond = 0.0; }
		SpeedTime = Now;
		SpeedBytes = Bytes;
		SpeedAttempt = Value.Attempt;
	}
	else
	{
		Row.BytesPerSecond = 0.0;
		SpeedTime = 0.0;
	}
	Row.State = Value.State;
	if (Value.State != EArtifactDownloaderState::Queued && Value.State != EArtifactDownloaderState::FetchingLink
		&& (Value.State != EArtifactDownloaderState::Done || Value.BytesTotal == Row.TotalBytes))
	{
		Row.CompletedBytes = Bytes;
	}
	Progress.CompletedBytes = 0;
	for (const FArtifactInstallFileStatus& FileStatus : Progress.FilesToDownload) { Progress.CompletedBytes += FileStatus.CompletedBytes; }
	Notify();
}

void FArtifactInstallRequest::OnDownloadComplete(const FArtifactOutcome& Outcome)
{
	check(IsInGameThread());
	if (!IsActive()) { return; }
	const TSharedRef<FArtifactInstallRequest> KeepAlive = AsShared();
	Handle.Reset();
	const FArtifactManifestEntry& File = Files[MissingFiles[NextFile]];
	FArtifactInstallFileStatus& Row = Progress.FilesToDownload[NextFile];
	Row.BytesPerSecond = 0.0;
	Row.State = EArtifactDownloaderState::Done;
	SpeedTime = 0.0;
	if (Outcome.Code != EArtifactOutcome::Ok)
	{
		if (!Outcome.Detail.IsEmpty()) { UE_LOGF(LogArtifactInstaller, Warning, "%ls: %ls", *File.DestinationPath, *Outcome.Detail); }
		if (Outcome.Code == EArtifactOutcome::LicenseRequired && LastRefreshedFile != NextFile)
		{
			BeginRefresh();
		}
		else if (Outcome.Code == EArtifactOutcome::LicenseRequired)
		{
			Finish(false, FileError(File, LOCTEXT("LicenceRefreshLimit", "The service did not accept the reviewed terms. Retry to check for updated agreements.")));
		}
		else { Finish(false, FileError(File, Outcome.Message)); }
		return;
	}
	if (Outcome.Version.IsEmpty() || !Outcome.Version.Equals(File.Version, ESearchCase::CaseSensitive)
		|| !FinalTotalBytes.IsSet() || FinalTotalBytes.GetValue() != Row.TotalBytes)
	{
		const FString ActualBytes = FinalTotalBytes.IsSet() ? FString::Printf(TEXT("%lld"), FinalTotalBytes.GetValue()) : FString(TEXT("absent"));
		UE_LOGF(LogArtifactInstaller, Warning, "Download metadata changed on completion: destination=\"%ls\" expected_version=\"%ls\" actual_version=\"%ls\" expected_bytes=%lld actual_bytes=%ls",
			*EscapeCheckLogField(File.DestinationPath), *EscapeCheckLogField(File.Version), *EscapeCheckLogField(Outcome.Version), Row.TotalBytes, *ActualBytes);
		Finish(false, FileError(FPaths::GetCleanFilename(File.DestinationPath), LOCTEXT("DownloadMetadataChanged", "Download metadata changed. Retry to review the download.")));
		return;
	}
	Row.bComplete = true;
	Row.CompletedBytes = Row.TotalBytes;
	Progress.CompletedBytes = 0;
	for (const FArtifactInstallFileStatus& Completed : Progress.FilesToDownload) { Progress.CompletedBytes += Completed.CompletedBytes; }
	++NextFile;
	DownloadNext();
}

void FArtifactInstallRequest::WatchAccount()
{
	IModularFeatures& Features = IModularFeatures::Get();
	if (!AccountFeatureRegisteredHandle.IsValid())
	{
		AccountFeatureRegisteredHandle = Features.OnModularFeatureRegistered().AddSP(this, &FArtifactInstallRequest::OnAccountFeatureRegistered);
	}
	if (WatchedAccount) { return; }
	if (!Features.IsModularFeatureAvailable(IEditorAccount::GetModularFeatureName())) { return; }
	WatchedAccount = &Features.GetModularFeature<IEditorAccount>(IEditorAccount::GetModularFeatureName());
	AccountChangedHandle = WatchedAccount->OnAccountChanged().AddSP(this, &FArtifactInstallRequest::OnAccountChanged);
	AccountFeatureHandle = Features.OnModularFeatureUnregistered().AddSP(this, &FArtifactInstallRequest::OnAccountFeatureUnregistered);
}

void FArtifactInstallRequest::StopWatchingAccount()
{
	if (WatchedAccount) { WatchedAccount->OnAccountChanged().Remove(AccountChangedHandle); WatchedAccount = nullptr; }
	AccountChangedHandle.Reset();
	if (AccountFeatureHandle.IsValid())
	{
		IModularFeatures::Get().OnModularFeatureUnregistered().Remove(AccountFeatureHandle);
		AccountFeatureHandle.Reset();
	}
	if (AccountFeatureRegisteredHandle.IsValid())
	{
		IModularFeatures::Get().OnModularFeatureRegistered().Remove(AccountFeatureRegisteredHandle);
		AccountFeatureRegisteredHandle.Reset();
	}
}

void FArtifactInstallRequest::OnAccountChanged()
{
	if (!IsActive()) { return; }
	const TSharedRef<FArtifactInstallRequest> KeepAlive = AsShared();
	if (Handle) { Handle->Cancel(); Handle.Reset(); }
	Progress.AcceptedAgreements.Reset();
	PreviousAcceptances.Reset();
	if (State == EArtifactInstallState::Checking && MissingFiles.IsValidIndex(NextFile))
	{
		FinishCheckFailure(Files[MissingFiles[NextFile]], TEXT("AccountChange"), TEXT("Editor account changed"),
			LOCTEXT("CheckAccountChanged", "The editor account changed while checking required content. Try again with the current account."));
		return;
	}
	Finish(false, LOCTEXT("AccountChanged", "The editor account changed. Retry to review the download and agreements for the current account."));
}

void FArtifactInstallRequest::OnAccountFeatureUnregistered(const FName& Type, IModularFeature* Feature)
{
	if (Type == IEditorAccount::GetModularFeatureName() && Feature == WatchedAccount)
	{
		OnAccountChanged();
	}
}

void FArtifactInstallRequest::OnAccountFeatureRegistered(const FName& Type, IModularFeature* /*Feature*/)
{
	if (Type == IEditorAccount::GetModularFeatureName()) { OnAccountChanged(); }
}

void FArtifactInstallRequest::Register()
{
	check(IsInGameThread());
	if (!IsActive()) { return; }
	State = EArtifactInstallState::Registering;
	Progress.StatusMessage = FText::Format(LOCTEXT("Register", "Preparing {0}..."), Options.DisplayName);
	Notify();
	if (!IsActive()) { return; }
	FText Error;
	const bool bDiscovered = Discover(Files, Error, true);
	if (!IsActive()) { return; }
	if (!bDiscovered) { Finish(false, Error); return; }
	if (!VerifyLocalFiles(Files, Subsystem, Error)) { Finish(false, Error); return; }
	Progress.CompletedBytes = Progress.TotalBytes;
	Finish(true, FText::GetEmpty());
}

#undef LOCTEXT_NAMESPACE
